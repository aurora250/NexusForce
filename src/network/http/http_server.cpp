#include <NeForce/core/algorithm/remove.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/utility/scope.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http3/http3_server.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/multipart_parser.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/util/url.hpp>
#include "http3/quic_crypto.hpp"
#include "http3_callback.hpp"
#include "request_observation.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <windows.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <poll.h>
#    include <sys/socket.h>
#    include <sys/uio.h>
#    include <sys/select.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr int max_forward_count = 5;

    // Wait up to `timeout` for `handle` to become readable. Used to poll between short slices so a blocking
    // keep-alive reader can observe the server stop flag without relying on shutdown() waking recv() on Windows.
    bool wait_readable_slice(const native_socket_type handle, const milliseconds timeout) noexcept {
        ::fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(handle, &read_fds);
        ::timeval tv{};
        tv.tv_sec = static_cast<long>(timeout.count() / 1000);
        tv.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::select(0, &read_fds, nullptr, nullptr, &tv) > 0;
#else
        return ::select(handle + 1, &read_fds, nullptr, nullptr, &tv) > 0;
#endif
    }

    struct pre_body_response_exception {
        http_request request;
        http_response response;
    };

    void erase_header_ci(flat_unordered_map<string, string>& headers, const string_view name) {
        for (auto it = headers.begin(); it != headers.end();) {
            if (it->first.compare_ignore_case(name) == 0) {
                it = headers.erase(it);
            } else {
                ++it;
            }
        }
    }

    NEFORCE_NODISCARD bool ascii_iequal(const string_view lhs, const string_view rhs) noexcept {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            const char a = lhs[i] >= 'A' && lhs[i] <= 'Z' ? static_cast<char>(lhs[i] + 32) : lhs[i];
            const char b = rhs[i] >= 'A' && rhs[i] <= 'Z' ? static_cast<char>(rhs[i] + 32) : rhs[i];
            if (a != b) {
                return false;
            }
        }
        return true;
    }

    NEFORCE_NODISCARD bool has_complete_request(const string& pending, const size_t max_header_size) {
        const size_t header_end = pending.find("\r\n\r\n");
        if (header_end == string::npos) {
            return false;
        }
        if (header_end + 4 > max_header_size) {
            return true;
        }
        try {
            const http_request header = http_request::parse(pending.view(0, header_end + 4));
            const string_view cl = header.header_ci("Content-Length");
            size_t content_length = 0;
            if (!cl.empty()) {
                content_length = uinteger64::parse(cl).value();
            }
            const string_view te = header.header_ci("Transfer-Encoding");
            if (!te.empty() && http_header_list_contains(te, "chunked")) {
                const size_t body_start = header_end + 4;
                if (pending.view(body_start).starts_with("0\r\n")) {
                    return pending.view(body_start).find("\r\n\r\n") != string_view::npos;
                }
                const size_t last = pending.find("\r\n0\r\n", body_start);
                return last != string::npos && pending.find("\r\n\r\n", last + 5) != string::npos;
            }
            return pending.size() >= header_end + 4 + content_length;
        } catch (...) {
            return true;
        }
    }

    NEFORCE_NORETURN void throw_status_error(const http_status status, const char* message) {
        NEFORCE_THROW_EXCEPTION(http_exception(message, status));
    }

    optional<http2_settings_frame> decode_http2_settings_header(const string_view value) {
        // HTTP2-Settings is base64url without padding (RFC 7540 §3.2.1).
        string encoded;
        encoded.reserve(value.size() + 4);
        for (const char c: value) {
            if (c == '-') {
                encoded += '+';
            } else if (c == '_') {
                encoded += '/';
            } else {
                encoded += c;
            }
        }
        while (encoded.size() % 4 != 0) {
            encoded += '=';
        }
        string payload;
        try {
            payload = base64_decode(encoded.view());
        } catch (...) {
            return none;
        }
        if (payload.empty() || payload.size() % 6 != 0) {
            return none;
        }

        http2_settings_frame frame;
        for (size_t i = 0; i < payload.size(); i += 6) {
            const auto* bytes = reinterpret_cast<const byte_t*>(payload.data() + i);
            http2_settings_entry entry;
            entry.id = static_cast<http2_settings_id>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]);
            entry.value = (static_cast<uint32_t>(bytes[2]) << 24) | (static_cast<uint32_t>(bytes[3]) << 16) |
                          (static_cast<uint32_t>(bytes[4]) << 8) | static_cast<uint32_t>(bytes[5]);
            frame.entries.push_back(entry);
        }
        return frame;
    }

    string compute_websocket_accept(const string_view key) {
        static constexpr string_view websocket_guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        const string combined = string(key) + websocket_guid;
        const string sha1_result = sha1(combined);
        return base64_encode(const_byte_view{reinterpret_cast<const byte_t*>(sha1_result.data()), sha1_result.size()});
    }

    enum class chunk_scan_state {
        need_more,
        complete,
        error
    };

    chunk_scan_state scan_chunked_body(const string_view data, string& decoded, size_t& consumed,
                                       flat_unordered_map<string, string>& trailers, const size_t max_decoded) {
        size_t pos = 0;
        decoded.clear();
        trailers.clear();
        consumed = 0;

        while (true) {
            const size_t eol = data.find("\r\n", pos);
            if (eol == string_view::npos) {
                return chunk_scan_state::need_more;
            }
            const string_view size_line = data.view(pos, eol - pos);
            const size_t semi = size_line.find(';');
            const string_view size_text = http_trim_ows(semi == string_view::npos ? size_line : size_line.head(semi));
            if (size_text.empty()) {
                return chunk_scan_state::error;
            }
            uint64_t chunk_size = 0;
            for (const char c: size_text) {
                int digit = -1;
                if (c >= '0' && c <= '9') {
                    digit = c - '0';
                } else if (c >= 'a' && c <= 'f') {
                    digit = c - 'a' + 10;
                } else if (c >= 'A' && c <= 'F') {
                    digit = c - 'A' + 10;
                }
                if (digit < 0 || chunk_size > (numeric_traits<uint64_t>::max() >> 4)) {
                    return chunk_scan_state::error;
                }
                chunk_size = (chunk_size << 4) | static_cast<uint64_t>(digit);
            }
            pos = eol + 2;

            if (chunk_size == 0) {
                // Last-chunk: trailer-section CRLF.
                while (true) {
                    const size_t trailer_end = data.find("\r\n", pos);
                    if (trailer_end == string_view::npos) {
                        return chunk_scan_state::need_more;
                    }
                    const string_view line = data.view(pos, trailer_end - pos);
                    pos = trailer_end + 2;
                    if (line.empty()) {
                        consumed = pos;
                        return chunk_scan_state::complete;
                    }
                    const size_t colon = line.find(':');
                    if (colon == string_view::npos || colon == 0) {
                        return chunk_scan_state::error;
                    }
                    const string_view name = line.head(colon);
                    const string_view value = http_trim_ows(line.tail(colon + 1));
                    if (!http_is_token(name) || !http_is_valid_field_value(value)) {
                        return chunk_scan_state::error;
                    }
                    if (http_iequals(name, http_key::Content_Length()) ||
                        http_iequals(name, http_key::Transfer_Encoding()) || http_iequals(name, http_key::Host()) ||
                        http_iequals(name, http_key::Trailer()) || http_iequals(name, http_key::Connection()) ||
                        http_iequals(name, http_key::TE()) || http_iequals(name, http_key::Upgrade()) ||
                        http_iequals(name, http_key::Authorization()) ||
                        http_iequals(name, http_key::Proxy_Authorization()) || http_iequals(name, http_key::Cookie()) ||
                        http_iequals(name, http_key::Set_Cookie())) {
                        return chunk_scan_state::error;
                    }
                    trailers[string(name)] = string(value);
                }
            }

            if (chunk_size > max_decoded - min(max_decoded, decoded.size())) {
                return chunk_scan_state::error;
            }
            if (data.size() - pos < chunk_size + 2) {
                return chunk_scan_state::need_more;
            }
            decoded.append(data.view(pos, static_cast<size_t>(chunk_size)));
            pos += static_cast<size_t>(chunk_size);
            if (data.view(pos, 2) != "\r\n") {
                return chunk_scan_state::error;
            }
            pos += 2;
        }
    }

    void parse_parameters(http_request& request) {
        if (!request.query.empty()) {
            url::parse_query(request.query.view(), request.parameters);
        }

        if (request.method.is_post() && !request.body.empty()) {
            const auto content_type = request.content_type();
            if (http_content::is_form_app(content_type)) {
                url::parse_query(request.body.view(), request.form_data);
            } else if (http_content_type_is(content_type, "multipart/form-data")) {
                // RFC 7578: expose text fields as form_data;
                // file parts keep their (basename-sanitized) filename for the application.
                multipart_parser parser;
                vector<multipart_parser::field> fields;
                auto error = multipart_error::none;
                if (!parser.parse(content_type, request.body.view(), fields, error)) {
                    throw_status_error(http_status::bad_request, multipart_error_message(error).data());
                }
                for (auto& field: fields) {
                    if (field.filename.empty()) {
                        request.form_data[field.name] =
                                string(reinterpret_cast<const char*>(field.data.data()), field.data.size());
                    }
                }
            }
        }
    }

    string generate_session_id() { return http_session::generate_id(); }

    NEFORCE_NODISCARD string make_chunk_frame(const string_view chunk) {
        string frame;
        frame.reserve(chunk.size() + 24);
        frame += format("{:x}", chunk.size());
        frame += "\r\n";
        frame.append(chunk.data(), chunk.size());
        frame += "\r\n";
        return frame;
    }

    NEFORCE_NODISCARD string make_chunked_terminator(const flat_unordered_map<string, string>& trailers) {
        string terminator = "0\r\n";
        for (const auto& trailer: trailers) {
            terminator += trailer.first + ": " + trailer.second + "\r\n";
        }
        terminator += "\r\n";
        return terminator;
    }

    NEFORCE_NODISCARD bool send_streaming_response(tcp_socket* client_socket, const http_response& response) {
        http_response prepared = response;
        prepared.body.clear();
        prepared.body_ref = {};
        prepared.suppress_content_length = true;
        erase_header_ci(prepared.headers, "transfer-encoding");
        erase_header_ci(prepared.headers, "content-length");
        erase_header_ci(prepared.headers, "connection");
        prepared.chunked_encoding = !prepared.version.starts_with("HTTP/1.0");
        if (prepared.version.starts_with("HTTP/1.0") || response.close_after_send) {
            // HTTP/1.0 streams are close-delimited; a chunked HTTP/1.1 stream also ends
            // cleanly before the connection is dropped.
            prepared.set_header(http_key::Connection(), "close");
        }
        const bool chunked = prepared.chunked_encoding;

        const string header = prepared.build_header_string();
        try {
            client_socket->send_all(memory_view<const char>(header.data(), header.size()));
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            return false;
        }

        bool writable = true;
        const auto write_chunk = [client_socket, chunked, &writable](const string_view chunk) -> bool {
            if (!writable) {
                return false;
            }
            if (chunk.empty()) {
                // A zero-length chunk is the last-chunk marker, so empty writes are not framed.
                return true;
            }
            try {
                if (chunked) {
                    const string frame = make_chunk_frame(chunk);
                    client_socket->send_all(memory_view<const char>(frame.data(), frame.size()));
                } else {
                    client_socket->send_all(memory_view<const char>(chunk.data(), chunk.size()));
                }
                return true;
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                writable = false;
                return false;
            }
        };

        bool completed = false;
        try {
            response.stream_body(write_chunk);
            completed = writable;
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in HTTP stream body"));
        }
        if (!completed) {
            return false;
        }

        if (chunked) {
            const string terminator = make_chunked_terminator(response.trailers);
            try {
                client_socket->send_all(memory_view<const char>(terminator.data(), terminator.size()));
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                return false;
            }
        }
        return true;
    }


    NEFORCE_NODISCARD bool send_response(tcp_socket* client_socket, const http_response& response,
                                         const bool include_body = true) {
        if (!response.raw_response.empty()) {
            client_socket->send_all(
                    memory_view<const char>(response.raw_response.data(), response.raw_response.size()));
            return true;
        }

        const bool write_body = include_body && response.redirect_url.empty() && response.allows_body();

        if (write_body && response.is_streaming()) {
            return send_streaming_response(client_socket, response);
        }

        if (response.chunked_encoding && write_body) {
            // Chunked framing must be generated from to_string();
            // the body below is the decoded payload and cannot be sent raw.
            const string chunked = response.to_string();
            client_socket->send_all(memory_view<const char>(chunked.data(), chunked.size()));
            return true;
        }

        if (client_socket->is_ssl()) {
            // SSL_write needs one contiguous buffer, so serialize header and body once.
            const string tls_data = include_body ? response.to_string() : response.build_header_string();
            client_socket->send_all(memory_view<const char>(tls_data.data(), tls_data.size()));
            return true;
        }

        const string header = response.build_header_string();

#ifdef NEFORCE_PLATFORM_LINUX
        if (!client_socket->is_ssl() && write_body && !response.body_view().empty()) {
            ::iovec iov[2];
            iov[0].iov_base = const_cast<char*>(header.data());
            iov[0].iov_len = header.size();
            iov[1].iov_base = const_cast<char*>(response.body_view().data());
            iov[1].iov_len = response.body_view().size();

            while (iov[0].iov_len > 0 || iov[1].iov_len > 0) {
                const ssize_t n = ::writev(client_socket->native_handle(), iov, 2);
                if (n <= 0) {
                    NEFORCE_THROW_EXCEPTION(socket_exception("send_response writev failed"));
                }
                auto written = static_cast<size_t>(n);
                if (written >= iov[0].iov_len) {
                    written -= iov[0].iov_len;
                    iov[0].iov_len = 0;
                    iov[1].iov_base = static_cast<char*>(iov[1].iov_base) + written;
                    iov[1].iov_len -= written;
                } else {
                    iov[0].iov_base = static_cast<char*>(iov[0].iov_base) + written;
                    iov[0].iov_len -= written;
                }
            }
            return true;
        }
#endif

        string data = header;
        if (write_body) {
            data += response.body_view();
        }
        client_socket->send_all(memory_view<const char>(data.data(), data.size()));
        return true;
    }

    void add_session_cookie(const http_request& request, http_response& response, http_session* session,
                            const bool created, const http_cookie_name& name) {

        if (session == nullptr || (!created && !session->is_new_session())) {
            return;
        }

        http_cookie session_cookie;
        session_cookie.name = name;
        session_cookie.value = session->session_id();
        session_cookie.http_only = true;

        // Use the transport-layer fact, not a client-controlled forwarding header (RFC 6265 §4.1.2.5).
        // TODO: P2 derive the external HTTPS scheme from a trusted X-Forwarded-Proto when trust_proxy_headers is
        // enabled; behind a TLS-terminating proxy secure_transport is false and session cookies miss the Secure flag.
        const bool is_https = request.secure_transport;
        session_cookie.secure = is_https;
        session_cookie.same_site = is_https ? http_key::Strict() : http_key::Lax();

        response.cookies.emplace_back(move(session_cookie));
        session->touch();
    }

    string html_escape(const string_view input) {
        string escaped;
        escaped.reserve(input.size());
        for (const char c: input) {
            switch (c) {
                case '&':
                    escaped += "&amp;";
                    break;
                case '<':
                    escaped += "&lt;";
                    break;
                case '>':
                    escaped += "&gt;";
                    break;
                case '"':
                    escaped += "&quot;";
                    break;
                case '\'':
                    escaped += "&#39;";
                    break;
                default:
                    escaped += c;
                    break;
            }
        }
        return escaped;
    }

    void send_error_response(tcp_socket* client_socket, const http_status status, const string& message) {
        try {
            http_response error_response;
            error_response.status = status;
            error_response.status_message = http_status_message(status);
            error_response.set_header(http_key::Connection(), "close");
            error_response.set_content_type(http_content::HTML_TEXT());
            error_response.body = "<!DOCTYPE html>"
                                  "<html><head><title>Error</title></head>"
                                  "<body><h1>" +
                                  html_escape(error_response.status_message.view()) +
                                  "</h1>"
                                  "<p>" +
                                  html_escape(message.view()) +
                                  "</p>"
                                  "</body></html>";
            static_cast<void>(send_response(client_socket, error_response));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        }
    }

    bool advance_forward(http_request& request, http_response& response, int& forward_count) {
        if (response.forward_path.empty()) {
            return false;
        }
        if (forward_count == max_forward_count) {
            response = http_response{};
            response.status = http_status::internal_server_error;
            response.status_message = http_status_message(response.status);
            response.set_content_type(http_content::PLAIN_TEXT());
            response.body = "Too many forwards";
            return false;
        }
        ++forward_count;
        request.path = move(response.forward_path);
        request.parameters.clear();
        if (!request.query.empty()) {
            url::parse_query(request.query.view(), request.parameters);
        }
        return true;
    }
} // namespace


