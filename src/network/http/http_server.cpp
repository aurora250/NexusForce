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
#include <NeForce/network/http/multipart_parser.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/util/url.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <poll.h>
#    include <sys/socket.h>
#    include <sys/uio.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr int max_forward_count = 5;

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

    NEFORCE_NODISCARD bool ascii_icontains(string_view haystack, string_view needle) noexcept;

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

    NEFORCE_NODISCARD bool ascii_icontains(const string_view haystack, const string_view needle) noexcept {
        if (needle.size() > haystack.size()) {
            return false;
        }
        for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
            if (ascii_iequal(haystack.view(i, needle.size()), needle)) {
                return true;
            }
        }
        return false;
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
                    if (http_iequals(name, http_key::Content_Length().view()) ||
                        http_iequals(name, http_key::Transfer_Encoding().view()) ||
                        http_iequals(name, http_key::Host().view()) || http_iequals(name, http_key::Trailer().view()) ||
                        http_iequals(name, http_key::Connection().view()) ||
                        http_iequals(name, http_key::TE().view()) || http_iequals(name, http_key::Upgrade().view()) ||
                        http_iequals(name, http_key::Authorization().view()) ||
                        http_iequals(name, http_key::Proxy_Authorization().view()) ||
                        http_iequals(name, http_key::Cookie().view()) ||
                        http_iequals(name, http_key::Set_Cookie().view())) {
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

    string generate_session_id() {
        string str;
        str.reserve(32);
        for (int i = 0; i < 32; ++i) {
            str += format("{:x}", secret::next_int<uint32_t>(16));
        }
        return move(str);
    }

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
} // namespace


http_server::session_manager::session_manager() :
cleanup_running_(true) {
    cleanup_thread_.start(&session_manager::cleanup_expired_sessions, this);
}

http_server::session_manager::~session_manager() {
    cleanup_running_ = false;
    cv_.notify_one();
    if (cleanup_thread_.joinable()) {
        cleanup_thread_.join();
    }
}

http_server::session_manager::session_ptr http_server::session_manager::acquire_session(const string& session_id,
                                                                                        const bool create) {
    if (!session_id.empty()) {
        shared_lock<shared_mutex> lock(mutex_);
        const auto session_iter = sessions_.find(session_id);
        if (session_iter != sessions_.end() && session_iter->second->is_valid()) {
            session_iter->second->touch();
            return session_iter->second;
        }
    }

    if (!create) {
        return nullptr;
    }

    unique_lock<shared_mutex> lock(mutex_);
    if (!session_id.empty()) {
        const auto session_iter = sessions_.find(session_id);
        if (session_iter != sessions_.end()) {
            if (session_iter->second->is_valid()) {
                session_iter->second->touch();
                return session_iter->second;
            }
            sessions_.erase(session_iter);
        }
    }

    if (sessions_.size() >= max_sessions_) {
        auto oldest = sessions_.begin();
        for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
            if (it->second->last_access < oldest->second->last_access) {
                oldest = it;
            }
        }
        sessions_.erase(oldest);
    }

    // Session Fixation defense: never adopt a client-chosen identifier.
    // A caller that supplies a stale/unknown ID gets a fresh server-side ID and,
    // because the handle is marked created, a new Set-Cookie.
    string new_id = generate_session_id();
    while (sessions_.find(new_id) != sessions_.end()) {
        new_id = generate_session_id();
    }

    auto session = make_shared<http_session>();
    session->id = new_id;
    const auto pir = sessions_.emplace(new_id, move(session));
    return pir.first->second;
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

void http_server::session_manager::remove_session(const string& session_id) noexcept {
    unique_lock<shared_mutex> lock(mutex_);
    sessions_.erase(session_id);
}