http_server::session_manager::session_manager() :
cleanup_running_(true) {
    cleanup_thread_.start(&session_manager::cleanup_expired_sessions, this);
}

http_server::session_manager::~session_manager() {
    {
        lock<mutex> lk(cleanup_mutex_);
        cleanup_running_.store(false);
    }
    cv_.notify_all();
    if (cleanup_thread_.joinable()) {
        cleanup_thread_.join();
    }
}

void http_server::session_manager::set_default_max_lifetime(const seconds lifetime) noexcept {
    unique_lock<shared_mutex> lock(mutex_);
    max_lifetime_ = lifetime;
}

http_server::session_manager::session_ptr http_server::session_manager::acquire_session(const string& session_id,
                                                                                        const bool create) {
    if (!session_id.empty()) {
        session_ptr hit;
        {
            shared_lock<shared_mutex> lock(mutex_);
            const auto session_iter = sessions_.find(session_id);
            if (session_iter != sessions_.end() && session_iter->second->is_valid()) {
                session_iter->second->touch();
                hit = session_iter->second;
            }
        }
        if (hit) {
            emit_event(session_event_type::loaded, session_id);
            return hit;
        }
    }

    if (!create) {
        return nullptr;
    }

    session_ptr result;
    bool replaced_invalid = false;
    bool evicted = false;
    bool created_new = false;
    string evicted_id;
    string new_id;
    {
        unique_lock<shared_mutex> lock(mutex_);
        if (!session_id.empty()) {
            const auto session_iter = sessions_.find(session_id);
            if (session_iter != sessions_.end()) {
                if (session_iter->second->is_valid()) {
                    session_iter->second->touch();
                    result = session_iter->second;
                    new_id = session_id;
                } else {
                    sessions_.erase(session_iter);
                    replaced_invalid = true;
                }
            }
        }

        if (!result) {
            if (max_sessions_ > 0 && sessions_.size() >= max_sessions_) {
                auto oldest = sessions_.begin();
                for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
                    if (it->second->last_access < oldest->second->last_access) {
                        oldest = it;
                    }
                }
                evicted_id = oldest->first;
                evicted = true;
                sessions_.erase(oldest);
            }

            // Session Fixation defense: never adopt a client-chosen identifier.
            // A caller that supplies a stale/unknown ID gets a fresh server-side ID and,
            // because the handle is marked created, a new Set-Cookie.
            new_id = generate_session_id();
            while (sessions_.find(new_id) != sessions_.end()) {
                new_id = generate_session_id();
            }

            auto session = make_shared<http_session>();
            session->id = new_id;
            session->max_lifetime = max_lifetime_;
            const auto pir = sessions_.emplace(new_id, move(session));
            result = pir.first->second;
            created_new = true;
        }
    }

    if (replaced_invalid) {
        emit_event(session_event_type::invalidated, session_id, "replaced invalid session");
    }
    if (evicted) {
        emit_event(session_event_type::removed, evicted_id, "max sessions eviction");
    }
    emit_event(created_new ? session_event_type::created : session_event_type::loaded, new_id);
    return result;
}

http_session* http_server::session_manager::get_session(const string& session_id, const bool create) {
    session_ptr session = acquire_session(session_id, create);
    return session.get();
}

string http_server::session_manager::regenerate_session(http_session& session) {
    const string old_id = session.session_id();
    if (old_id.empty()) {
        return {};
    }

    unique_lock<shared_mutex> lock(mutex_);
    const auto it = sessions_.find(old_id);
    if (it == sessions_.end() || it->second.get() != addressof(session)) {
        return {};
    }

    auto holder = it->second;
    sessions_.erase(it);

    session.regenerate_id();
    string new_id = session.session_id();
    while (sessions_.find(new_id) != sessions_.end()) {
        session.regenerate_id();
        new_id = session.session_id();
    }
    sessions_.emplace(new_id, move(holder));
    return new_id;
}

void http_server::session_manager::remove_session(const string& session_id) {
    bool erased = false;
    {
        unique_lock<shared_mutex> lock(mutex_);
        erased = sessions_.erase(session_id) > 0;
    }
    if (erased) {
        emit_event(session_event_type::removed, session_id);
    }
}

void http_server::session_manager::cleanup_expired_sessions_now() {
    vector<session_event_type> types;
    vector<string> ids;
    vector<string> reasons;
    {
        unique_lock<shared_mutex> lock(mutex_);
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            const auto state = it->second->cleanup_state();
            if (state == http_session_cleanup_state::active) {
                ++it;
                continue;
            }
            const bool expired = state == http_session_cleanup_state::expired;
            const session_event_type type = expired ? session_event_type::expired : session_event_type::invalidated;
            const string reason = expired ? string("expired") : string("invalidated");
            types.push_back(type);
            ids.push_back(it->first);
            reasons.push_back(reason);
            it = sessions_.erase(it);
        }
    }
    for (size_t i = 0; i < ids.size(); ++i) {
        emit_event(types[i], ids[i], reasons[i]);
    }
}

void http_server::session_manager::cleanup_expired_sessions() {
    while (cleanup_running_) {
        cleanup_expired_sessions_now();
        unique_lock<mutex> lk(cleanup_mutex_);
        cv_.wait_for(lk, cleanup_interval_, [&] { return !cleanup_running_.load(); });
    }
}

bool http_server::session_manager::session_exists(const string& session_id) const noexcept {
    shared_lock<shared_mutex> lk(mutex_);
    const auto it = sessions_.find(session_id);
    return it != sessions_.end() && it->second->is_valid();
}

size_t http_server::session_manager::session_count() const noexcept {
    shared_lock<shared_mutex> lk(mutex_);
    return sessions_.size();
}

void http_server::session_manager::set_cleanup_interval(const seconds interval) noexcept {
    cleanup_interval_ = interval;
}

void http_server::session_manager::set_max_sessions(const size_t max) noexcept { max_sessions_ = max; }

void http_server::session_manager::set_event_handler(session_event_handler handler) {
    lock<mutex> lk(event_mutex_);
    event_handler_ = move(handler);
}

session_event_handler http_server::session_manager::event_handler() const {
    lock<mutex> lk(event_mutex_);
    return event_handler_;
}

void http_server::session_manager::emit_event(const session_event_type type, const string& session_id,
                                              const string& reason) const {
    session_event_handler handler;
    {
        lock<mutex> lk(event_mutex_);
        handler = event_handler_;
    }
    if (!handler) {
        return;
    }
    session_event event;
    event.type = type;
    event.session_id = session_id;
    event.timestamp = datetime::now();
    event.reason = reason;
    try {
        handler(event);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // A throwing handler must never break session bookkeeping.
    }
}

bool http_server::config_frozen() const noexcept {
    if (stopping_.load()) {
        return true;
    }
    if (server_ && server_->is_running()) {
        return true;
    }
    try {
        return http3_running();
    } catch (...) {
        return true;
    }
}

void http_server::set_session_store(unique_ptr<http::session_store> store) noexcept {
    if (config_frozen()) {
        return;
    }
    session_store_ = move(store);
    if (session_store_ && session_event_handler_) {
        try {
            session_store_->set_event_handler(session_event_handler_);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }
}

http::session_store* http_server::session_store() noexcept { return session_store_.get(); }

void http_server::set_session_event_handler(session_event_handler handler) {
    if (config_frozen()) {
        return;
    }
    session_event_handler_ = handler;
    session_manager_.set_event_handler(handler);
    if (session_store_) {
        session_store_->set_event_handler(move(handler));
    }
}

const http_cookie_name& http_server::cookie_name() const noexcept { return cookie_name_; }

void http_server::set_session_cleanup_interval(seconds interval) noexcept {
    if (!config_frozen()) {
        session_manager_.set_cleanup_interval(interval);
    }
}

void http_server::set_max_sessions(size_t max) noexcept {
    if (!config_frozen()) {
        session_manager_.set_max_sessions(max);
    }
}

void http_server::set_upgrade_handler(string protocol, function<bool(http_request&, tcp_socket*)> handler) {
    if (config_frozen()) {
        return;
    }
    upgrade_handlers_[move(protocol)] = move(handler);
}

void http_server::set_pre_body_handler(pre_body_handler handler) {
    if (config_frozen()) {
        return;
    }
    pre_body_handler_ = move(handler);
}

ports http_server::port() const noexcept { return server_->port(); }

bool http_server::is_running() const noexcept { return server_->is_running() || http3_running(); }

http_request http_server::parse_request(tcp_socket* client_socket, const byte_size max_header_size,
                                        const byte_size max_body_size, const size_t max_header_count,
                                        const milliseconds body_read_timeout, const milliseconds request_read_timeout,
                                        string& pending, const pre_body_handler& pre_body_handler,
                                        const atomic<bool>* stopping) {

    const auto original_timeout = client_socket->get_receive_timeout();

    optional<steady_clock::time_point> deadline;
    if (request_read_timeout.count() > 0) {
        deadline = steady_clock::now() + request_read_timeout;
    }
    // Re-arm the socket timeout before every receive so a slow client cannot stretch a request forever:
    // the effective timeout is min(per-recv body_read_timeout, remaining total request deadline).
    const auto arm_timeout = [&]() {
        milliseconds timeout = body_read_timeout;
        if (deadline.has_value()) {
            const auto now = steady_clock::now();
            if (now >= *deadline) {
                throw_status_error(http_status::request_timeout, "Request timeout while reading request");
            }
            const auto remaining = time_cast<milliseconds>(*deadline - now);
            if (remaining.count() <= 0) {
                throw_status_error(http_status::request_timeout, "Request timeout while reading request");
            }
            if (timeout.count() <= 0 || remaining < timeout) {
                timeout = remaining;
            }
        }
        if (timeout.count() > 0) {
            client_socket->set_receive_timeout(timeout);
        }
    };

    auto restore_timeout_func = [&] {
        if (original_timeout.has_value()) {
            client_socket->set_receive_timeout(original_timeout.value());
        }
    };
    scope_exit<decltype(restore_timeout_func)> restore_timeout(restore_timeout_func);

    char buffer[8192];

    // tcp_socket reports timeouts by throwing on this platform;
    // translate any I/O failure while reading a request into RFC 9110 §15.5.9 Request Timeout.
    const auto receive_or_timeout = [&](const memory_view<char> view) -> ssize_t {
        arm_timeout();
        if (!client_socket->is_ssl()) {
            // Plain TCP: wait in short slices so a stop request can wake an idle keep-alive reader even when
            // the platform's shutdown() does not interrupt a blocked recv(). TLS sockets keep the OS timeout
            // and are woken by shutdown() + CancelIoEx() in perform_stop().
            const auto read_started = steady_clock::now();
            for (;;) {
                if (stopping != nullptr && stopping->load()) {
                    NEFORCE_THROW_EXCEPTION(http_exception("Server is shutting down"));
                }
                const auto now = steady_clock::now();
                if (deadline.has_value() && now >= *deadline) {
                    throw_status_error(http_status::request_timeout, "Request timeout while reading request");
                }
                if (body_read_timeout.count() > 0 &&
                    time_cast<milliseconds>(now - read_started).count() >= body_read_timeout.count()) {
                    throw_status_error(http_status::request_timeout, "Request timeout while reading request");
                }
                if (wait_readable_slice(client_socket->native_handle(), milliseconds{50})) {
                    break;
                }
            }
        }
        try {
            return client_socket->receive(view);
        } catch (const http_exception&) {
            throw;
        } catch (const exception&) {
            if (stopping != nullptr && stopping->load()) {
                NEFORCE_THROW_EXCEPTION(http_exception("Server is shutting down"));
            }
            throw_status_error(http_status::request_timeout, "Request timeout while reading request");
        } catch (...) {
            if (stopping != nullptr && stopping->load()) {
                NEFORCE_THROW_EXCEPTION(http_exception("Server is shutting down"));
            }
            throw_status_error(http_status::request_timeout, "Request timeout while reading request");
        }
    };

    for (;;) {
        const size_t header_end = pending.find("\r\n\r\n");
        if (header_end == string::npos) {
            if (pending.size() > max_header_size.bytes()) {
                throw_status_error(http_status::header_fields_too_large, "Request header too large");
            }
            const ssize_t bytes_read = receive_or_timeout(memory_view<char>(buffer));
            if (bytes_read <= 0) {
                // A received timeout surfaces as 0 on this platform;
                // report RFC 9110 §15.5.9 Request Timeout rather than 400.
                throw_status_error(http_status::request_timeout, "Request timeout while reading headers");
            }
            pending.append(buffer, bytes_read);
            continue;
        }

        if (header_end + 4 > max_header_size.bytes()) {
            throw_status_error(http_status::header_fields_too_large, "Request header too large");
        }

        // Parse the request line and headers once from the received buffer,
        // then consume exactly one request so pipelined requests stay buffered.
        http_request request = http_request::parse(pending.view(0, header_end + 4));
        request.secure_transport = client_socket->is_ssl();
        if (const auto endpoint = client_socket->remote_endpoint()) {
            request.remote_address = endpoint->to_ip_string();
        }

        if (request.version != "HTTP/1.1" && request.version != "HTTP/1.0") {
            throw_status_error(http_status::http_version_not_supported, "HTTP version not supported");
        }

        if (max_header_count > 0 && request.headers.size() > max_header_count) {
            throw_status_error(http_status::header_fields_too_large, "Too many request headers");
        }

        bool expect_continue = false;
        const string_view expect_value = request.header_ci("Expect");
        if (!expect_value.empty()) {
            if (!ascii_iequal(expect_value, "100-continue")) {
                throw_status_error(http_status::expectation_failed, "Unsupported Expect header");
            }
            expect_continue = true;
        }

        size_t content_length = 0;
        const string_view content_length_value = request.header_ci("Content-Length");
        if (!content_length_value.empty()) {
            try {
                content_length = uinteger64::parse(content_length_value).value();
            } catch (...) {
                throw_status_error(http_status::bad_request, "Invalid Content-Length");
            }
        }

        const string_view transfer_encoding = request.header_ci("Transfer-Encoding");
        const bool has_content_length = !content_length_value.empty();
        const bool has_transfer_encoding = !transfer_encoding.empty();
        if (has_content_length && has_transfer_encoding) {
            // RFC 9112 §6.3: a message with both framing mechanisms is a request-smuggling vector and MUST be rejected.
            throw_status_error(http_status::bad_request, "Content-Length and Transfer-Encoding are mutually exclusive");
        }

        bool is_chunked = false;
        if (has_transfer_encoding) {
            size_t pos = 0;
            bool seen_chunked = false;
            string_view last_coding;
            while (pos <= transfer_encoding.size()) {
                size_t comma = transfer_encoding.find(',', pos);
                if (comma == string_view::npos) {
                    comma = transfer_encoding.size();
                }
                const string_view coding = http_trim_ows(transfer_encoding.view(pos, comma - pos));
                if (seen_chunked) {
                    // RFC 9112 §6.1: chunked must be the final coding and must not be applied twice.
                    throw_status_error(http_status::bad_request, "Duplicate chunked transfer coding");
                }
                if (!http_iequals(coding, "chunked")) {
                    // This server only decodes chunked; any other coding cannot be safely passed through (RFC 9112 §6.1).
                    throw_status_error(http_status::not_implemented, "Unsupported transfer coding");
                }
                seen_chunked = true;
                last_coding = coding;
                pos = comma + 1;
                if (comma == transfer_encoding.size()) {
                    break;
                }
            }
            if (!http_iequals(last_coding, "chunked")) {
                // RFC 9112 §6.1: the final transfer coding must be chunked for a server that only implements chunked framing.
                throw_status_error(http_status::bad_request, "Unsupported Transfer-Encoding");
            }
            is_chunked = true;
        }
        if (is_chunked && request.version == "HTTP/1.0") {
            throw_status_error(http_status::bad_request, "Chunked transfer encoding requires HTTP/1.1");
        }

        if (pre_body_handler) {
            http_response early_response;
            if (!pre_body_handler(request, early_response)) {
                early_response.version = request.version;
                early_response.close_after_send = true;
                early_response.set_header(http_key::Connection(), "close");
                throw pre_body_response_exception{move(request), move(early_response)};
            }
        }

        const size_t body_start = header_end + 4;
        size_t consumed = 0;

        if (expect_continue && request.version == "HTTP/1.1") {
            if (has_content_length && content_length > max_body_size.bytes()) {
                throw_status_error(http_status::payload_too_large, "Request body too large");
            }
            http_response continue_response;
            continue_response.version = "HTTP/1.1";
            continue_response.status = http_status::continue_;
            continue_response.headers.clear();
            const string continue_head = continue_response.build_header_string();
            client_socket->send_all(memory_view<const char>(continue_head.data(), continue_head.size()));
        }

        if (is_chunked) {
            const byte_size raw_limit = max_body_size + max_header_size + 1_KB;
            string decoded;
            flat_unordered_map<string, string> trailers;
            for (;;) {
                size_t used = 0;
                const chunk_scan_state state =
                        scan_chunked_body(pending.view(body_start), decoded, used, trailers, max_body_size.bytes());
                if (state == chunk_scan_state::complete) {
                    request.body = move(decoded);
                    request.trailers = move(trailers);
                    consumed = body_start + used;
                    break;
                }
                if (state == chunk_scan_state::error) {
                    throw_status_error(http_status::bad_request, "Malformed chunked body");
                }
                if (pending.size() - body_start >= raw_limit.bytes()) {
                    throw_status_error(http_status::payload_too_large, "Request body too large");
                }
                const ssize_t n = receive_or_timeout(memory_view<char>(buffer));
                if (n <= 0) {
                    throw_status_error(http_status::request_timeout, "Request timeout while reading body");
                }
                pending.append(buffer, n);
            }
        } else {
            if (content_length > max_body_size.bytes()) {
                throw_status_error(http_status::payload_too_large, "Request body too large");
            }

            const size_t body_received = pending.size() - body_start;
            if (body_received < content_length) {
                size_t remaining = content_length - body_received;
                pending.reserve(body_start + content_length);

                while (remaining > 0) {
                    const size_t to_read = (remaining < sizeof(buffer)) ? remaining : sizeof(buffer);
                    const ssize_t n = receive_or_timeout(memory_view<char>(static_cast<char*>(buffer), to_read));

                    if (n <= 0) {
                        throw_status_error(http_status::request_timeout, "Request timeout while reading body");
                    }

                    pending.append(static_cast<char*>(buffer), n);
                    remaining -= n;
                }
            }
            if (content_length > 0) {
                request.body.assign(pending.view(body_start, content_length));
            }
            consumed = body_start + content_length;
        }

        pending.erase(0, consumed);
        return request;
    }
}

void http_server::prepare_dispatch(http_request& request) {
    request.trust_forwarded_headers = trust_proxy_headers;
    parse_parameters(request);
    auto& manager = session_manager_;
    auto* store = session_store_.get();
    const string session_id(request.cookie(cookie_name_.cookie_name()));
    if (store != nullptr) {
        // Pluggable backend: load eagerly when the client presents a session cookie so backend failures map to
        // 503 before the handler runs instead of silently minting a fresh anonymous session and replacing the cookie.
        request.session = nullptr;
        http::session_store* const store_ptr = store;
        bool loaded_hit = false;
        if (!session_id.empty()) {
            optional<http_session> loaded;
            try {
                loaded = store_ptr->load(session_id);
            } catch (const exception& e) {
                if (!session_store_fail_open) {
                    if (error_log) {
                        try {
                            error_log(&request, http_status::service_unavailable, e.what());
                            // NOLINTNEXTLINE(bugprone-empty-catch)
                        } catch (...) {
                            // ignore
                        }
                    }
                    throw_status_error(http_status::service_unavailable, "Session store unavailable");
                }
                loaded = none;
            }
            if (loaded && loaded->is_valid()) {
                auto existing = make_shared<http_session>(move(*loaded));
                if (session_max_lifetime > 0_s) {
                    existing->max_lifetime = session_max_lifetime;
                }
                // Resolve through the handle so created_ follows is_new_session():
                // a loaded session must not re-emit Set-Cookie,
                // while a genuinely new stored session keeps the legacy behavior.
                request.set_shared_session_resolver([existing]() -> shared_ptr<http_session> { return existing; });
                loaded_hit = true;
            }
        }
        if (!loaded_hit && request.session.materialized() == nullptr) {
            const seconds lifetime = session_max_lifetime;
            request.set_shared_session_resolver([store_ptr, lifetime]() -> shared_ptr<http_session> {
                // Only reached for a genuine miss or fail-open; a new server-generated id is minted lazily on touch.
                auto fresh = make_shared<http_session>();
                fresh->id = http_session::generate_id();
                fresh->max_lifetime = lifetime;
                return fresh;
            });
        }
    } else {
        // Apply the default lifetime once in start();
        // taking the session table write lock on every request blocks HTTP/2 handlers holding
        // the connection stream lock during server shutdown.
        if (!session_id.empty()) {
            if (auto existing = manager.acquire_session(session_id, false)) {
                request.session.set_session(move(existing));
            }
        }

        if (request.session.materialized() == nullptr) {
            request.set_shared_session_resolver(
                    [&manager, id = session_id]() { return manager.acquire_session(id, true); });
        }
    }
}

void http_server::finish_dispatch(http_request& request, http_response& response) {
    http_session* session = request.session.materialized();
    if (session != nullptr && session_rotation_interval > 0_s && session->is_valid() &&
        session->age() >= session_rotation_interval) {
        // Periodic id rotation: old id becomes invalid and the next response carries the new cookie.
        static_cast<void>(regenerate_session(request));
    }
    add_session_cookie(request, response, request.session.materialized(), request.session.created(), cookie_name_);
    persist_session(request);
}

#ifdef NEFORCE_STANDARD_20
struct http_server::async_http1_session final : enable_shared_from_this<async_http1_session> {
public:
    async_http1_session(http_server& server, unique_ptr<tcp_socket> socket, reactor& ctx,
                        shared_ptr<connection_accounting> accounting) :
    server_(server),
    socket_(move(socket)),
    ctx_(&ctx),
    lifetime_(server.lifetime_),
    accounting_(move(accounting)) {
        read_buffer_.resize(static_cast<size_t>(16UL) * 1024UL);
        handle_ = socket_ != nullptr ? socket_->native_handle() : 0;
    }

    void start() {
        if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }
        if (handle_ != 0 && !registered_) {
            server_.register_active_socket(handle_);
            registered_ = true;
        }
        auto self = shared_from_this();
        post_event([self] { self->schedule_read(); });
    }

    void request_close() noexcept { closing_.store(true); }

    NEFORCE_NODISCARD shared_ptr<int> token() const noexcept { return token_; }

    void post_event(function<void()> event) {
        bool dispatch = false;
        {
            lock<mutex> lk(event_mutex_);
            events_.push_back(move(event));
            if (!dispatching_) {
                dispatching_ = true;
                dispatch = true;
            }
        }
        if (!dispatch) {
            return;
        }

        for (;;) {
            function<void()> next;
            {
                lock<mutex> lk(event_mutex_);
                if (events_.empty()) {
                    dispatching_ = false;
                    return;
                }
                next = move(events_.front());
                events_.pop_front();
            }
            try {
                next();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
            } catch (...) {
                NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in async HTTP/1 event"));
            }
        }
    }

    NEFORCE_NODISCARD bool request_ready() const {
        return has_complete_request(pending_, server_.max_server_header_size.bytes());
    }

    void schedule_read() {
        if (in_dispatch_) {
            need_read_ = true;
            return;
        }
        in_dispatch_ = true;
        do {
            need_read_ = false;
            read_once();
        } while (need_read_);
        in_dispatch_ = false;
    }

    void cancel_read_timer() noexcept {
        if (!read_timer_.has_value()) {
            return;
        }
        try {
            static_cast<void>(ctx_->cancel_timer(*read_timer_));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        read_timer_.reset();
    }

    void arm_read_timer() {
        cancel_read_timer();
        if (closing_.load() || socket_ == nullptr || !reading_request_) {
            return;
        }

        const auto now = steady_clock::now();
        bool have_deadline = false;
        milliseconds best{0};

        if (server_.request_read_timeout.count() > 0) {
            const auto elapsed = time_cast<milliseconds>(now - request_started_);
            if (elapsed >= server_.request_read_timeout) {
                server_.report_parse_error(http_status::request_timeout, "Request timeout while reading request",
                                           nullptr);
                send_error(http_status::request_timeout, "Request Timeout");
                return;
            }
            best = server_.request_read_timeout - elapsed;
            have_deadline = true;
        }
        if (server_.body_read_timeout.count() > 0) {
            const auto elapsed = time_cast<milliseconds>(now - last_progress_);
            if (elapsed >= server_.body_read_timeout) {
                server_.report_parse_error(http_status::request_timeout, "Request timeout while reading request",
                                           nullptr);
                send_error(http_status::request_timeout, "Request Timeout");
                return;
            }
            const auto idle_remaining = server_.body_read_timeout - elapsed;
            if (!have_deadline || idle_remaining < best) {
                best = idle_remaining;
                have_deadline = true;
            }
        }

        if (!have_deadline) {
            return;
        }

        best = max(best, milliseconds{1});

        try {
            auto self = shared_from_this();
            read_timer_ =
                    ctx_->schedule_timer(best, [self]() { self->post_event([self] { self->check_read_timeout(); }); });
        } catch (...) {
            read_timer_.reset();
        }
    }

    void check_read_timeout() {
        read_timer_.reset();
        if (closing_.load() || socket_ == nullptr) {
            return;
        }
        if (!lifetime_->load() || server_.stopping_.load()) {
            close();
            return;
        }
        const auto now = steady_clock::now();
        if (reading_request_) {
            if ((server_.request_read_timeout.count() > 0 &&
                 time_cast<milliseconds>(now - request_started_) >= server_.request_read_timeout) ||
                (server_.body_read_timeout.count() > 0 &&
                 time_cast<milliseconds>(now - last_progress_) >= server_.body_read_timeout)) {
                server_.report_parse_error(http_status::request_timeout, "Request timeout while reading request",
                                           nullptr);
                send_error(http_status::request_timeout, "Request Timeout");
                return;
            }
            arm_read_timer();
        }
    }

    void read_once() {
        if (!lifetime_->load() || closing_.load() || !keep_alive_ || socket_ == nullptr) {
            close();
            return;
        }
        if (server_.stopping_.load()) {
            close();
            return;
        }
        if (server_.max_keep_alive_requests > 0 && processed_ >= server_.max_keep_alive_requests) {
            close();
            return;
        }
        if (request_ready()) {
            process_next();
            return;
        }
        if (pending_.size() > server_.max_server_header_size.bytes() + server_.max_server_body_size.bytes()) {
            server_.report_parse_error(http_status::payload_too_large, "Request too large", nullptr);
            send_error(http_status::payload_too_large, "Request too large");
            return;
        }

        if (!reading_request_) {
            reading_request_ = true;
            request_started_ = steady_clock::now();
            last_progress_ = request_started_;
        }
        arm_read_timer();
        auto self = shared_from_this();
        _NEFORCE inner::spawn_callback(
                ctx_->get_executor(),
                socket_->async_read_some(memory_view<char>(read_buffer_.data(), read_buffer_.size())),
                [self](result<size_t> outcome) {
                    const error_code ec = outcome ? error_code{} : outcome.error();
                    const size_t bytes = outcome ? *outcome : 0;
                    self->post_event([self, ec, bytes] {
                        if (!self->lifetime_->load() || self->closing_.load() || self->server_.stopping_.load()) {
                            self->close();
                            return;
                        }
                        if (ec || bytes == 0) {
                            self->close();
                            return;
                        }
                        self->pending_.append(self->read_buffer_.data(), bytes);
                        self->last_progress_ = steady_clock::now();
                        self->schedule_read();
                    });
                });
    }

    void process_next() {
        reading_request_ = false;
        cancel_read_timer();
        http_request request;
        try {
            request = http_server::parse_request(socket_.get(), server_.max_server_header_size,
                                                 server_.max_server_body_size, server_.max_header_count,
                                                 server_.body_read_timeout, server_.request_read_timeout, pending_,
                                                 server_.pre_body_handler_, &server_.stopping_);
        } catch (const pre_body_response_exception& e) {
            keep_alive_ = false;
            send_response(e.response, !e.request.method.is_head(), true, e.request.version);
            return;
        } catch (const http_exception& e) {
            if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
                close();
                return;
            }
            const auto code =
                    e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
            if (static_cast<uint16_t>(code) >= 500) {
                NEFORCE_REPORT_EXCEPTION(e);
            }
            server_.report_parse_error(code, string_view(e.what()), nullptr);
            send_error(code, http_status_message(code));
            return;
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            server_.report_parse_error(http_status::internal_server_error, string_view(e.what()), nullptr);
            send_error(http_status::internal_server_error, "Internal Server Error");
            return;
        } catch (...) {
            server_.report_parse_error(http_status::internal_server_error, "Unknown internal error", nullptr);
            send_error(http_status::internal_server_error, "Unknown internal error");
            return;
        }

        if (socket_ != nullptr && socket_->is_ssl()) {
            request.set_header(http_key::X_Forwarded_Proto(), "https");
        }

        if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }

        if (request.method.is_connect()) {
            // TODO: P2 support CONNECT/Upgrade in async HTTP/1, or reject enabling async HTTP/1 with exclusive
            // upgrade handlers at start(); the current async mode returns 501 for both.
            send_error(http_status::not_implemented, "CONNECT is not supported in async HTTP/1 mode");
            return;
        }
        if (!request.header("Upgrade").empty()) {
            send_error(http_status::not_implemented, "Protocol upgrades are not supported in async HTTP/1 mode");
            return;
        }

        const bool keep = request.is_keep_alive();
        const bool head = request.method.is_head();
        const string version = request.version;

        auto self = shared_from_this();
        server_.handle_request_with_forward_async(
                move(request),
                // NOLINTNEXTLINE(bugprone-exception-escape)
                [self, keep, head, version](http_request& /*request*/, http_response response) mutable {
                    // NOLINTNEXTLINE(bugprone-exception-escape)
                    self->post_event([self, keep, head, version, response = move(response)]() mutable {
                        if (!self->lifetime_->load() || self->closing_.load() || self->server_.stopping_.load() ||
                            self->socket_ == nullptr) {
                            self->close();
                            return;
                        }
                        const bool alive = keep && !response.close_after_send;
                        self->send_response(move(response), !head, !alive, version);
                    });
                });
    }

    void send_error(const http_status status, const string& message) {
        try {
            http_response response;
            response.status = status;
            response.status_message = http_status_message(status);
            response.set_content_type(http_content::HTML_TEXT());
            response.body = "<!DOCTYPE html><html><head><title>Error</title></head><body><h1>" +
                            response.status_message + "</h1><p>" + message + "</p></body></html>";
            keep_alive_ = false;
            send_response(move(response), true, true, "HTTP/1.1");
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            close();
        }
    }

    void send_response(http_response response, const bool include_body, const bool close_after, const string& version) {
        if (socket_ == nullptr) {
            return;
        }

        if (response.raw_response.empty()) {
            response.version = version;
            erase_header_ci(response.headers, "connection");
            if (close_after) {
                response.set_header(http_key::Connection(), "close");
            } else if (version.starts_with("HTTP/1.0")) {
                response.set_header(http_key::Connection(), "keep-alive");
            }
            if (include_body && response.redirect_url.empty() && response.allows_body() && response.is_streaming()) {
                // HTTP/1.0 has no chunked framing, so the stream is delimited by closing the connection.
                write_close_ = close_after || version.starts_with("HTTP/1.0");
                stream_body_response(response);
                return;
            }
            write_data_ = include_body ? response.to_string() : response.build_header_string();
        } else {
            write_data_ = move(response.raw_response);
        }
        write_offset_ = 0;
        write_close_ = close_after;
        write_next();
    }

    void stream_body_response(const http_response& response) {
        if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }
        http_response prepared = response;
        prepared.body.clear();
        prepared.body_ref = {};
        prepared.suppress_content_length = true;
        erase_header_ci(prepared.headers, "transfer-encoding");
        erase_header_ci(prepared.headers, "content-length");
        erase_header_ci(prepared.headers, "connection");
        prepared.chunked_encoding = !prepared.version.starts_with("HTTP/1.0");
        if (prepared.version.starts_with("HTTP/1.0") || write_close_) {
            prepared.set_header(http_key::Connection(), "close");
        }
        const bool chunked = prepared.chunked_encoding;

        // The event-driven session normally writes non-blocking; a streaming producer
        // must block so that a slow client creates backpressure instead of unbounded buffering.
        if (socket_->is_nonblocking() && !socket_->set_nonblocking(false)) {
            close();
            return;
        }
        if (server_.response_write_timeout.count() > 0) {
            socket_->set_send_timeout(server_.response_write_timeout);
        }

        const string header = prepared.build_header_string();
        try {
            socket_->send_all(memory_view<const char>(header.data(), header.size()));
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            close();
            return;
        }

        bool writable = true;
        const auto write_chunk = [this, chunked, &writable](const string_view chunk) -> bool {
            if (!writable) {
                return false;
            }
            if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
                writable = false;
                return false;
            }
            if (chunk.empty()) {
                // A zero-length chunk is the last-chunk marker, so empty writes are not framed.
                return true;
            }
            try {
                if (chunked) {
                    const string frame = make_chunk_frame(chunk);
                    socket_->send_all(memory_view<const char>(frame.data(), frame.size()));
                } else {
                    socket_->send_all(memory_view<const char>(chunk.data(), chunk.size()));
                }
                return true;
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                writable = false;
                return false;
            }
        };

        bool completed = false;
        try {
            response.stream_body(write_chunk);
            completed = writable;
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in HTTP stream body"));
        }
        if (!completed) {
            close();
            return;
        }
        if (closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }

        if (chunked) {
            const string terminator = make_chunked_terminator(response.trailers);
            try {
                socket_->send_all(memory_view<const char>(terminator.data(), terminator.size()));
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                close();
                return;
            }
        }
        on_write_complete();
    }

    void write_next() {
        if (socket_ == nullptr || !lifetime_->load() || closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }
        if (write_offset_ >= write_data_.size()) {
            on_write_complete();
            return;
        }

        auto self = shared_from_this();
        _NEFORCE inner::spawn_callback(
                ctx_->get_executor(),
                socket_->async_write_some(memory_view<const char>(write_data_.data() + write_offset_,
                                                                  write_data_.size() - write_offset_)),
                [self](result<size_t> outcome) {
                    const error_code ec = outcome ? error_code{} : outcome.error();
                    const size_t bytes = outcome ? *outcome : 0;
                    self->post_event([self, ec, bytes] {
                        if (!self->lifetime_->load() || self->closing_.load() || self->server_.stopping_.load()) {
                            self->close();
                            return;
                        }
                        if (ec || bytes == 0) {
                            self->close();
                            return;
                        }
                        self->write_offset_ += bytes;
                        if (self->write_offset_ < self->write_data_.size()) {
                            self->write_next();
                        } else {
                            self->on_write_complete();
                        }
                    });
                });
    }

    void on_write_complete() {
        if (!lifetime_->load() || closing_.load() || server_.stopping_.load()) {
            close();
            return;
        }
        if (write_close_) {
            close();
            return;
        }
        ++processed_;
        if (server_.max_keep_alive_requests > 0 && processed_ >= server_.max_keep_alive_requests) {
            close();
            return;
        }
        schedule_read();
    }

    void close() {
        keep_alive_ = false;
        reading_request_ = false;
        cancel_read_timer();
        if (registered_) {
            registered_ = false;
            if (lifetime_->load()) {
                try {
                    server_.unregister_active_socket(handle_);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception&) {
                }
            }
        }
        if (socket_) {
            try {
                ctx_->remove_fd(handle_);
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
            socket_.reset();
        }
        pending_.clear();
        accounting_.reset();
    }

    http_server& server_;
    unique_ptr<tcp_socket> socket_;
    reactor* ctx_;
    shared_ptr<atomic<bool>> lifetime_;
    shared_ptr<connection_accounting> accounting_;
    optional<size_t> read_timer_;
    steady_clock::time_point request_started_;
    steady_clock::time_point last_progress_;
    bool reading_request_{false};
    native_socket_type handle_{0};
    bool registered_{false};
    atomic<bool> closing_{false};
    shared_ptr<int> token_{make_shared<int>(0)};
    vector<char> read_buffer_;
    string pending_;
    string write_data_;
    size_t write_offset_{0};
    size_t processed_{0};
    bool write_close_{false};
    bool keep_alive_{true};
    bool in_dispatch_{false};
    bool need_read_{false};
    mutex event_mutex_;
    deque<function<void()>> events_;
    bool dispatching_{false};
};