void http_server::session_manager::cleanup_expired_sessions() {
    while (cleanup_running_) {
        {
            unique_lock<shared_mutex> lock(mutex_);
            for (auto it = sessions_.begin(); it != sessions_.end();) {
                if (!it->second->is_valid() || it->second->expired()) {
                    it = sessions_.erase(it);
                } else {
                    ++it;
                }
            }
        }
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

http_request http_server::parse_request(tcp_socket* client_socket, session_manager& manager, http::session_store* store,
                                        const http_cookie_name& name, const byte_size max_header_size,
                                        const byte_size max_body_size, const size_t max_header_count,
                                        const milliseconds body_read_timeout, string& pending) {

    const auto original_timeout = client_socket->get_receive_timeout();

    if (body_read_timeout.count() > 0) {
        client_socket->set_receive_timeout(body_read_timeout);
    }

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
        try {
            return client_socket->receive(view);
        } catch (const http_exception&) {
            throw;
        } catch (...) {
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
                // A receive timeout surfaces as 0 on this platform;
                // report RFC 9110 §15.5.9 Request Timeout rather than 400.
                throw_status_error(http_status::request_timeout, "Request timeout while reading headers");
            }
            pending.append(buffer, bytes_read);
            continue;
        }

        if (header_end + 4 > max_header_size.bytes()) {
            throw_status_error(http_status::header_fields_too_large, "Request header too large");
        }

        // Parse the request line and headers once from the receive buffer,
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
            string_view last_coding;
            while (pos <= transfer_encoding.size()) {
                size_t comma = transfer_encoding.find(',', pos);
                if (comma == string_view::npos) {
                    comma = transfer_encoding.size();
                }
                const string_view coding = http_trim_ows(transfer_encoding.view(pos, comma - pos));
                if (!http_iequals(coding, "chunked")) {
                    // This server only decodes chunked; any other coding cannot be safely passed through (RFC 9112 §6.1).
                    throw_status_error(http_status::not_implemented, "Unsupported transfer coding");
                }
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

        const size_t body_start = header_end + 4;
        size_t consumed = 0;

        if (expect_continue && (content_length > 0 || is_chunked) && request.version == "HTTP/1.1") {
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
        parse_parameters(request);

        const string session_id(request.cookie(name.cookie_name()));
        if (store != nullptr) {
            // Pluggable backend: resolve lazily so a session cookie is only issued when the handler actually touches the session.
            request.session = nullptr;
            http::session_store* const store_ptr = store;
            request.set_shared_session_resolver([store_ptr, id = string(session_id)]() -> shared_ptr<http_session> {
                if (!id.empty()) {
                    auto loaded = store_ptr->load(id);
                    if (loaded && loaded->is_valid()) {
                        return make_shared<http_session>(_NEFORCE move(*loaded));
                    }
                }
                auto fresh = make_shared<http_session>();
                fresh->id = generate_session_id();
                return fresh;
            });
        } else {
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

        return request;
    }
}

#ifdef NEFORCE_STANDARD_20
struct http_server::async_http1_session final : enable_shared_from_this<async_http1_session> {
public:
    async_http1_session(http_server& server, unique_ptr<tcp_socket> socket, reactor& ctx) :
    server_(server),
    socket_(move(socket)),
    ctx_(&ctx) {
        read_buffer_.resize(static_cast<size_t>(16UL) * 1024UL);
    }

    void start() {
        auto self = shared_from_this();
        post_event([self] { self->schedule_read(); });
    }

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

    void read_once() {
        if (!keep_alive_ || socket_ == nullptr) {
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
            send_error(http_status::payload_too_large, "Request too large");
            return;
        }

        auto self = shared_from_this();
        _NEFORCE inner::spawn_callback(
                ctx_->get_executor(),
                socket_->async_read_some(memory_view<char>(read_buffer_.data(), read_buffer_.size())),
                [self](result<size_t> outcome) {
                    const error_code ec = outcome ? error_code{} : outcome.error();
                    const size_t bytes = outcome ? *outcome : 0;
                    self->post_event([self, ec, bytes] {
                        if (ec || bytes == 0) {
                            self->close();
                            return;
                        }
                        self->pending_.append(self->read_buffer_.data(), bytes);
                        self->schedule_read();
                    });
                });
    }

    void process_next() {
        http_request request;
        try {
            request = http_server::parse_request(socket_.get(), server_.session_manager_, server_.session_store_.get(),
                                                 server_.cookie_name_, server_.max_server_header_size,
                                                 server_.max_server_body_size, server_.max_header_count,
                                                 server_.body_read_timeout, pending_);
        } catch (const http_exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            const auto code =
                    e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
            send_error(code, http_status_message(code));
            return;
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            send_error(http_status::internal_server_error, "Internal Server Error");
            return;
        } catch (...) {
            send_error(http_status::internal_server_error, "Unknown internal error");
            return;
        }

        if (socket_ != nullptr && socket_->is_ssl()) {
            request.set_header(http_key::X_Forwarded_Proto(), "https");
        }

        if (request.method.is_connect()) {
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
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        } catch (...) {
            NEFORCE_REPORT_EXCEPTION(value_exception("unknown exception in HTTP stream body"));
        }
        if (!completed) {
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
        if (socket_ == nullptr) {
            return;
        }
        if (write_offset_ >= write_data_.size()) {
            on_write_complete();
            return;
        }

        auto self = shared_from_this();
        _NEFORCE inner::spawn_callback(ctx_->get_executor(),
                                       socket_->async_write_some(memory_view<const char>(
                                               write_data_.data() + write_offset_, write_data_.size() - write_offset_)),
                                       [self](result<size_t> outcome) {
                                           const error_code ec = outcome ? error_code{} : outcome.error();
                                           const size_t bytes = outcome ? *outcome : 0;
                                           self->post_event([self, ec, bytes] {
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
        if (socket_) {
            try {
                ctx_->remove_fd(socket_->native_handle());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
            socket_.reset();
        }
        pending_.clear();
    }

    http_server& server_;
    unique_ptr<tcp_socket> socket_;
    reactor* ctx_;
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

void http_server::handle_client(unique_ptr<tcp_socket> client_socket) {
    // Opportunistically reap WebSocket sessions whose close handshake has completed;
    // avoids retaining weak references until the next upgrade.
    ws_server_.sweep_sessions();

    string client_ip;
    if (max_connections_per_ip > 0) {
        const auto endpoint = client_socket->remote_endpoint();
        if (endpoint.has_value()) {
            client_ip = endpoint.value().to_ip_string();
            lock<mutex> lk(conn_mutex_);
            if (conn_per_ip_[client_ip] >= max_connections_per_ip) {
                return;
            }
            ++conn_per_ip_[client_ip];
        }
    }

    auto ip_cleanup_func = [&]() noexcept {
        if (client_ip.empty()) {
            return;
        }
        lock<mutex> lk(conn_mutex_);
        const auto it = conn_per_ip_.find(client_ip);
        if (it != conn_per_ip_.end() && --it->second == 0) {
            conn_per_ip_.erase(it);
        }
    };
    scope_exit<decltype(ip_cleanup_func)> ip_cleanup(ip_cleanup_func);

    // ALPN h2 detection: If the TLS handshake is agreed to h2, the HTTP/2 connection is directly initiated
    if (client_socket->is_ssl()) {
        const auto* ssl_sock = dynamic_cast<ssl_socket*>(client_socket.get());
        if (ssl_sock != nullptr) {
            const string alpn = ssl_sock->get_alpn_negotiated();
            if (alpn == "h2") {
                auto conn = make_shared<http2_connection>(move(client_socket), *ctx_);
                conn->set_router(&router_);
                conn->set_max_concurrent_streams(h2_max_concurrent_streams);
                const weak_ptr<http2_connection> weak_conn = conn;
                conn->set_close_handler([this, weak_conn](uint32_t) {
                    if (const auto closing = weak_conn.lock()) {
                        lock<mutex> lk(h2c_mutex_);
                        h2_connections_.erase(_NEFORCE remove(h2_connections_.begin(), h2_connections_.end(), closing),
                                              h2_connections_.end());
                    }
                });
                conn->start();
                {
                    lock<mutex> lk(h2c_mutex_);
                    h2_connections_.push_back(move(conn));
                }
                return;
            }
        }
    }

#ifdef NEFORCE_STANDARD_20
    if (enable_async_http1 && max_connections_per_ip == 0 && !client_socket->is_ssl()) {
        handle_client_async(unique_ptr<tcp_socket>(client_socket.release()));
        return;
    }
#endif

    bool keep_alive = true;
    string pending;
    size_t processed = 0;

    while (keep_alive && (max_keep_alive_requests == 0 || processed < max_keep_alive_requests)) {
        try {
            http_request request = parse_request(client_socket.get(), session_manager_, session_store_.get(),
                                                 cookie_name_, max_server_header_size, max_server_body_size,
                                                 max_header_count, body_read_timeout, pending);

            if (client_socket->is_ssl()) {
                request.set_header(http_key::X_Forwarded_Proto(), "https");
            }

            if (enable_connect && request.method.is_connect()) {
                handle_connect(move(client_socket), request);
                return;
            }

            if (try_upgrade(client_socket, request)) {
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
                    http_request next = parse_request(client_socket.get(), session_manager_, session_store_.get(),
                                                      cookie_name_, max_server_header_size, max_server_body_size,
                                                      max_header_count, body_read_timeout, pending);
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
        } catch (const http_exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            const auto code =
                    e.code().value() == 0 ? http_status::bad_request : static_cast<http_status>(e.code().value());
            send_error_response(client_socket.get(), code, http_status_message(code));
            keep_alive = false;
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
            send_error_response(client_socket.get(), http_status::internal_server_error, "Internal Server Error");
            keep_alive = false;
        } catch (...) {
            send_error_response(client_socket.get(), http_status::internal_server_error, "Unknown internal error");
            keep_alive = false;
        }
    }
}

bool http_server::try_upgrade(unique_ptr<tcp_socket>& client_socket, http_request& request) {
    const string upgrade = request.header("Upgrade");
    const string connection = request.header("Connection");

    if (upgrade.empty() || !connection.lowercase().contains("upgrade")) {
        return false;
    }

    {
        const string proto_lower = upgrade.lowercase();
        const auto it = upgrade_handlers_.find(proto_lower);
        if (it != upgrade_handlers_.end() && it->second) {
            if (it->second(request, client_socket.get())) {
                static_cast<void>(client_socket.release());
                return true;
            }
            return false;
        }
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

            string accept = compute_websocket_accept(key);

            http_response upgrade_response;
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

            static_cast<void>(send_response(client_socket.get(), upgrade_response));

            // Ownership of the socket always transfers to the WebSocket layer,
            // even when the route lookup fails (the 101 was already sent).
            static_cast<void>(ws_server_.handle_upgrade(request, move(client_socket)));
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
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::WSAPOLLFD fds[2];
#else
        ::pollfd fds[2];
#endif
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

#ifdef NEFORCE_STANDARD_20
struct http_server::async_forward_state : enable_shared_from_this<http_server::async_forward_state> {
    http_server* server{nullptr};
    shared_ptr<http_request> request;
    int forward_count{0};
    function<void(http_request&, http_response)> callback;

    void run() {
        auto self = shared_from_this();
        server->router_.handle_request_async_with_request(
                *request, [self](http_request& /*dispatched*/, http_response response) mutable {
                    if (!response.forward_path.empty()) {
                        if (self->forward_count >= max_forward_count) {
                            http_response error_response;
                            error_response.status = http_status::internal_server_error;
                            error_response.status_message = "Internal Server Error";
                            error_response.set_content_type(http_content::PLAIN_TEXT());
                            error_response.body = "Too many forwards";
                            self->callback(*self->request, move(error_response));
                            return;
                        }
                        ++self->forward_count;
                        self->request->path = move(response.forward_path);
                        self->request->parameters.clear();
                        parse_parameters(*self->request);
                        self->run();
                        return;
                    }

                    add_session_cookie(*self->request, response, self->request->session.materialized(),
                                       self->request->session.created(), self->server->cookie_name_);
                    self->server->persist_session(*self->request);
                    self->callback(*self->request, move(response));
                });
    }
};

void http_server::handle_client_async(unique_ptr<tcp_socket> client_socket) {
    client_socket->set_nonblocking(true);
    auto session = make_shared<async_http1_session>(*this, move(client_socket), *ctx_);
    session->start();
}

void http_server::handle_request_with_forward_async(http_request request,
                                                    function<void(http_request&, http_response)> cb) {
    auto state = make_shared<async_forward_state>();
    state->server = this;
    state->request = make_shared<http_request>(move(request));
    state->request->trust_forwarded_headers = trust_proxy_headers;
    state->callback = move(cb);
    state->run();
}

#endif

http_response http_server::handle_request_with_forward(http_request& request) {
    request.trust_forwarded_headers = trust_proxy_headers;
    int forward_count = 0;

    while (forward_count < max_forward_count) {
        http_response response = router_.handle_request(request);

        if (!response.forward_path.empty()) {
            request.path = move(response.forward_path);
            request.parameters.clear();
            parse_parameters(request);
            forward_count++;
            continue;
        }

        add_session_cookie(request, response, request.session.materialized(), request.session.created(), cookie_name_);
        persist_session(request);
        return response;
    }

    http_response error_response;
    error_response.status = http_status::internal_server_error;
    error_response.status_message = "Internal Server Error";
    error_response.set_content_type(http_content::PLAIN_TEXT());
    error_response.body = "Too many forwards";
    return error_response;
}

http_server::http_server(ports port, reactor& ioc, size_t worker_count) :
ctx_(&ioc),
server_(make_unique<tcp_server>(port, ioc, worker_count)) {
    server_->set_client_handler([this](unique_ptr<tcp_socket> sock) { this->handle_client(move(sock)); });

    set_upgrade_handler("h2c", [this](http_request& request, tcp_socket* sock) -> bool {
        const string_view settings_b64 = request.header("HTTP2-Settings");
        if (settings_b64.empty()) {
            send_error_response(sock, http_status::bad_request, "Missing HTTP2-Settings");
            return true;
        }
        const optional<http2_settings_frame> client_settings = decode_http2_settings_header(settings_b64);
        if (!client_settings) {
            send_error_response(sock, http_status::bad_request, "Invalid HTTP2-Settings");
            return true;
        }

        {
            lock<mutex> lk(h2c_mutex_);
            if (h2_connections_.size() >= max_h2c_upgrades) {
                return false;
            }
        }

        http_response upgrade_resp;
        upgrade_resp.version = request.version;
        upgrade_resp.status = http_status::switching_protocols;
        upgrade_resp.status_message = "Switching Protocols";
        upgrade_resp.set_header("Connection", "Upgrade");
        upgrade_resp.set_header("Upgrade", "h2c");
        static_cast<void>(send_response(sock, upgrade_resp));

        auto conn = make_shared<http2_connection>(unique_ptr<tcp_socket>(sock), *ctx_);
        conn->set_router(&router_);
        conn->set_max_concurrent_streams(h2_max_concurrent_streams);
        conn->apply_initial_client_settings(*client_settings);
        const weak_ptr<http2_connection> weak_conn = conn;
        conn->set_close_handler([this, weak_conn](uint32_t) {
            if (const auto closing = weak_conn.lock()) {
                lock<mutex> lk(h2c_mutex_);
                h2_connections_.erase(_NEFORCE remove(h2_connections_.begin(), h2_connections_.end(), closing),
                                      h2_connections_.end());
            }
        });
        conn->start();

        // RFC 7540 §3.2: after h2c upgraded，raw HTTP/1.1 request will be regarded as the HEADERS frame of stream 1
        http_response h2_resp = router_.handle_request(request);
        if (request.method.is_head()) {
            h2_resp.body.clear();
            h2_resp.body_ref = {};
        }
        conn->send_http_response(1, h2_resp, true);

        // Keep connection alive to prevent premature destruction of I/O callbacks on reactor pool threads
        {
            lock<mutex> lk(h2c_mutex_);
            h2_connections_.push_back(move(conn));
        }

        return true;
    });
}

http_server::http_server(ports port, reactor& ioc, ssl_context ctx, size_t worker_count) :
ctx_(&ioc),
server_(make_unique<ssl_server>(port, ioc, worker_count)) {
    auto* ssl_srv = dynamic_cast<ssl_server*>(server_.get());
    if (ssl_srv != nullptr) {
        ctx.set_alpn_protos({"h2", "http/1.1"});
        ssl_srv->set_ssl_context(move(ctx));
    }
    server_->set_client_handler([this](unique_ptr<tcp_socket> sock) { this->handle_client(move(sock)); });
}

http_server::~http_server() {
    try {
        server_->stop();
        vector<shared_ptr<http2_connection>> connections;
        {
            lock<mutex> lk(h2c_mutex_);
            connections.swap(h2_connections_);
        }
        connections.clear();
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

bool http_server::load_certificate(const path& cert_file, const path& key_file) {
    auto* ssl_srv = dynamic_cast<ssl_server*>(server_.get());
    if (ssl_srv == nullptr) {
        return false;
    }
    return ssl_srv->load_certificate(cert_file, key_file);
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
        }
    }
}

string http_server::regenerate_session(http_request& request) {
    http_session* session = request.session.materialized();
    if (session == nullptr) {
        return {};
    }
    return session_manager_.regenerate_session(*session);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