#endif

void http_server::register_active_socket(const native_socket_type handle) {
    lock<mutex> lk(active_socket_mutex_);
    active_sockets_.push_back(handle);
}

void http_server::unregister_active_socket(const native_socket_type handle) noexcept {
    lock<mutex> lk(active_socket_mutex_);
    for (auto it = active_sockets_.begin(); it != active_sockets_.end(); ++it) {
        if (*it == handle) {
            active_sockets_.erase(it);
            break;
        }
    }
    for (auto it = idle_sockets_.begin(); it != idle_sockets_.end(); ++it) {
        if (*it == handle) {
            idle_sockets_.erase(it);
            break;
        }
    }
}

void http_server::mark_socket_idle(const native_socket_type handle) {
    lock<mutex> lk(active_socket_mutex_);
    for (const auto existing: idle_sockets_) {
        if (existing == handle) {
            return;
        }
    }
    idle_sockets_.push_back(handle);
}

void http_server::mark_socket_busy(const native_socket_type handle) noexcept {
    try {
        lock<mutex> lk(active_socket_mutex_);
        for (auto it = idle_sockets_.begin(); it != idle_sockets_.end(); ++it) {
            if (*it == handle) {
                idle_sockets_.erase(it);
                break;
            }
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }
}

void http_server::shutdown_idle_sockets() noexcept {
    lock<mutex> lk(active_socket_mutex_);
    for (const native_socket_type handle: idle_sockets_) {
        // Only signal end-of-stream; the owning tcp_socket keeps handle ownership and closes it exactly once.
        // Closing here would race with handle reuse by another connection/test on Windows.
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(::shutdown(handle, SD_BOTH));
        static_cast<void>(::CancelIoEx(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handle)), nullptr));
#else
        static_cast<void>(::shutdown(handle, SHUT_RDWR));
#endif
    }
    idle_sockets_.clear();
}

bool http_server::metrics_endpoint_enabled() const noexcept { return metrics_endpoint_enabled_; }

size_t http_server::active_connections() const noexcept { return active_connections_.load(); }

size_t http_server::active_socket_count() const noexcept {
    lock<mutex> lk(active_socket_mutex_);
    return active_sockets_.size();
}

void http_server::shutdown_active_sockets() noexcept {
    lock<mutex> lk(active_socket_mutex_);
    for (const native_socket_type handle: active_sockets_) {
        // Never closesocket from another thread: that races with the owning tcp_socket's destructor and
        // can close a recycled handle that now belongs to an unrelated connection. shutdown() wakes
        // blocking recv/send while leaving ownership and the final close with the owner.
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(::shutdown(handle, SD_BOTH));
        static_cast<void>(::CancelIoEx(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handle)), nullptr));
#else
        static_cast<void>(::shutdown(handle, SHUT_RDWR));
#endif
    }
}

struct http_server::connection_accounting {
    http_server* server{nullptr};
    shared_ptr<atomic<bool>> life;
    string client_ip;
    bool count_ip{false};
    atomic<bool> released_{false};

    void release() noexcept {
        bool expected = false;
        if (!released_.compare_exchange_strong(expected, true)) {
            return;
        }
        if (server != nullptr && life && life->load()) {
            server->release_connection_accounting(client_ip, count_ip, life);
        }
    }

    ~connection_accounting() { release(); }
};

void http_server::release_connection_accounting(const string& client_ip, const bool count_ip,
                                                shared_ptr<atomic<bool>> life) noexcept {
    try {
        if (!life || !life->load()) {
            return;
        }
        const size_t remaining = active_connections_.fetch_sub(1) - 1;
        try {
            http_metrics::instance().gauge(http_metric_server_active, {}, static_cast<int64_t>(remaining));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        if (count_ip && !client_ip.empty()) {
            lock<mutex> lk(conn_mutex_);
            const auto it = conn_per_ip_.find(client_ip);
            if (it != conn_per_ip_.end() && --it->second == 0) {
                conn_per_ip_.erase(it);
            }
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

void http_server::reconcile_ws_accounting() noexcept {
    // TODO: P2 reconcile WebSocket per-IP/active accounting synchronously when a session closes; the current deferred
    // approximation only corrects counters on the next accept or at stop.
    try {
        const auto sessions = static_cast<size_t>(ws_server_.session_count());
        lock<mutex> lk(ws_accounting_mutex_);
        while (ws_accounting_.size() > sessions) {
            ws_accounting_.pop_back();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

void http_server::handle_client(unique_ptr<tcp_socket> client_socket) {
    // TODO: P3 long-term event-driven HTTP/1 connection handling would remove one reactor-pool thread per connection;
    // current bounded worker pool + total/read/write deadlines is intentional for this production scope.
    if (http3_tcp_isolated_) {
        return;
    }
    // Opportunistically reap WebSocket sessions whose close handshake has completed;
    // avoids retaining weak references until the next upgrade.
    ws_server_.sweep_sessions();
    reconcile_ws_accounting();

    const native_socket_type handle = client_socket->native_handle();
    register_active_socket(handle);
    auto socket_cleanup = [this, handle]() noexcept { unregister_active_socket(handle); };
    scope_exit<decltype(socket_cleanup)> socket_guard(socket_cleanup);
    const auto detach_socket = [&]() noexcept {
        socket_guard.release();
        unregister_active_socket(handle);
    };


    if (response_write_timeout.count() > 0) {
        // Bounded write: a client that stops reading must not pin a worker thread forever.
        client_socket->set_send_timeout(response_write_timeout);
    }

    string client_ip;
    bool count_ip = false;
    if (max_connections_per_ip > 0) {
        const auto endpoint = client_socket->remote_endpoint();
        if (endpoint.has_value()) {
            client_ip = endpoint.value().to_ip_string();
            lock<mutex> lk(conn_mutex_);
            if (conn_per_ip_[client_ip] >= max_connections_per_ip) {
                return;
            }
            ++conn_per_ip_[client_ip];
            count_ip = true;
        }
    }

    // Connection accounting is owned by this shared guard and transferred to long-lived upgraded connections
    // (HTTP/2, WebSocket/custom upgrades, async HTTP/1 sessions) instead of being released when handle_client returns.
    auto accounting = make_shared<connection_accounting>();
    accounting->server = this;
    accounting->life = lifetime_;
    accounting->client_ip = client_ip;
    accounting->count_ip = count_ip;
    {
        const size_t active = active_connections_.fetch_add(1) + 1;
        try {
            http_metrics::instance().gauge(http_metric_server_active, {}, static_cast<int64_t>(active));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }
    }

    // ALPN h2 detection: If the TLS handshake is agreed to h2, the HTTP/2 connection is directly initiated
    if (client_socket->is_ssl()) {
        const auto* ssl_sock = dynamic_cast<ssl_socket*>(client_socket.get());
        if (ssl_sock != nullptr) {
            const string alpn = ssl_sock->get_alpn_negotiated();
            if (alpn == "h2") {
                detach_socket();
                start_http2_connection(make_shared<http2_connection>(move(client_socket), *ctx_), nullptr, accounting);
                return;
            }
        }
    }

#ifdef NEFORCE_STANDARD_20
    if (enable_async_http1 && !client_socket->is_ssl() && !pre_body_handler_) {
        detach_socket();
        handle_client_async(unique_ptr<tcp_socket>(client_socket.release()), accounting);
        return;
    }
#endif

    bool keep_alive = true;
    string pending;
    size_t processed = 0;

    while (keep_alive && (max_keep_alive_requests == 0 || processed < max_keep_alive_requests)) {
        if (stopping_.load()) {
            keep_alive = false;
            break;
        }
        mark_socket_idle(handle);
        try {
            http_request request =
                    parse_request(client_socket.get(), max_server_header_size, max_server_body_size, max_header_count,
                                  body_read_timeout, request_read_timeout, pending, pre_body_handler_, &stopping_);
            mark_socket_busy(handle);

            if (client_socket->is_ssl()) {
                request.set_header(http_key::X_Forwarded_Proto(), "https");
            }

            if (enable_connect && request.method.is_connect()) {
                detach_socket();
                handle_connect(move(client_socket), request);
                return;
            }

            if (try_upgrade(client_socket, request, accounting)) {
                detach_socket();
                return;
            }

            // NOLINTNEXTLINE(clang-analyzer-cplusplus.Move)
            http_response response = handle_request_with_forward(request);
            const bool include_body = !request.method.is_head();
            keep_alive = request.is_keep_alive();
            ++processed;

            if (!pending.empty() && keep_alive && response.raw_response.empty() && !response.is_streaming() &&
                (max_keep_alive_requests == 0 || processed < max_keep_alive_requests) &&
                has_complete_request(pending, max_server_header_size.bytes())) {
                string batch = include_body ? response.to_string() : response.build_header_string();
                while (keep_alive && !pending.empty() &&
                       (max_keep_alive_requests == 0 || processed < max_keep_alive_requests) &&
                       has_complete_request(pending, max_server_header_size.bytes())) {
                    http_request next = parse_request(client_socket.get(), max_server_header_size, max_server_body_size,
                                                      max_header_count, body_read_timeout, request_read_timeout,
                                                      pending, pre_body_handler_, &stopping_);
                    if (client_socket->is_ssl()) {
                        next.set_header(http_key::X_Forwarded_Proto(), "https");
                    }
                    http_response next_response = handle_request_with_forward(next);
                    const bool next_include_body = !next.method.is_head();
                    batch += next_include_body ? next_response.to_string() : next_response.build_header_string();
                    keep_alive = next.is_keep_alive();
                    ++processed;
                }
                client_socket->send_all(memory_view<const char>(batch.data(), batch.size()));
                continue;
            }

            // NOLINTNEXTLINE(clang-analyzer-cplusplus.Move)
            if (!send_response(client_socket.get(), response, include_body)) {
                // A broken stream cannot be framed any further; drop the connection.
                keep_alive = false;
            }
            if (response.is_streaming() && response.version.starts_with("HTTP/1.0")) {
                // An HTTP/1.0 stream has no chunked framing and is delimited by EOF.
                keep_alive = false;
            }
            if (response.close_after_send) {
                keep_alive = false;
            }
            if (stopping_.load()) {
                keep_alive = false;
            }
        } catch (const pre_body_response_exception& e) {
            static_cast<void>(send_response(client_socket.get(), e.response, !e.request.method.is_head()));
            keep_alive = false;
        } catch (const http_exception& e) {
            if (!stopping_.load()) {
                const auto code =
                        e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
                if (static_cast<uint16_t>(code) >= 500 && code != http_status::not_implemented &&
                    code != http_status::http_version_not_supported) {
                    NEFORCE_REPORT_EXCEPTION(e);
                }
                report_parse_error(code, string_view(e.what()), nullptr);
                send_error_response(client_socket.get(), code, http_status_message(code));
            }
            keep_alive = false;
        } catch (const exception& e) {
            if (!stopping_.load()) {
                NEFORCE_REPORT_EXCEPTION(e);
                report_parse_error(http_status::internal_server_error, string_view(e.what()), nullptr);
                send_error_response(client_socket.get(), http_status::internal_server_error, "Internal Server Error");
            }
            keep_alive = false;
        } catch (...) {
            if (!stopping_.load()) {
                report_parse_error(http_status::internal_server_error, "Unknown internal error", nullptr);
                send_error_response(client_socket.get(), http_status::internal_server_error, "Unknown internal error");
            }
            keep_alive = false;
        }
    }
}

bool http_server::try_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request,
                              const shared_ptr<connection_accounting>& accounting) {
    const string upgrade = request.header("Upgrade");
    const string connection = request.header("Connection");

    bool connection_upgrade = false;
    auto tokens = connection.view();
    while (!tokens.empty()) {
        const auto end = tokens.find(',');
        if (http_iequals(tokens.substr(0, end).trim(), "upgrade")) {
            connection_upgrade = true;
            break;
        }
        if (end == string_view::npos) {
            break;
        }
        tokens = tokens.tail(end + 1);
    }
    if (upgrade.empty() || !connection_upgrade) {
        return false;
    }

    http_response websocket_policy;
    if (http_iequals(upgrade.view(), "websocket")) {
        prepare_dispatch(request);
        websocket_policy.status = http_status::switching_protocols;
        auto& filters = router_.middleware_chain();
        const bool passed = filters.execute_pre_filters(request, websocket_policy);
        if (passed && websocket_policy.status == http_status::switching_protocols) {
            filters.execute_filters(request, websocket_policy);
        }
        filters.execute_post_filters(request, websocket_policy);
        if (!passed || websocket_policy.status != http_status::switching_protocols) {
            if (websocket_policy.status == http_status::switching_protocols) {
                websocket_policy.status = http_status::forbidden;
                websocket_policy.status_message = http_status_message(websocket_policy.status);
            }
            websocket_policy.set_header("Connection", "close");
            static_cast<void>(send_response(client_socket.get(), websocket_policy));
            return true;
        }
    }

    {
        const string proto_lower = upgrade.lowercase();
        const auto it = upgrade_handlers_.find(proto_lower);
        if (it != upgrade_handlers_.end() && it->second) {
            if (it->second(request, client_socket.get())) {
                static_cast<void>(client_socket.release());
                if (accounting) {
                    lock<mutex> lk(ws_accounting_mutex_);
                    custom_accounting_.push_back(accounting);
                }
                return true;
            }
            return false;
        }
    }

    if (!client_socket->is_ssl() && upgrade.lowercase() == "h2c") {
        {
            lock<mutex> lk(h2c_mutex_);
            if (h2_stopping_ || (max_h2_connections > 0 && h2_connections_.size() >= max_h2_connections)) {
                return false;
            }
        }
        return try_h2c_upgrade(client_socket, request, accounting);
    }

    if (enable_websocket) {
        const string upgrade_lower = upgrade.lowercase();
        if (upgrade_lower == "websocket") {
            // RFC 6455 §4.2.1: the opening handshake MUST be a GET over HTTP/1.1 with Host and Sec-WebSocket-Version: 13.
            if (!request.method.is_get() || request.version != "HTTP/1.1" || request.header(http_key::Host()).empty()) {
                send_error_response(client_socket.get(), http_status::bad_request, "Invalid WebSocket handshake");
                return true;
            }
            const string_view requested_version = request.header(http_key::Sec_WebSocket_Version());
            if (requested_version != "13") {
                http_response upgrade_required;
                upgrade_required.status = http_status::upgrade_required;
                upgrade_required.status_message = "Upgrade Required";
                upgrade_required.set_header(http_key::Sec_WebSocket_Version(), "13");
                static_cast<void>(send_response(client_socket.get(), upgrade_required));
                return true;
            }
            const string_view key = request.header(http_key::Sec_WebSocket_Key());
            if (key.empty()) {
                send_error_response(client_socket.get(), http_status::bad_request, "Missing Sec-WebSocket-Key");
                return true;
            }
            // Sec-WebSocket-Key must decode to exactly 16 random bytes.
            const string decoded_key = base64_decode(key);
            if (decoded_key.size() != 16) {
                send_error_response(client_socket.get(), http_status::bad_request, "Invalid Sec-WebSocket-Key");
                return true;
            }

            // Route lookup MUST happen before the 101 is sent;
            // otherwise a missing route would leave the client with an upgraded socket.
            if (!ws_server_.can_upgrade(request.path)) {
                send_error_response(client_socket.get(), http_status::not_found, "No WebSocket route");
                return true;
            }
            if (max_websocket_sessions > 0 && ws_server_.session_count() >= max_websocket_sessions) {
                http_response busy;
                busy.status = http_status::service_unavailable;
                busy.status_message = http_status_message(busy.status);
                busy.set_header(http_key::Connection(), "close");
                busy.set_content_type(http_content::PLAIN_TEXT());
                busy.body = "Too many WebSocket sessions";
                static_cast<void>(send_response(client_socket.get(), busy));
                return true;
            }

            string accept = compute_websocket_accept(key);

            http_response upgrade_response = move(websocket_policy);
            upgrade_response.status = http_status::switching_protocols;
            upgrade_response.status_message = "Switching Protocols";
            upgrade_response.set_header("Upgrade", "websocket");
            upgrade_response.set_header("Connection", "Upgrade");
            upgrade_response.set_header("Sec-WebSocket-Accept", move(accept));
            const string ws_subprotocol = ws_server_.select_subprotocol(request);
            if (!ws_subprotocol.empty()) {
                upgrade_response.set_header(http_key::Sec_WebSocket_Protocol(), ws_subprotocol);
            }

            const string_view ws_extensions = request.header("Sec-WebSocket-Extensions");
#ifdef NEFORCE_SUPPORT_ZLIB
            if (!ws_extensions.empty()) {
                const auto deflate_cfg = websocket_deflate::config::negotiate(ws_extensions);
                if (deflate_cfg.active) {
                    upgrade_response.set_header("Sec-WebSocket-Extensions", deflate_cfg.to_response_header());
                }
            }
#endif

            if (!send_response(client_socket.get(), upgrade_response)) {
                return true;
            }

            // Ownership of the socket always transfers to the WebSocket layer,
            // even when the route lookup fails (the 101 was already sent).
            if (ws_server_.handle_upgrade(request, move(client_socket)) && accounting) {
                lock<mutex> lk(ws_accounting_mutex_);
                ws_accounting_.push_back(accounting);
            }
            return true;
        }
    }

    http_response not_impl;
    not_impl.status = http_status::not_implemented;
    not_impl.status_message = "Not Implemented";
    not_impl.set_content_type(http_content::PLAIN_TEXT());
    not_impl.body = "Unsupported upgrade protocol";
    static_cast<void>(send_response(client_socket.get(), not_impl));
    return true;
}

void http_server::handle_connect(const unique_ptr<tcp_socket>& client_socket, http_request& request) {
    // TODO: P2 enforce a global CONNECT tunnel count and total tunnel lifetime in http_server, and reject CONNECT
    // requests carrying a body before buffering them; proxy-filter limits are currently advisory only.
    const string_view path = request.path.view();

    // RFC 9110 §9.3.6: authority-form is host:port; IPv6 literals are bracketed,
    // so the port separator is the last ':' outside brackets.
    size_t colon = string_view::npos;
    if (path.starts_with("[")) {
        const size_t close = path.find("]:");
        if (close != string_view::npos) {
            colon = close + 1;
        }
    } else {
        colon = path.rfind(':');
    }

    if (colon == string_view::npos) {
        send_error_response(client_socket.get(), http_status::bad_request, "Invalid CONNECT target");
        return;
    }

    string host(path.view(0, colon));
    if (host.starts_with("[") && host.ends_with("]")) {
        host = host.view(1, host.size() - 2);
    }
    const string_view port_str = path.view(colon + 1);
    uint16_t port_num = 0;
    try {
        const uint64_t parsed_port = uinteger64::parse(port_str).value();
        if (parsed_port == 0 || parsed_port > 65535) {
            throw http_exception("Port out of range");
        }
        port_num = static_cast<uint16_t>(parsed_port);
    } catch (...) {
        send_error_response(client_socket.get(), http_status::bad_request, "Invalid port in CONNECT target");
        return;
    }

    bool target_allowed = false;
    for (const auto& entry: connect_allowlist) {
        if (entry.empty()) {
            continue;
        }
        string allowed_host = entry;
        uint16_t allowed_port = 0;
        bool has_port = false;
        if (entry.starts_with("[")) {
            const size_t close = entry.find("]:");
            if (close != string::npos) {
                allowed_host = string(entry.view(1, close - 1));
                try {
                    allowed_port = static_cast<uint16_t>(uinteger64::parse(entry.view().tail(close + 2)).value());
                    has_port = true;
                } catch (...) {
                    continue;
                }
            } else if (entry.ends_with("]")) {
                allowed_host = string(entry.view(1, entry.size() - 2));
            }
        } else {
            const size_t sep = entry.rfind(':');
            if (sep != string::npos && entry.find(':') == sep) {
                allowed_host = string(entry.head(sep));
                try {
                    allowed_port = static_cast<uint16_t>(uinteger64::parse(entry.view().tail(sep + 1)).value());
                    has_port = true;
                } catch (...) {
                    continue;
                }
            }
        }
        if (http_iequals(allowed_host.view(), host.view()) && (!has_port || allowed_port == port_num)) {
            target_allowed = true;
            break;
        }
    }
    if (!target_allowed) {
        send_error_response(client_socket.get(), http_status::forbidden, "CONNECT target is not allowed");
        return;
    }

    tcp_client tunnel(*ctx_);
    tunnel.set_connect_timeout(milliseconds(10000));
    if (!tunnel.connect(host, ports{port_num})) {
        send_error_response(client_socket.get(), http_status::bad_gateway, "Failed to connect to tunnel target");
        return;
    }

    http_response established;
    established.version = request.version;
    established.status = http_status::ok;
    established.status_message = "Connection Established";
    established.headers.clear();
    established.suppress_content_length = true;
    static_cast<void>(send_response(client_socket.get(), established));

    const auto client_fd = client_socket->native_handle();
    const auto tunnel_fd = tunnel.socket().native_handle();

    char buffer[8192];
    bool client_read_open = true;
    bool tunnel_read_open = true;

    // Bidirectional relay with half-close support: when one direction reaches EOF,
    // shutdown its write side and keep draining the other direction (RFC 9110 §9.3.6 CONNECT tunnel semantics).
    while (client_read_open || tunnel_read_open) {
        ::pollfd fds[2];
        int nfds = 0;
        if (client_read_open) {
            fds[nfds].fd = client_fd;
            fds[nfds].events = POLLIN;
            fds[nfds].revents = 0;
            ++nfds;
        }
        if (tunnel_read_open) {
            fds[nfds].fd = tunnel_fd;
            fds[nfds].events = POLLIN;
            fds[nfds].revents = 0;
            ++nfds;
        }
        if (nfds == 0) {
            break;
        }

        // Idle tunnels must not pin a worker thread forever.
#ifdef NEFORCE_PLATFORM_WINDOWS
        const int ret = ::WSAPoll(fds, nfds, 60000);
        if (ret < 0) {
            if (::WSAGetLastError() == WSAEINTR) {
                continue;
            }
            break;
        }
#else
        const int ret = ::poll(fds, nfds, 60000);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
#endif
        if (ret == 0) {
            break;
        }

        bool abort_tunnel = false;
        for (int i = 0; i < nfds && !abort_tunnel; ++i) {
            const auto revents = fds[i].revents;
            if (revents == 0) {
                continue;
            }
            const bool from_client = fds[i].fd == client_fd;
            tcp_socket& src = from_client ? *client_socket : tunnel.socket();
            tcp_socket& dst = from_client ? tunnel.socket() : *client_socket;
            bool& src_read_open = from_client ? client_read_open : tunnel_read_open;
            const auto dst_fd = from_client ? tunnel_fd : client_fd;

            if ((revents & (POLLERR | POLLNVAL)) != 0) {
                src_read_open = false;
                continue;
            }
            if ((revents & (POLLIN | POLLHUP)) == 0) {
                continue;
            }

            const ssize_t n = src.receive(memory_view<char>(buffer));
            if (n <= 0) {
                src_read_open = false;
                // Propagate half-close to the peer's write side.
#ifdef NEFORCE_PLATFORM_WINDOWS
                ::shutdown(dst_fd, SD_SEND);
#else
                ::shutdown(dst_fd, SHUT_WR);
#endif
                continue;
            }

            try {
                dst.send_all(memory_view<const char>(buffer, static_cast<size_t>(n)));
            } catch (...) {
                abort_tunnel = true;
            }
        }
        if (abort_tunnel) {
            break;
        }
    }
}

struct http_server::async_forward_state : enable_shared_from_this<http_server::async_forward_state> {
    http_server* server{nullptr};
    shared_ptr<http_request> request;
    optional<inner::request_observation> observation;
    int forward_count{0};
    steady_clock::time_point started{steady_clock::now()};
    function<void(http_request&, http_response)> callback;

    NEFORCE_NODISCARD milliseconds elapsed() const noexcept {
        return time_cast<milliseconds>(steady_clock::now() - started);
    }

    void run() {
        auto self = shared_from_this();
        server->router_.dispatch_async(request, [self](http_request& dispatched, http_response response) {
            if (advance_forward(dispatched, response, self->forward_count)) {
                self->run();
                return;
            }

            self->server->finish_dispatch(dispatched, response);
            self->observation->finish(response);
            if (self->server->access_log) {
                try {
                    self->server->access_log(dispatched, response, self->elapsed());
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
            }
            self->callback(dispatched, move(response));
        });
    }
};

#ifdef NEFORCE_STANDARD_20
void http_server::handle_client_async(unique_ptr<tcp_socket> client_socket,
                                      shared_ptr<connection_accounting> accounting) {
    if (stopping_.load() || !lifetime_->load()) {
        return;
    }
    client_socket->set_nonblocking(true);
    const auto session = make_shared<async_http1_session>(*this, move(client_socket), *ctx_, move(accounting));
    const weak_ptr<async_http1_session> weak_session = session;
    track_async_session(session->token(), [weak_session]() {
        if (const auto alive = weak_session.lock()) {
            alive->request_close();
        }
    });
    session->start();
}
#endif

void http_server::track_async_session(const weak_ptr<int> token, function<void()> closer) {
    lock<mutex> lk(async_sessions_mutex_);
    vector<async_session_entry> alive;
    alive.reserve(async_sessions_.size() + 1);
    for (auto& entry: async_sessions_) {
        if (!entry.token.expired()) {
            alive.push_back(move(entry));
        }
    }
    alive.push_back(async_session_entry{token, move(closer)});
    async_sessions_.swap(alive);
}

void http_server::close_async_sessions() noexcept {
    vector<async_session_entry> entries;
    {
        lock<mutex> lk(async_sessions_mutex_);
        entries.swap(async_sessions_);
    }
    for (auto& entry: entries) {
        if (!entry.token.expired() && entry.closer) {
            try {
                entry.closer();
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
            }
        }
    }
}

void http_server::handle_request_with_forward_async(http_request request,
                                                    function<void(http_request&, http_response)> cb) {
    auto state = make_shared<async_forward_state>();
    state->server = this;
    state->request = make_shared<http_request>(move(request));
    state->observation.emplace(*state->request);
    try {
        prepare_dispatch(*state->request);
    } catch (const http_exception& e) {
        http_response response;
        response.status = e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
        response.status_message = http_status_message(response.status);
        report_parse_error(response.status, string_view(e.what()), state->request.get());
        state->observation->finish(response);
        cb(*state->request, move(response));
        return;
    }
    state->callback = move(cb);
    state->run();
}

http_response http_server::handle_request_with_forward(http_request& request) {
    const auto started = steady_clock::now();
    inner::request_observation observation(request);
    prepare_dispatch(request);
    int forward_count = 0;
    http_response response;

    do {
        response = router_.handle_request(request);
    } while (advance_forward(request, response, forward_count));
    finish_dispatch(request, response);
    observation.finish(response);
    if (access_log) {
        try {
            access_log(request, response, time_cast<milliseconds>(steady_clock::now() - started));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }
    return response;
}

http_server::http_server(ports port, reactor& ioc, size_t worker_count) :
ctx_(&ioc),
server_(make_unique<tcp_server>(port, ioc, worker_count)) {
    server_->set_client_handler([this](unique_ptr<tcp_socket> sock) { this->handle_client(move(sock)); });
}

bool http_server::try_h2c_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request,
                                  const shared_ptr<connection_accounting>& accounting) {
    const string_view settings = request.header("HTTP2-Settings");
    if (settings.empty()) {
        send_error_response(client_socket.get(), http_status::bad_request, "Missing HTTP2-Settings");
        return true;
    }
    const auto client_settings = decode_http2_settings_header(settings);
    if (!client_settings) {
        send_error_response(client_socket.get(), http_status::bad_request, "Invalid HTTP2-Settings");
        return true;
    }
    {
        lock<mutex> lk(h2c_mutex_);
        if (h2_connections_.size() >= max_h2c_upgrades) {
            return false;
        }
    }

    http_response upgrade;
    upgrade.version = request.version;
    upgrade.status = http_status::switching_protocols;
    upgrade.status_message = "Switching Protocols";
    upgrade.set_header("Connection", "Upgrade");
    upgrade.set_header("Upgrade", "h2c");
    if (!send_response(client_socket.get(), upgrade)) {
        return true;
    }
    try {
        auto conn = make_shared<http2_connection>(move(client_socket), *ctx_);
        conn->apply_initial_client_settings(*client_settings);
        start_http2_connection(conn, &request, accounting);
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
    return true;
}

void http_server::start_http2_connection(const shared_ptr<http2_connection>& conn, http_request* upgrade_request,
                                         const shared_ptr<connection_accounting>& accounting) {
    conn->set_router(&router_);
    conn->application_ = this;
    conn->set_max_concurrent_streams(h2_max_concurrent_streams);
    if (h2_max_request_body_size.bytes() > 0) {
        conn->set_max_request_body_size(h2_max_request_body_size);
    }
    const weak_ptr<http2_connection> weak_conn1 = conn;
    const auto forget = [this, weak_conn1, accounting](uint32_t) {
        if (const auto closing = weak_conn1.lock()) {
            lock<mutex> lk(h2c_mutex_);
            h2_connections_.erase(_NEFORCE remove(h2_connections_.begin(), h2_connections_.end(), closing),
                                  h2_connections_.end());
            h2_drained_.notify_all();
        }
        if (accounting) {
            // Release as soon as the close notification fires instead of waiting for the last shared_ptr to the
            // connection (reactor/event references may outlive the close callback under load).
            accounting->release();
        }
    };
    lock<recursive_mutex> connection_guard(conn->stream_mutex_);
    {
        lock<mutex> lk(h2c_mutex_);
        if (h2_stopping_ || (max_h2_connections > 0 && h2_connections_.size() >= max_h2_connections)) {
            return;
        }
        conn->set_close_handler(forget);
        h2_connections_.push_back(conn);
    }
    if (upgrade_request != nullptr) {
        auto request = make_shared<http_request>(*upgrade_request);
        const weak_ptr<http2_connection> weak_conn2 = conn;
        conn->set_client_preface_handler([this, request = move(request), weak_conn2]() {
            const auto connection = weak_conn2.lock();
            if (!connection) {
                return;
            }
            request->version = "HTTP/2";
            const bool head = request->method.is_head();
            http_response response = handle_request_with_forward(*request);
            if (head) {
                response.body.clear();
                response.body_ref = {};
                response.stream_body = {};
            }
            connection->stop_writer();
            connection->send_http_response(1, response, true);
        });
    }
    try {
        conn->start();
    } catch (...) {
        forget(0);
        throw;
    }
}

http_server::http_server(ports port, reactor& ioc, ssl_context ctx, size_t worker_count) :
ctx_(&ioc),
server_(make_unique<ssl_server>(port, ioc, worker_count)) {
    auto* ssl_srv = dynamic_cast<ssl_server*>(server_.get());
    if (ssl_srv != nullptr) {
        ctx.set_alpn_protos({"h2", "http/1.1"});
        ssl_srv->set_ssl_context(move(ctx));
        ssl_srv->set_sni_manager(&sni_);
        ssl_srv->set_handshake_observer([](const milliseconds elapsed) {
            try {
                http_metrics::instance().observe(string(http_metric_server_tls_handshake), {},
                                                 static_cast<double>(elapsed.count()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // Metrics must never break the handshake path.
            }
        });
    }
    server_->set_client_handler([this](unique_ptr<tcp_socket> sock) { this->handle_client(move(sock)); });
}

struct http_server::http3_listener {
    struct session_worker {
        shared_ptr<atomic<bool>> done;
        thread worker;
    };

    http3_server_config config;
    http_server* application = nullptr;
    atomic<bool> running{true};
    thread worker;
    unique_ptr<quic_udp_server> server;
    ports port;
    mutex state_mutex;
    mutex sessions_mutex;
    vector<session_worker> sessions;
    size_t accepting = 0;

    bool ensure_server() {
        lock<mutex> lock(state_mutex);
        if (server != nullptr) {
            return true;
        }
        try {
            server = make_unique<quic_udp_server>(port == ports::undef ? config.port : port, config.certificate_pem,
                                                  config.private_key_pem, config.verify_client,
                                                  config.client_trust_store);
            port = server->port();
            return true;
        } catch (...) {
            return false;
        }
    }

    void run() {
        const size_t accept_workers = config.max_connections < 4 ? config.max_connections : 4;
        vector<thread> acceptors;
        try {
            sessions.reserve(config.max_connections);
            acceptors.reserve(accept_workers);
            for (size_t i = 0; i < accept_workers; ++i) {
                acceptors.emplace_back([this] {
                    try {
                        while (running.load()) {
                            reap_sessions(false);
                            bool admitted = false;
                            {
                                lock<mutex> guard(sessions_mutex);
                                if (accepting + sessions.size() < config.max_connections) {
                                    ++accepting;
                                    admitted = true;
                                }
                            }
                            if (!admitted) {
                                this_thread::sleep_for_ms(10);
                                continue;
                            }
                            shared_ptr<quic_udp_transport> transport;
                            try {
                                transport = server->accept(config.accept_timeout);
                                // NOLINTNEXTLINE(bugprone-empty-catch)
                            } catch (...) {
                                // ignore
                            }
                            if (transport != nullptr && running.load()) {
                                session_worker session;
                                try {
                                    auto done = make_shared<atomic<bool>>(false);
                                    session.done = done;
                                    session.worker = thread([this, transport = move(transport), done] {
                                        try {
                                            const http3_server_options response_options{config.response_workers,
                                                                                        config.max_pending_requests,
                                                                                        config.max_pending_bytes};
                                            http3_server h3(*transport, application->router_, response_options);
                                            h3.application_ = application;
                                            h3.start();
                                            while (running.load() && transport->connected()) {
                                                this_thread::sleep_for_ms(10);
                                            }
                                            if (transport->connected()) {
                                                const auto deadline = steady_clock::now() + config.drain_timeout;
                                                while (!h3.start_graceful_shutdown() && transport->connected() &&
                                                       steady_clock::now() < deadline) {
                                                    this_thread::sleep_for_ms(5);
                                                }
                                                const auto now = steady_clock::now();
                                                if (now < deadline) {
                                                    h3.drain(time_cast<milliseconds>(deadline - now));
                                                }
                                                const auto remaining = deadline - steady_clock::now();
                                                if (remaining > milliseconds(0)) {
                                                    transport->drain(time_cast<milliseconds>(remaining));
                                                }
                                            }
                                            transport->close_connection(http3_error::no_error);
                                            // NOLINTNEXTLINE(bugprone-empty-catch)
                                        } catch (...) {
                                            // Session failures must not stop the listener.
                                        }
                                        *done = true;
                                    });
                                    lock<mutex> guard(sessions_mutex);
                                    sessions.push_back(move(session));
                                } catch (...) {
                                    running = false;
                                    if (session.worker.joinable()) {
                                        session.worker.join();
                                    }
                                }
                            }
                            {
                                lock<mutex> guard(sessions_mutex);
                                --accepting;
                            }
                        }
                    } catch (...) {
                        running = false;
                    }
                });
            }
        } catch (...) {
            running = false;
        }
        for (auto& acceptor: acceptors) {
            if (acceptor.joinable()) {
                acceptor.join();
            }
        }
        reap_sessions(true);
    }

    void reap_sessions(const bool all) {
        lock<mutex> guard(sessions_mutex);
        for (auto it = sessions.begin(); it != sessions.end();) {
            if (all || *it->done) {
                thread completed = move(it->worker);
                it = sessions.erase(it);
                if (completed.joinable()) {
                    completed.join();
                }
            } else {
                ++it;
            }
        }
    }
};

bool http_server::enable_http3(http3_server_config config) {
    if (config.certificate_pem.empty() || config.private_key_pem.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/3 requires certificate and private key PEM"));
    }
    if (config.verify_client && config.client_trust_store == nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("HTTP/3 client authentication requires a trust store"));
    }
    if (config.max_connections == 0 || config.accept_timeout.count() <= 0 || config.accept_timeout.count() > 10000 ||
        config.response_workers == 0 || config.max_pending_requests == 0 || config.max_pending_bytes.bytes() == 0 ||
        config.max_pending_bytes.bytes() > numeric_traits<size_t>::max() || config.drain_timeout < milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid HTTP/3 listener limits"));
    }
    if (inner::in_http3_request_callback()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Cannot configure HTTP/3 from an HTTP/3 request callback"));
    }
    vector<byte_vector> chain;
    const byte_vector probe{'h', '3'};
    byte_vector signature;
    uint16_t scheme = 0;
    if (!quic_certificate_chain_to_der(config.certificate_pem.view(), chain) ||
        !quic_tls13_sign(config.private_key_pem.view(), probe, signature, scheme) ||
        !quic_tls13_verify(chain.front(), scheme, probe, signature)) {
        return false;
    }
    lock<mutex> lifecycle(lifecycle_mutex_);
    const bool isolate_tcp = config.verify_client && !config.allow_tcp_with_client_auth;
    if (isolate_tcp && server_->is_running()) {
        return false;
    }
    const bool running = is_running();
    const bool previous_isolated = http3_tcp_isolated_.load();
    if (config.client_trust_store != nullptr) {
        config.client_trust_store = make_shared<x509_store>(*config.client_trust_store);
    }
    if (isolate_tcp) {
        http3_tcp_isolated_ = true;
    }
    stop_http3_listener();
    {
        lock<mutex> lock(http3_mutex_);
        http3_listener_ = make_unique<http3_listener>();
        http3_listener_->config = move(config);
        http3_listener_->application = this;
        if (!http3_listener_->ensure_server()) {
            http3_listener_.reset();
            http3_tcp_isolated_.store(previous_isolated);
            return false;
        }
    }
    if (running) {
        if (!start_http3_listener()) {
            http3_tcp_isolated_.store(previous_isolated);
            return false;
        }
        return true;
    }
    http3_tcp_isolated_ = isolate_tcp;
    return true;
}

bool http_server::disable_http3() noexcept {
    if (inner::in_http3_request_callback()) {
        return false;
    }
    lock<mutex> lifecycle(lifecycle_mutex_);
    const bool enabled = http3_port() != 0;
    stop_http3_listener();
    http3_tcp_isolated_.store(false);
    return enabled;
}

bool http_server::http3_running() const noexcept {
    lock<mutex> lock(http3_mutex_);
    return http3_listener_ != nullptr && http3_listener_->running.load() && http3_listener_->worker.joinable();
}

ports http_server::http3_port() const noexcept {
    lock<mutex> lock(http3_mutex_);
    return http3_listener_ == nullptr ? ports::undef : http3_listener_->port;
}

bool http_server::start_http3_listener() {
    lock<mutex> lock(http3_mutex_);
    if (http3_listener_ == nullptr) {
        return false;
    }
    auto* listener = http3_listener_.get();
    if (listener->worker.joinable()) {
        return listener->running.load();
    }
    try {
        listener->running = true;
        listener->worker = thread([listener] { listener->run(); });
        return true;
    } catch (...) {
        listener->running = false;
        return false;
    }
}

void http_server::stop_http3_listener() noexcept {
    unique_ptr<http3_listener> listener;
    {
        lock<mutex> lock(http3_mutex_);
        listener = move(http3_listener_);
    }
    if (listener == nullptr) {
        return;
    }
    listener->running = false;
    if (listener->worker.joinable()) {
        listener->worker.join();
    }
}

bool http_server::start(const int backlog) {
    if (inner::in_http3_request_callback()) {
        return false;
    }
    lock<mutex> lifecycle(lifecycle_mutex_);
    stopping_.store(false);
    lifetime_->store(true);
    session_manager_.set_default_max_lifetime(session_max_lifetime);
    server_->set_max_connections(max_connections);
    if (http3_tcp_isolated_) {
        return start_http3_listener();
    }
    {
        lock<mutex> guard(h2c_mutex_);
        h2_stopping_ = false;
    }
    const bool started = server_->start(backlog);
    if (started && http3_port() != 0 && !start_http3_listener()) {
        shutdown_active_sockets();
        server_->stop();
        return false;
    }
    return started;
}

void http_server::drain_http2_connections() {
    vector<shared_ptr<http2_connection>> connections;
    {
        lock<mutex> guard(h2c_mutex_);
        h2_stopping_ = true;
        connections = h2_connections_;
    }
    for (const auto& connection: connections) {
        connection->start_graceful_shutdown(h2_drain_timeout);
    }
    connections.clear();
    {
        unique_lock<mutex> guard(h2c_mutex_);
        if (h2_drain_timeout > milliseconds(0)) {
            h2_drained_.wait_for(guard, h2_drain_timeout, [this] { return h2_connections_.empty(); });
        }
        connections.swap(h2_connections_);
    }
    for (const auto& connection: connections) {
        lock<recursive_mutex> guard(connection->stream_mutex_);
        connection->close_connection(http2_error::no_error);
    }
}

void http_server::stop() noexcept {
    if (inner::in_http3_request_callback()) {
        if (inner::in_http3_request_callback(this)) {
            lock<mutex> guard(http3_mutex_);
            if (http3_listener_ != nullptr) {
                http3_listener_->running = false;
            }
        }
        return;
    }
    if (ctx_->running_in_this_thread()) {
        // HTTP handlers execute on the reactor pool; joining those threads from here would self-join/deadlock.
        // Mark the stop request and run the blocking teardown on a dedicated thread once this handler yields.
        stopping_.store(true);
        bool expected = false;
        if (deferred_stop_running_.compare_exchange_strong(expected, true)) {
            try {
                // TODO: P2 the deferred stop thread captures raw this; destroying http_server from a reactor handler
                // can race with teardown. Use shared lifetime/owner-thread shutdown instead of detach.
                thread([this]() noexcept {
                    perform_stop();
                    deferred_stop_running_.store(false);
                }).detach();
            } catch (...) {
                deferred_stop_running_.store(false);
            }
        }
        return;
    }
    perform_stop();
}

void http_server::perform_stop() noexcept {
    try {
        lock<mutex> lifecycle(lifecycle_mutex_);
        stopping_.store(true);
        try {
            server_->begin_shutdown();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        try {
            drain_http2_connections();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        }
        stop_http3_listener();
        // Stop accepting new requests on detached async sessions and notify them to close.
        close_async_sessions();
        // Waking handlers that are blocked waiting for the next keep-alive request keeps shutdown fast;
        // busy handlers get the graceful window to finish their current response.
        shutdown_idle_sockets();
        // Graceful window: let in-flight HTTP/1 handlers finish their current response before forcing sockets closed.
        if (shutdown_grace_timeout.count() > 0) {
            const auto deadline = steady_clock::now() + shutdown_grace_timeout;
            while (server_->active_connection_count() > 0 && steady_clock::now() < deadline) {
                this_thread::sleep_for_ms(5);
            }
        }
        shutdown_active_sockets();
        try {
            ws_server_.stop();
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        {
            vector<shared_ptr<connection_accounting>> released;
            lock<mutex> lk(ws_accounting_mutex_);
            released.swap(ws_accounting_);
            released.insert(released.end(), custom_accounting_.begin(), custom_accounting_.end());
            custom_accounting_.clear();
        }
        try {
            server_->stop();
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        // All handler threads have joined; drop any remaining handle bookkeeping so stale handles are never referenced.
        {
            lock<mutex> lk(active_socket_mutex_);
            active_sockets_.clear();
            idle_sockets_.clear();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Shutdown is best effort; never allow an exception to escape a noexcept teardown path.
    }
}

tcp_server_base* http_server::server() noexcept { return server_.get(); }

const tcp_server_base* http_server::server() const noexcept { return server_.get(); }

bool http_server::enable_metrics_endpoint(string path) {
    if (path.empty() || !path.starts_with("/")) {
        return false;
    }
    metrics_path_ = move(path);
    metrics_endpoint_enabled_ = true;
    // TODO: P2 compare metrics_auth_token in constant time and make production metrics endpoint auth/bind fail-closed,
    // instead of exposing unauthenticated telemetry whenever the token is left empty.
    // Security: the endpoint exposes internal route/status/connection telemetry. Set metrics_auth_token to require
    // `Authorization: Bearer <token>`; otherwise bind the listener to a trusted interface or protect it upstream.
    router_.get(metrics_path_, [this](http_request& request, http_response& response) {
        if (!metrics_auth_token.empty()) {
            const string_view authorization = request.header_ci("Authorization");
            const string expected = "Bearer " + metrics_auth_token;
            if (authorization != expected.view()) {
                response.status = http_status::unauthorized;
                response.status_message = http_status_message(response.status);
                response.set_header("WWW-Authenticate", "Bearer");
                response.set_content_type("text/plain");
                response.body = "Unauthorized";
                return;
            }
        }
        response.status = http_status::ok;
        response.set_content_type("text/plain; version=0.0.4; charset=utf-8");
        response.body = http_metrics::instance().prometheus();
    });
    return true;
}

http_server::~http_server() {
    try {
        stop();
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
    lifetime_->store(false);
}

bool http_server::load_certificate(const path& cert_file, const path& key_file) {
    auto* ssl_srv = dynamic_cast<ssl_server*>(server_.get());
    if (ssl_srv == nullptr) {
        return false;
    }
    return ssl_srv->load_certificate(cert_file, key_file);
}

void http_server::add_sni_host(const string& hostname, ssl_context ctx) { sni_.add_host(hostname, move(ctx)); }

sni_manager& http_server::sni() noexcept { return sni_; }

const sni_manager& http_server::sni() const noexcept { return sni_; }

http_router& http_server::router() noexcept { return router_; }

const http_router& http_server::router() const noexcept { return router_; }

websocket_server& http_server::websocket() noexcept { return ws_server_; }

const websocket_server& http_server::websocket() const noexcept { return ws_server_; }

void http_server::set_cookie_name(http_cookie_name name) noexcept {
    if (config_frozen()) {
        return;
    }
    cookie_name_ = move(name);
}

http_session* http_server::get_session(http_request& request, const bool create) {
    if (request.session.materialized() != nullptr || !create) {
        return request.session.materialized();
    }

    const string session_id(request.cookie(cookie_name_.cookie_name()));

    if (session_store_) {
        // Pluggable backend (memory/Redis/...).
        // A stale or unknown ID must never be adopted verbatim (Session Fixation defense).
        if (!session_id.empty()) {
            auto loaded = session_store_->load(session_id);
            if (loaded && loaded->is_valid()) {
                request.session.set_session(make_shared<http_session>(move(*loaded)));
                return request.session.materialized();
            }
        }
        auto fresh = make_shared<http_session>();
        fresh->id = generate_session_id();
        request.session.set_session(move(fresh));
        request.session.mark_created();
        return request.session.materialized();
    }

    request.session.set_session(session_manager_.acquire_session(session_id, true));
    request.session.mark_created();
    return request.session.materialized();
}

void http_server::persist_session(http_request& request) noexcept {
    if (!session_store_) {
        return;
    }
    if (const http_session* session = request.session.materialized()) {
        try {
            session_store_->save(*session);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            if (error_log) {
                try {
                    error_log(&request, http_status::internal_server_error, e.what());
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // ignore
                }
            }
        }
    }
}

void http_server::report_parse_error(const http_status status, const string_view detail,
                                     const http_request* request) noexcept {
    try {
        http_metric_labels labels;
        labels.set("status", to_string(static_cast<uint16_t>(status)));
        http_metrics::instance().increment("http_server_parse_errors_total", labels, 1);
        if (error_log) {
            error_log(request, status, string(detail));
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

string http_server::regenerate_session(http_request& request) {
    http_session* session = request.session.materialized();
    if (session == nullptr) {
        return {};
    }
    if (session_store_) {
        const string old_id = session->session_id();
        if (old_id.empty()) {
            return {};
        }
        return session_store_->regenerate(old_id, *session);
    }
    return session_manager_.regenerate_session(*session);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
