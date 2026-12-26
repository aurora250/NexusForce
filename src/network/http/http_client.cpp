#include <NeForce/core/async/future/future.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/core/utility/scope.hpp>
#include <NeForce/network/http/http3/http3_client.hpp>
#include <NeForce/network/http/http2/http2_client.hpp>
#include <NeForce/network/http/http3/quic_udp_transport.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <poll.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view http_split = "\r\n";
    constexpr string_view http_split2 = "\r\n\r\n";

    class stream_callback_scope {
        static thread_local const stream_callback_scope* active_;
        const http_client* client_;
        const stream_callback_scope* previous_;
        bool connected_;

    public:
        explicit stream_callback_scope(const http_client& client, const bool connected = true) noexcept :
        client_(&client),
        previous_(active_),
        connected_(connected) {
            active_ = this;
        }

        ~stream_callback_scope() { active_ = previous_; }
        stream_callback_scope(const stream_callback_scope&) = delete;
        stream_callback_scope& operator=(const stream_callback_scope&) = delete;

        static const stream_callback_scope* find(const http_client& client) noexcept {
            for (const auto* scope = active_; scope != nullptr; scope = scope->previous_) {
                if (scope->client_ == &client) {
                    return scope;
                }
            }
            return nullptr;
        }

        NEFORCE_NODISCARD bool connected() const noexcept { return connected_; }
    };

    thread_local const stream_callback_scope* stream_callback_scope::active_ = nullptr;

    bool has_http3_identity(const http_client::config& config) noexcept {
        return !config.http3_certificate_pem.empty() || !config.http3_private_key_pem.empty();
    }

    void read_response_cookies(http_client_response& response, const http_client_request& request) {
        const auto query = request.path.find('?');
        const auto path = request.path.view(0, query);
        const auto slash = path.find_last_of('/');
        const string default_path = slash == 0 || slash == string_view::npos ? string("/") : path.head(slash);
        for (const auto& header: response.headers_all("set-cookie")) {
            response.cookies.push_back(http_cookie::parse(header.view(), request.host, default_path));
        }
    }

    bool parse_chunk_size(const string_view text, size_t& value) noexcept {
        value = 0;
        if (text.empty()) {
            return false;
        }
        for (const char chr: text) {
            const byte_t digit = hexadecimal::xdigit_value(chr);
            if (digit == hexadecimal::invalid_xdigit) {
                return false;
            }
            if (value > (numeric_traits<size_t>::max() - digit) / 16) {
                return false;
            }
            value = value * 16 + digit;
        }
        return true;
    }

    bool parse_response_head(const string_view resp_str, http_client_response& resp, const string& request_host,
                             const string& request_path, size_t& body_offset) {
        const size_t line_end = resp_str.find(http_split);
        if (line_end == string::npos) {
            return false;
        }

        const string_view status_line = resp_str.head(line_end);

        const size_t sp1 = status_line.find(' ');
        if (sp1 == string::npos) {
            return false;
        }

        const string_view version_str = status_line.head(sp1);
        if (version_str != "HTTP/1.0" && version_str != "HTTP/1.1") {
            return false;
        }
        resp.http_version_major = 1;
        resp.http_version_minor = version_str == "HTTP/1.1" ? 1 : 0;

        const auto status = status_line.tail(sp1 + 1);
        if (status.size() < 3 || status[0] < '1' || status[0] > '5' || !is_digit(status[1]) || !is_digit(status[2]) ||
            (status.size() > 3 && status[3] != ' ')) {
            return false;
        }
        resp.status = http_status_from_code(
                static_cast<uint16_t>((status[0] - '0') * 100 + (status[1] - '0') * 10 + status[2] - '0'));
        if (status.size() > 3) {
            const auto reason = status.tail(4);
            if (!http_is_valid_field_value(reason)) {
                return false;
            }
            resp.status_message = reason;
        }

        // Parse headers
        const size_t header_start = line_end + 2;
        // Search from the start: a status line followed immediately by the
        // blank line ("HTTP/1.1 204 No Content\r\n\r\n") has no headers, and
        // searching from header_start would miss the terminating CRLFCRLF.
        const size_t header_end = resp_str.find(http_split2);
        if (header_end == string::npos) {
            return false;
        }

        const string_view headers_block =
                header_end < header_start ? string_view{} : resp_str.substr(header_start, header_end - header_start);
        size_t hpos = 0;

        while (hpos < headers_block.size()) {
            const auto hline_end = headers_block.find(http_split, hpos);
            string_view line = headers_block.substr(hpos, hline_end == string::npos ? headers_block.size() - hpos
                                                                                    : hline_end - hpos);
            if (line.empty()) {
                break;
            }

            const size_t colon = line.find(':');

            if (colon == string::npos || !http_is_token(line.head(colon)) ||
                !http_is_valid_field_value(line.tail(colon + 1))) {
                return false;
            }
            {
                const auto key = line.head(colon);
                const auto value = line.tail(colon + 1).trim();
                resp.headers[key].push_back(value);

                string key_lower = key;
                key_lower.lowercase();

                if (key_lower == "set-cookie") {
                    string default_path = request_path.empty() ? string("/") : request_path;
                    const size_t last_slash = default_path.find_last_of('/');
                    default_path = (last_slash == string::npos || last_slash == 0)
                                           ? string("/")
                                           : string(default_path.head(last_slash));
                    http_cookie c = http_cookie::parse(value, request_host, default_path);
                    resp.cookies.emplace_back(move(c));
                } else if (key_lower == "transfer-encoding") {
                    if (resp.has_transfer_encoding || resp.http_version_minor == 0 ||
                        value.compare_ignore_case("chunked") != 0) {
                        return false;
                    }
                    resp.has_transfer_encoding = true;
                    resp.chunked = true;
                } else if (key_lower == "content-length") {
                    if (value.empty()) {
                        return false;
                    }
                    for (const char digit: value) {
                        if (!is_digit(digit)) {
                            return false;
                        }
                    }
                    try {
                        const auto parsed_length = uinteger64::parse(value).value();
                        if (resp.has_content_length && resp.content_length != parsed_length) {
                            return false;
                        }
                        resp.content_length = parsed_length;
                        resp.has_content_length = true;
                    } catch (...) {
                        return false;
                    }
                }
            }

            hpos = hline_end == string::npos ? headers_block.size() : hline_end + 2;
        }

        body_offset = header_end + 4;
        return !resp.has_transfer_encoding || !resp.has_content_length;
    }

    bool response_no_body(const http_client_response& response, const bool head) noexcept {
        const auto status = static_cast<uint16_t>(response.status);
        return head || status == 204 || status == 304 || (status >= 100 && status < 200);
    }

    bool response_keep_alive(const http_client_response& response) {
        bool keep_alive = response.http_version_minor != 0;
        for (const auto& header: response.headers) {
            if (header.first.view().compare_ignore_case("connection") != 0) {
                continue;
            }
            for (const auto& value: header.second) {
                if (http_header_list_contains(value.view(), "close")) {
                    return false;
                }
                keep_alive = keep_alive || http_header_list_contains(value.view(), "keep-alive");
            }
        }
        return keep_alive && response.status != http_status::switching_protocols;
    }

    ssize_t receive_http1(tcp_client_base& client, char* buffer, const size_t size) {
        if (!client.socket().is_ssl() && size > 0) {
            return client.socket().receive_with_status(memory_view<char>(buffer, size)).value_or(-1);
        }
        return client.receive(buffer, size);
    }

    class chunk_decoder {
    public:
        void push(const string_view raw) { buffer_.append(raw); }

        // Decodes everything currently buffered into out. Returns false on a malformed stream.
        bool decode(string& out, flat_unordered_map<string, vector<string>>* trailers = nullptr) {
            while (true) {
                if (state_ == state::size_line) {
                    const size_t eol = buffer_.find(http_split, offset_);
                    if (eol == string::npos) {
                        break;
                    }

                    string_view size_str = buffer_.view(offset_, eol - offset_);
                    const size_t semicolon = size_str.find(';');
                    if (semicolon != string::npos) {
                        size_str = size_str.head(semicolon);
                    }
                    size_str = size_str.trim();
                    size_t chunk_size = 0;
                    if (!parse_chunk_size(size_str, chunk_size)) {
                        return false;
                    }

                    offset_ = eol + 2;
                    if (chunk_size == 0) {
                        state_ = state::trailer;
                    } else {
                        remaining_ = chunk_size;
                        state_ = state::data;
                    }
                } else if (state_ == state::data) {
                    const size_t available = buffer_.size() - offset_;
                    const size_t taken = min(available, remaining_);
                    if (taken > 0) {
                        out.append(buffer_.view(offset_, taken));
                        offset_ += taken;
                        remaining_ -= taken;
                    }
                    if (remaining_ > 0) {
                        break;
                    }
                    state_ = state::data_crlf;
                } else if (state_ == state::data_crlf) {
                    if (buffer_.size() - offset_ < 2) {
                        break;
                    }
                    if (buffer_.view(offset_, 2) != "\r\n") {
                        return false;
                    }
                    offset_ += 2;
                    state_ = state::size_line;
                } else {
                    const size_t eol = buffer_.find(http_split, offset_);
                    if (eol == string::npos) {
                        break;
                    }
                    const bool blank = (eol == offset_);
                    if (!blank) {
                        const auto field = buffer_.view(offset_, eol - offset_);
                        const auto colon = field.find(':');
                        if (colon == string_view::npos || !http_is_token(field.head(colon)) ||
                            !http_is_valid_field_value(field.tail(colon + 1))) {
                            return false;
                        }
                        const auto name = string(field.head(colon)).lowercase();
                        if (name == "content-length" || name == "transfer-encoding" || name == "connection" ||
                            name == "host") {
                            return false;
                        }
                        if (trailers != nullptr) {
                            (*trailers)[name].push_back(field.tail(colon + 1).trim());
                        }
                    }
                    offset_ = eol + 2;
                    if (blank) {
                        done_ = true;
                        if (offset_ != buffer_.size()) {
                            return false;
                        }
                        break;
                    }
                }
            }

            compact();
            return true;
        }

        NEFORCE_NODISCARD bool is_done() const noexcept { return done_; }

    private:
        enum class state : uint8_t {
            size_line,
            data,
            data_crlf,
            trailer,
        };

        void compact() {
            if (offset_ < 8192) {
                return;
            }
            string rest;
            rest.append(buffer_.data() + offset_, buffer_.size() - offset_);
            buffer_ = move(rest);
            offset_ = 0;
        }

        string buffer_;
        size_t offset_{0};
        size_t remaining_{0};
        state state_{state::size_line};
        bool done_{false};
    };

    bool is_retryable_status(const http_status status) noexcept {
        switch (status) {
            case http_status::request_timeout:
            case http_status::too_many_requests:
            case http_status::internal_server_error:
            case http_status::bad_gateway:
            case http_status::service_unavailable:
            case http_status::gateway_timeout:
                return true;
            default:
                return false;
        }
    }

    bool can_replay_request(const http_client_request& request) noexcept {
        const auto& method = request.method;
        return !request.stream_body && (method.is_get() || method.is_head() || method.is_put() || method.is_delete() ||
                                        method.is_options() || method.is_trace());
    }

    bool http2_request_unprocessed(const http2_client_response& result) noexcept {
        return result.status == 0 && (result.failure == http2_failure_kind::goaway_retryable ||
                                      result.failure == http2_failure_kind::goaway_fatal ||
                                      (result.failure == http2_failure_kind::stream_reset &&
                                       result.stream_error == http2_error::refused_stream));
    }

    milliseconds parse_retry_after(const http_client_response& response) {
        const string_view value = response.header("Retry-After").trim();
        if (value.empty()) {
            return milliseconds(0);
        }
        try {
            const seconds secs = uinteger32::parse(value).value();
            return time_cast<milliseconds>(secs);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fall back to the HTTP-date form (RFC 9110 §10.2.3).
        }
        try {
            const datetime target = datetime::parse_RFC1123(value);
            // HTTP-date is always GMT; datetime::now() carries the local offset, so compare in UTC.
            const auto remaining = static_cast<int64_t>(target - datetime::now().to_UTC());
            if (remaining <= 0) {
                return milliseconds(0);
            }
            return milliseconds(remaining * 1000);
        } catch (...) {
            return milliseconds(0);
        }
    }

    bool is_followable_redirect(const http_status status) noexcept {
        return status == http_status::moved_permanent || status == http_status::found ||
               status == http_status::see_other || status == http_status::temporary_redirect ||
               status == http_status::permanent_redirect;
    }

    // Resolves the Location header of a redirect into a follow-up request.
    // The scheme has to be carried over: an http -> https redirect would otherwise be replayed as plain HTTP.
    optional<http_client_request> build_redirect_request(const http_client_request& request,
                                                         const http_client_response& response, url base_url,
                                                         const bool allow_cross_origin) {
        string_view location = response.header("Location");
        if (location.empty()) {
            return none;
        }
        // RFC 3986 §4.2: fragments are never sent to the server.
        const size_t hash = location.find('#');
        if (hash != string_view::npos) {
            location = location.head(hash);
        }
        if (location.empty()) {
            return none;
        }

        url new_url;
        try {
            new_url = base_url.resolve(location);
        } catch (...) {
            return none;
        }

        http_client_request follow_up;
        follow_up.host = new_url.host;
        follow_up.port = new_url.port;
        follow_up.scheme = new_url.scheme;
        follow_up.path = new_url.path.empty() ? "/" : new_url.path;
        if (!new_url.query.empty()) {
            follow_up.path += "?" + new_url.query;
        }
        follow_up.version = request.version;
        follow_up.headers = request.headers;

        const bool same_origin = http_iequals(base_url.scheme.view(), new_url.scheme.view()) &&
                                 http_iequals(base_url.host.view(), new_url.host.view()) &&
                                 base_url.port == new_url.port;
        if (!same_origin) {
            if (!allow_cross_origin) {
                return none;
            }
            // RFC 9110 §10.2.2 / RFC 6750 §5.3: never replay credentials to a different origin.
            for (auto it = follow_up.headers.begin(); it != follow_up.headers.end();) {
                if (http_iequals(it->first.view(), http_key::Authorization()) ||
                    http_iequals(it->first.view(), http_key::Proxy_Authorization()) ||
                    http_iequals(it->first.view(), http_key::Cookie())) {
                    it = follow_up.headers.erase(it);
                } else {
                    ++it;
                }
            }
        }

        const auto status_code = static_cast<uint16_t>(response.status);
        if (status_code == 303 && !request.method.is_head()) {
            follow_up.method = http_method::GET();
        } else if ((status_code == 301 || status_code == 302) && request.method.is_post()) {
            follow_up.method = http_method::GET();
        } else {
            follow_up.method = request.method;
            follow_up.body = request.body;
        }
        return follow_up;
    }

    class stream_timeout_guard {
    public:
        stream_timeout_guard(tcp_client_base& client, const milliseconds timeout) {
            if (timeout <= milliseconds(0) || !client.is_connected()) {
                return;
            }
            client_ = &client;
            try {
                saved_ = client_->socket().get_receive_timeout();
                client_->socket().set_receive_timeout(timeout);
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                saved_.reset();
            }
        }

        ~stream_timeout_guard() {
            if (client_ == nullptr || !saved_.has_value() || !client_->is_connected()) {
                return;
            }
            client_->socket().set_receive_timeout(*saved_);
        }

        stream_timeout_guard(const stream_timeout_guard&) = delete;
        stream_timeout_guard& operator=(const stream_timeout_guard&) = delete;

    private:
        tcp_client_base* client_{nullptr};
        optional<milliseconds> saved_;
    };

    bool wait_socket_readable(const socket_base& socket, const milliseconds timeout) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(socket.native_handle(), &read_set);
        ::timeval wait_time{};
        wait_time.tv_sec = static_cast<int>(timeout.count()) / 1000;
        wait_time.tv_usec = static_cast<long>((static_cast<int>(timeout.count()) % 1000) * 1000);
        return ::select(0, &read_set, nullptr, nullptr, &wait_time) > 0;
#else
        ::pollfd descriptor{};
        descriptor.fd = socket.native_handle();
        descriptor.events = POLLIN;
        return ::poll(&descriptor, 1, static_cast<int>(timeout.count())) > 0;
#endif
    }

    // Streams can be aborted from another thread. On Windows a blocking recv is not woken by shutdown(),
    // so plain transports are switched to non-blocking and driven by a short readiness wait instead.
    class stream_nonblocking_guard {
    public:
        stream_nonblocking_guard(tcp_client_base& client, const bool enable) {
            if (!enable || !client.is_connected()) {
                return;
            }
            try {
                client_ = &client;
                saved_ = client_->socket().is_nonblocking();
                client_->socket().set_nonblocking(true);
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
                client_ = nullptr;
            }
        }

        ~stream_nonblocking_guard() {
            if (client_ == nullptr) {
                return;
            }
            try {
                if (client_->is_connected()) {
                    client_->socket().set_nonblocking(saved_);
                }
            } catch (const exception& e) {
                NEFORCE_REPORT_EXCEPTION(e);
            }
        }

        stream_nonblocking_guard(const stream_nonblocking_guard&) = delete;
        stream_nonblocking_guard& operator=(const stream_nonblocking_guard&) = delete;

    private:
        tcp_client_base* client_{nullptr};
        bool saved_{false};
    };
} // namespace


void http_stream_handle::abort() noexcept {
    aborted_.store(true);

    const native_socket_type handle = handle_.load();
    if (handle == invalid_socket) {
        return;
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    ::shutdown(handle, SD_BOTH);
#else
    ::shutdown(handle, SHUT_RDWR);
#endif
}

string http_client::build_request_str(const http_client_request& req, const url& req_url) const {
    string req_str;
    req_str.reserve(1024);

    if (!http_is_token(req.method.method().view())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid HTTP method token"));
    }
    if (req.version != "HTTP/1.0" && req.version != "HTTP/1.1") {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid HTTP/1 request version"));
    }

    if (req.host.empty() || req.host.find_first_of(" \t\r\n/?#@") != string::npos ||
        !http_is_valid_field_value(req.host.view())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid HTTP host"));
    }
    string host_header = req.host;
    if (host_header.contains(':') && !host_header.starts_with("[")) {
        host_header = "[" + host_header + "]";
    }

    const string full_path = req.build_full_path();
    if (full_path.empty() || full_path.front() != '/' || full_path.find_first_of(" \t#") != string::npos ||
        !http_is_valid_field_value(full_path.view())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request target"));
    }

    string request_target = full_path;
    const bool use_http_proxy =
            !config_.proxy_host.empty() && config_.proxy_port != ports::undef && req_url.scheme == "http";
    if (use_http_proxy) {
        // RFC 9110 §7.2: a forward proxy receives absolute-form request-target.
        request_target = "http://" + host_header;
        if (req.port != 80) {
            request_target += ":" + to_string(req.port.value());
        }
        request_target += full_path;
    }

    req_str += req.method.method() + " " + request_target + " " + req.version + http_split;

    req_str += "Host: " + host_header;
    if ((req_url.scheme == "http" && req.port != 80) || (req_url.scheme == "https" && req.port != 443)) {
        req_str += ":" + to_string(req.port.value());
    }
    req_str += http_split;

    const auto has_request_header = [&req](const string_view name) {
        for (const auto& entry: req.headers) {
            if (entry.first.compare_ignore_case(name) == 0) {
                return true;
            }
        }
        return false;
    };
    const auto has_request_or_persistent_header = [&](const string_view name) {
        if (has_request_header(name)) {
            return true;
        }
        for (const auto& entry: persistent_headers_) {
            if (entry.first.compare_ignore_case(name) == 0) {
                return true;
            }
        }
        return false;
    };

    if (use_http_proxy) {
        const string proxy_auth = proxy_authorization();
        if (!proxy_auth.empty() && !has_request_or_persistent_header(http_key::Proxy_Authorization())) {
            req_str += "Proxy-Authorization: " + proxy_auth + http_split;
        }
    }

    // Cookie header (jar-managed)
    const string cookie_header = build_cookie_header(req_url);
    if (!cookie_header.empty()) {
        req_str += "Cookie: " + cookie_header + http_split;
    }

    // Persistent headers (never duplicate a user-supplied field).
    for (const auto& kv: persistent_headers_) {
        const string& key = kv.first;
        if (http_iequals(key.view(), http_key::Host()) || http_iequals(key.view(), http_key::Cookie()) ||
            http_iequals(key.view(), http_key::Connection()) || http_iequals(key.view(), http_key::Content_Length()) ||
            http_iequals(key.view(), http_key::Transfer_Encoding()) || has_request_header(key.view())) {
            continue;
        }
        if (!http_is_token(key.view()) || !http_is_valid_field_value(kv.second.view())) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid persistent request header"));
        }
        req_str += key + ": " + kv.second + http_split;
    }

    bool has_content_type = false;
    for (const auto& kv: req.headers) {
        const string& key = kv.first;
        const string& value = kv.second;
        if (!http_is_token(key.view())) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid request header name"));
        }
        if (!http_is_valid_field_value(value.view())) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid request header value"));
        }
        if (http_iequals(key.view(), http_key::Host()) || http_iequals(key.view(), http_key::Cookie()) ||
            http_iequals(key.view(), http_key::Connection()) || http_iequals(key.view(), http_key::Content_Length()) ||
            http_iequals(key.view(), http_key::Transfer_Encoding())) {
            continue;
        }
        if (http_iequals(key.view(), http_key::Content_Type())) {
            has_content_type = true;
        }
        req_str += key + ": " + value + http_split;
    }

    // Framing: exactly one length mechanism, recomputed from the actual body.
    if (!req.body.empty()) {
        if (!has_content_type) {
            req_str += "Content-Type: application/x-www-form-urlencoded\r\n";
        }
        req_str += "Content-Length: " + to_string(req.body.size()) + http_split;
    } else if (req.method.is_post() || req.method.is_put() || req.method.is_patch()) {
        req_str += "Content-Length: 0\r\n";
    }

    if (!config_.keep_alive) {
        req_str += "Connection: close\r\n";
    } else {
        req_str += "Connection: keep-alive\r\n";
    }

    req_str += http_split;

    if (!req.body.empty()) {
        req_str += req.body;
    }

    return req_str;
}

bool http_client::send_request(const string_view request_str, time_point& send_start) {
    send_start = steady_clock::now();

    try {
        return client_.send_all(request_str);
    } catch (const exception& e) {
        if (error_callback_) {
            error_callback_(e);
        }
        return false;
    }
}

optional<http_client_response> http_client::read_response(time_point& receive_start, const string& request_host,
                                                          const string& request_path, const bool expect_body,
                                                          http_client_error& error) {
    receive_start = steady_clock::now();
    error = http_client_error::none;

    string response_data;
    vector<char> buffer(config_.buffer_size.bytes());

    const auto max_size = config_.max_response_size.bytes();
    uint64_t wire_size = 0;
    const auto read_more = [&]() -> ssize_t {
        const ssize_t n = receive_http1(client_, buffer.data(), buffer.size());
        if (n > 0) {
            if (static_cast<uint64_t>(n) > max_size - wire_size) {
                return -1;
            }
            wire_size += static_cast<uint64_t>(n);
        }
        return n;
    };
    try {
        http_client_response meta;
        size_t body_start = 0;

        // RFC 9110 §15.2: 1xx responses (except 101) are interim;
        // keep reading until the final response arrives instead of returning the first one.
        for (;;) {
            size_t header_end_pos = response_data.find(http_split2);
            while (header_end_pos == string::npos) {
                const ssize_t n = read_more();
                if (n <= 0) {
                    error = n < 0 ? http_client_error::timeout : http_client_error::receive;
                    return none;
                }
                response_data.append(buffer.data(), n);
                if (response_data.size() > config_.max_response_size.bytes()) {
                    error = http_client_error::protocol;
                    return none;
                }
                header_end_pos = response_data.find(http_split2);
            }

            meta = http_client_response{};
            size_t body_offset = 0;
            if (!parse_response_head(response_data.view(0, header_end_pos + 4), meta, request_host, request_path,
                                     body_offset)) {
                error = http_client_error::protocol;
                return none;
            }
            const auto status_code = static_cast<uint16_t>(meta.status);
            if (status_code >= 100 && status_code < 200 && status_code != 101) {
                response_data.erase(0, header_end_pos + 4);
                if (response_data.size() > config_.max_response_size.bytes()) {
                    error = http_client_error::protocol;
                    return none;
                }
                continue;
            }
            body_start = header_end_pos + 4;
            break;
        }

        if (response_no_body(meta, !expect_body)) {
            if (response_data.size() != body_start) {
                error = http_client_error::protocol;
                return none;
            }
            return meta;
        }

        size_t body_received = response_data.size() - body_start;

        if (meta.has_content_length) {
            if (meta.content_length > max_size - body_start) {
                error = http_client_error::protocol;
                return none;
            }
            response_data.reserve(body_start + static_cast<size_t>(meta.content_length));
            while (body_received < meta.content_length) {
                const ssize_t n = read_more();
                if (n <= 0) {
                    error = n < 0 ? http_client_error::timeout : http_client_error::receive;
                    return none;
                }
                response_data.append(buffer.data(), n);
                body_received += static_cast<size_t>(n);
                if (progress_callback_) {
                    progress_callback_(body_received, static_cast<size_t>(meta.content_length));
                }
            }
            if (body_received != meta.content_length) {
                error = http_client_error::receive;
                return none;
            }
            meta.body.assign(response_data.data() + body_start, static_cast<size_t>(meta.content_length));
            return meta;
        }

        if (meta.chunked) {
            chunk_decoder decoder;
            if (response_data.size() > body_start) {
                decoder.push(response_data.view(body_start));
            }
            while (!decoder.is_done()) {
                if (!decoder.decode(meta.body, &meta.trailers)) {
                    error = http_client_error::protocol;
                    return none;
                }
                if (decoder.is_done()) {
                    break;
                }
                if (response_data.size() >= config_.max_response_size.bytes()) {
                    error = http_client_error::protocol;
                    return none;
                }
                const ssize_t n = read_more();
                if (n <= 0) {
                    error = n < 0 ? http_client_error::timeout : http_client_error::receive;
                    return none;
                }
                response_data.append(buffer.data(), n);
                decoder.push(string_view(buffer.data(), static_cast<size_t>(n)));
            }
            return meta;
        }

        // No framing: the body runs until the server closes the connection.
        ssize_t n = 0;
        while ((n = read_more()) > 0) {
            response_data.append(buffer.data(), static_cast<size_t>(n));
        }
        if (n < 0) {
            error = http_client_error::timeout;
            return none;
        }
        client_.disconnect();
        meta.body.assign(response_data.data() + body_start, response_data.size() - body_start);
        return meta;

    } catch (const exception& e) {
        string message = e.what();
        message.lowercase();
        error = message.contains("timeout") || message.contains("timed out") ? http_client_error::timeout
                                                                             : http_client_error::receive;
        if (error_callback_) {
            error_callback_(e);
        }
        return none;
    }
}

bool http_client::ensure_connected(const string& host, const ports port, const bool use_ssl) {
    if (client_.is_connected()) {
        if (client_.connected_host() == host && client_.connected_port() == port) {
            const bool expired = config_.keep_alive_idle_timeout > milliseconds(0) && last_activity_ != time_point{} &&
                                 steady_clock::now() - last_activity_ > config_.keep_alive_idle_timeout;
            if (!expired) {
                return true;
            }
        }
        client_.disconnect();
    }

    try {
        if (use_ssl) {
            client_.set_sni_hostname({});
        }
        return client_.connect(host, port);
    } catch (const exception& e) {
        if (error_callback_) {
            error_callback_(e);
        }
        return false;
    }
}

string http_client::proxy_authorization() const {
    if (config_.proxy_username.empty() && config_.proxy_password.empty()) {
        return {};
    }
    return "Basic " + base64_encode(config_.proxy_username + ":" + config_.proxy_password);
}

bool http_client::establish_proxy_tunnel(const string& host, const ports port) {
    string authority = host.contains(':') && !host.starts_with("[") ? "[" + host + "]" : host;
    authority += ":" + to_string(port.value());

    string connect_request = "CONNECT " + authority + " HTTP/1.1\r\nHost: " + authority + "\r\n";
    const string proxy_auth = proxy_authorization();
    if (!proxy_auth.empty()) {
        connect_request += "Proxy-Authorization: " + proxy_auth + "\r\n";
    }
    connect_request += "Proxy-Connection: keep-alive\r\n\r\n";
    if (!client_.send_all(connect_request.view())) {
        return false;
    }

    string response;
    char buffer[1024];
    constexpr auto max_header = 16_KB;

    try {
        while (!response.contains(http_split2)) {
            if (response.size() > max_header.bytes()) {
                return false;
            }
            const ssize_t n = client_.receive(buffer, sizeof(buffer));
            if (n <= 0) {
                return false;
            }
            response.append(buffer, static_cast<size_t>(n));
        }
    } catch (const exception&) {
        return false;
    }

    const size_t line_end = response.find(http_split);
    if (line_end == string::npos) {
        return false;
    }
    const string_view status_line = response.view(0, line_end);
    const size_t sp1 = status_line.find(' ');
    if (sp1 == string_view::npos) {
        return false;
    }
    const size_t sp2 = status_line.find(' ', sp1 + 1);
    uint16_t code = 0;
    try {
        code = uinteger16::parse(
                       status_line.view(sp1 + 1, (sp2 == string_view::npos ? status_line.size() : sp2) - sp1 - 1))
                       .value();
    } catch (...) {
        return false;
    }
    if (code < 200 || code >= 300) {
        return false;
    }

    // RFC 9110 §9.3.6: after a 2xx CONNECT response the tunnel is transparent;
    // start the TLS handshake with the origin through the tunnel.
    auto ctx = custom_ssl_context_ ? custom_ssl_context_->clone() : ssl_context(ssl_method::tls_client);
    ctx.set_verify_mode(config_.verify_ssl ? ssl_verify::peer : ssl_verify::none);
    return client_.upgrade_to_ssl_for_origin(move(ctx), host);
}

bool http_client::prepare_connection(const string& scheme, const string& host, const ports port) {
    if (!config_.proxy_host.empty() && config_.proxy_port != ports::undef) {
        if (scheme == "https") {
            // Reuse an existing tunnel only for the same target origin.
            if (client_.is_connected() && proxy_tunnel_active_ && proxy_tunnel_host_ == host &&
                proxy_tunnel_port_ == port) {
                return true;
            }
            if (client_.is_connected()) {
                client_.disconnect();
            }
            proxy_tunnel_active_ = false;
            try {
                if (client_.has_ssl_context()) {
                    client_.clear_ssl_context();
                }
            } catch (...) {
                return false;
            }
            if (!ensure_connected(config_.proxy_host, config_.proxy_port, false)) {
                return false;
            }
            if (!establish_proxy_tunnel(host, port)) {
                client_.disconnect();
                return false;
            }
            proxy_tunnel_host_ = host;
            proxy_tunnel_port_ = port;
            proxy_tunnel_active_ = true;
            return true;
        }

        if (client_.is_connected() && (proxy_tunnel_active_ || client_.connected_host() != config_.proxy_host ||
                                       client_.connected_port() != config_.proxy_port)) {
            client_.disconnect();
            proxy_tunnel_active_ = false;
        }
        try {
            if (client_.has_ssl_context()) {
                client_.clear_ssl_context();
            }
        } catch (...) {
            return false;
        }
        return ensure_connected(config_.proxy_host, config_.proxy_port, false);
    }

    if (proxy_tunnel_active_) {
        // Leaving tunnel mode for a direct request.
        client_.disconnect();
        proxy_tunnel_active_ = false;
    }
    if (scheme != "https" && client_.is_connected() && client_.has_ssl_context()) {
        client_.disconnect();
    }
    try {
        if (client_.has_ssl_context() && scheme != "https") {
            client_.clear_ssl_context();
        }
    } catch (...) {
        return false;
    }

    const bool need_ssl = scheme == "https";
    if (need_ssl && (!client_.has_ssl_context() || client_.get_verify_peer() != config_.verify_ssl)) {
        if (client_.is_connected()) {
            client_.disconnect();
        }
        client_.set_verify_peer(config_.verify_ssl);
        if (!client_.has_ssl_context()) {
            auto ctx = custom_ssl_context_ ? custom_ssl_context_->clone() : ssl_context(ssl_method::tls_client);
            client_.set_ssl_context(move(ctx));
        }
    }
    return ensure_connected(host, port, need_ssl);
}

milliseconds http_client::retry_backoff(const uint16_t attempt, const http_client_response& response) const {
    const retry_policy& policy = config_.retry;
    constexpr milliseconds representable = numeric_traits<uint32_t>::max();
    const auto limit = policy.max_backoff > milliseconds(0) ? min(policy.max_backoff, representable) : representable;

    if (policy.honor_retry_after) {
        const milliseconds hinted = parse_retry_after(response);
        if (hinted > milliseconds(0)) {
            return min(hinted, limit);
        }
    }

    auto delay = min(max(policy.initial_backoff, milliseconds(0)), limit);
    const uint16_t multiplier = policy.backoff_multiplier == 0 ? 1 : policy.backoff_multiplier;
    for (uint16_t i = 1; i < attempt; ++i) {
        if (delay.count() > limit.count() / multiplier) {
            return limit;
        }
        delay = delay * multiplier;
    }
    return delay;
}

bool http_client::should_retry(const http_client_request& request, const http_client_response& response,
                               const attempt_failure failure) const noexcept {
    if (request.stream_body || failure == attempt_failure::terminal) {
        return false;
    }
    if (failure == attempt_failure::unprocessed) {
        return config_.retry.retry_on_transport_error;
    }
    if (!can_replay_request(request)) {
        return false;
    }
    return failure == attempt_failure::uncertain
                   ? config_.retry.retry_on_transport_error
                   : config_.retry.retry_on_status_code && is_retryable_status(response.status);
}

bool http_client::allow_cross_origin_redirect() const noexcept {
    if (custom_ssl_context_ || has_http3_identity(config_)) {
        return false;
    }
    for (const auto& header: persistent_headers_) {
        if (http_iequals(header.first.view(), http_key::Authorization()) ||
            http_iequals(header.first.view(), http_key::Proxy_Authorization()) ||
            http_iequals(header.first.view(), http_key::Cookie())) {
            return false;
        }
    }
    return true;
}

http_client::request_budget http_client::make_request_budget() const noexcept {
    request_budget budget;
    const uint16_t attempts = config_.retry.max_attempts == 0 ? 1 : config_.retry.max_attempts;
    budget.retries_left = static_cast<uint16_t>(attempts > 1 ? attempts - 1 : 0);
    if (config_.retry.total_timeout > milliseconds(0)) {
        budget.has_deadline = true;
        budget.deadline = steady_clock::now() + config_.retry.total_timeout;
    }
    return budget;
}

http_client_response http_client::do_request(http_client_request request, const int redirect_count) {
    request_budget budget = make_request_budget();
    return do_request(move(request), redirect_count, budget);
}

http_client_response http_client::do_request(http_client_request request, const int redirect_count,
                                             request_budget& budget) {
    for (;;) {
        if (budget.has_deadline && steady_clock::now() >= budget.deadline) {
            http_client_response response;
            response.status = http_status::internal_server_error;
            response.status_message = "Request deadline exceeded";
            response.error = http_client_error::timeout;
            response.error_message = response.status_message;
            response.redirect_count = redirect_count;
            return response;
        }
        auto failure = attempt_failure::none;
        http_client_response response = do_request_once(request, redirect_count, failure, budget);
        if (response.redirect_count != redirect_count || budget.retries_left == 0 ||
            !should_retry(request, response, failure)) {
            return response;
        }
        --budget.retries_left;
        ++budget.retry_index;

        // A retry must never reuse a connection whose previous response was already consumed/closed;
        // otherwise the next request can silently attach to a half-closed socket.
        if (client_.is_connected()) {
            client_.disconnect();
        }

        milliseconds delay = retry_backoff(budget.retry_index, response);
        if (budget.has_deadline) {
            const auto now = steady_clock::now();
            if (now >= budget.deadline) {
                return response;
            }
            delay = min(delay, time_cast<milliseconds>(budget.deadline - now));
        }
        this_thread::sleep_for(delay);
    }
}

struct http_client::http3_connection {
    shared_ptr<quic_udp_transport> transport_;
    http3_client client_;
    string host_;
    ports port_;
    time_point last_used_;

    http3_connection(shared_ptr<quic_udp_transport> transport, const http_client_request& request) :
    transport_(move(transport)),
    client_(*transport_),
    host_(request.host),
    port_(request.port) {
        client_.start();
    }
};

void http_client::close_http3_connection() noexcept {
    shared_ptr<http3_connection> connection;
    {
        lock<mutex> lock(h3_mutex_);
        connection = move(h3_connection_);
    }
    if (connection != nullptr) {
        connection->transport_->close_connection(http3_error::no_error);
    }
}

http_client::~http_client() { close_http3_connection(); }

shared_ptr<http_client::http3_connection> http_client::connect_http3(const http_client_request& request) {
    const auto is_idle_expired = [this](const shared_ptr<http3_connection>& connection, const time_point now) noexcept {
        return config_.keep_alive_idle_timeout > milliseconds(0) && connection->last_used_ != time_point{} &&
               now - connection->last_used_ > config_.keep_alive_idle_timeout;
    };
    {
        lock<mutex> guard(h3_mutex_);
        const auto now = steady_clock::now();
        if (h3_connection_ != nullptr && h3_connection_->host_ == request.host &&
            h3_connection_->port_ == request.port && h3_connection_->client_.accepting_requests() &&
            !is_idle_expired(h3_connection_, now)) {
            h3_connection_->last_used_ = now;
            return h3_connection_;
        }
    }
    // Perform the blocking QUIC handshake outside h3_mutex_ so it does not stall other HTTP/3 callers.
    auto transport = quic_udp_client::connect(request.host, request.port, config_.verify_ssl, config_.connect_timeout,
                                              config_.http3_certificate_pem, config_.http3_private_key_pem,
                                              config_.http3_trust_store);
    if (transport == nullptr) {
        return {};
    }
    auto connection = make_shared<http3_connection>(move(transport), request);
    connection->last_used_ = steady_clock::now();
    shared_ptr<http3_connection> retired;
    {
        lock<mutex> guard(h3_mutex_);
        const auto now = steady_clock::now();
        if (h3_connection_ != nullptr && h3_connection_->host_ == request.host &&
            h3_connection_->port_ == request.port && h3_connection_->client_.accepting_requests() &&
            !is_idle_expired(h3_connection_, now)) {
            // Another caller installed a usable connection while this handshake was in flight.
            retired = connection;
            connection = h3_connection_;
            h3_connection_->last_used_ = now;
        } else {
            retired = move(h3_connection_);
            h3_connection_ = connection;
        }
    }
    if (retired != nullptr && retired != connection) {
        // Close the replaced connection outside the cache lock because closing joins transport threads.
        retired->transport_->close_connection(http3_error::no_error);
    }
    return connection;
}

optional<http_client_response> http_client::try_http3_request(const http_client_request& request,
                                                              const url& request_url, attempt_failure& failure) {
    shared_ptr<http3_connection> connection;
    const auto started = steady_clock::now();
    try {
        connection = connect_http3(request);
    } catch (const exception&) {
        return none;
    }
    if (connection == nullptr) {
        return none;
    }
    try {
        http_client_request h3_request = request;
        h3_request.version = "HTTP/3";
        const stream_callback_scope callback(*this);
        string body;
        http3_client::response_sink sink;
        sink.on_data = [&body](const string_view bytes) {
            body.append(bytes);
            return true;
        };
        auto h3_response = connection->client_.request_stream(h3_request, config_.receive_timeout,
                                                              config_.receive_timeout, config_.max_response_size, sink);
        {
            lock<mutex> guard(h3_mutex_);
            if (h3_connection_ == connection) {
                h3_connection_->last_used_ = steady_clock::now();
            }
        }

        http_client_response response;
        response.http_version_major = 3;
        response.http_version_minor = 0;
        if (h3_response.stream_completion != http_stream_completion::complete) {
            failure = h3_response.request_unprocessed ? attempt_failure::unprocessed : attempt_failure::uncertain;
            response.status = http_status::internal_server_error;
            response.status_message = move(h3_response.stream_error);
            response.error = h3_response.request_unprocessed ? http_client_error::connect
                             : h3_response.stream_completion == http_stream_completion::timed_out
                                     ? http_client_error::timeout
                                     : (h3_response.stream_completion == http_stream_completion::cancelled
                                                ? http_client_error::cancelled
                                                : http_client_error::receive);
            response.error_message = response.status_message;
            return response;
        }
        response.status = http_status_from_code(h3_response.status);
        response.status_message = http_status_message(response.status);
        response.headers = move(h3_response.headers);
        response.trailers = move(h3_response.trailers);
        response.body = move(body);
        response.effective_url = request_url.to_string();
        response.total_time = time_cast<milliseconds>(steady_clock::now() - started);
        return response;
    } catch (const exception& e) {
        failure = attempt_failure::uncertain;
        http_client_response failed_response;
        failed_response.http_version_major = 3;
        failed_response.http_version_minor = 0;
        failed_response.status = http_status::internal_server_error;
        failed_response.status_message = e.what();
        failed_response.error = http_client_error::connect;
        failed_response.error_message = failed_response.status_message;
        return failed_response;
    }
}

http_client_request http_client::prepare_multiplexed_request(const http_client_request& request,
                                                             const url& target) const {
    auto outgoing = request;
    for (const auto& entry: persistent_headers_) {
        if (outgoing.header(entry.first).empty()) {
            outgoing.set_header(entry.first, entry.second);
        }
    }
    const auto cookies = build_cookie_header(target);
    if (!cookies.empty()) {
        outgoing.set_header("cookie", cookies);
    }
    return outgoing;
}

bool http_client::connect_http2(const http_client_request& request) {
    if (h2_client_ == nullptr) {
        http2_client::config settings;
        settings.connect_timeout = config_.connect_timeout;
        settings.send_timeout = config_.send_timeout;
        settings.receive_timeout = config_.receive_timeout;
        settings.max_response_size = config_.max_response_size;
        settings.verify_ssl = config_.verify_ssl;
        h2_client_ = make_unique<http2_client>(*ctx_, move(settings));
    }
    try {
        return h2_client_->connect(request.host, request.port, request.scheme == "https");
    } catch (const exception&) {
        h2_client_.reset();
        return false;
    }
}

optional<http_client_response> http_client::try_http2_request(const http_client_request& request,
                                                              attempt_failure& failure) {
    if (!connect_http2(request)) {
        return none;
    }
    http_client_response response;
    response.http_version_major = 2;
    response.http_version_minor = 0;
    http2_client_response result;
    try {
        vector<http_client_request> requests;
        requests.push_back(request);
        auto responses = h2_client_->request_many(requests);
        result = move(responses.front());
    } catch (const exception& e) {
        failure = attempt_failure::uncertain;
        h2_client_.reset();
        response.status = http_status::internal_server_error;
        response.status_message = e.what();
        response.error = http_client_error::receive;
        response.error_message = response.status_message;
        return response;
    }
    if (!result.ok) {
        failure = http2_request_unprocessed(result) ? attempt_failure::unprocessed : attempt_failure::uncertain;
        response.error = result.failure == http2_failure_kind::timeout
                                 ? http_client_error::timeout
                                 : (result.failure == http2_failure_kind::protocol_error
                                            ? http_client_error::protocol
                                            : (failure == attempt_failure::unprocessed ? http_client_error::connect
                                                                                       : http_client_error::receive));
    }
    response.status = result.ok ? http_status_from_code(result.status) : http_status::internal_server_error;
    response.status_message = result.ok ? move(result.status_message) : move(result.error_message);
    response.error_message = response.error == http_client_error::none ? string() : response.status_message;
    response.headers = move(result.headers);
    response.trailers = move(result.trailers);
    response.body = move(result.body);
    return response;
}

void http_client::record_client_metrics(const string_view method, const http_client_response& response,
                                        const milliseconds elapsed, const bool transport_failed) {
    try {
        http_metric_labels labels;
        labels.set("method", string(method.data(), method.size()));
        labels.set("status", to_string(static_cast<uint16_t>(response.status)));
        if (transport_failed) {
            labels.set("error", "transport");
        }
        auto& metrics = http_metrics::instance();
        metrics.increment(string(http_metric_client_requests), labels);
        metrics.observe(string(http_metric_client_duration), labels, static_cast<double>(elapsed.count()));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Metrics must never affect request handling.
    }
}

http_client_response http_client::do_request_once(http_client_request request, const int redirect_count,
                                                  attempt_failure& failure, request_budget& budget) {
    http_client_response response;
    response.redirect_count = redirect_count;
    const auto start_time = steady_clock::now();

    url req_url;
    req_url.scheme = request.scheme;
    req_url.host = request.host;
    req_url.port = request.port;
    req_url.path = request.path;

    http_span span;
    if (config_.enable_tracing) {
        optional<http_trace_context> parent;
        const string_view traceparent = request.header("traceparent");
        if (!traceparent.empty()) {
            parent = http_trace_context::parse(traceparent);
        }
        span = http_tracer::instance().start_span("HTTP " + request.method.to_string(),
                                                  parent.has_value() ? &parent.value() : nullptr);
        if (span.valid()) {
            request.set_header("traceparent", span.context().to_traceparent());
        }
    }
    const string method_name = request.method.to_string();
    const auto finish = [&method_name, &response, &span, start_time](const bool failed) {
        if (span.valid()) {
            span.set_status(static_cast<uint16_t>(response.status));
        }
        record_client_metrics(method_name.view(), response, time_cast<milliseconds>(steady_clock::now() - start_time),
                              failed);
    };

    const auto complete = [&]() -> http_client_response {
        response.total_time = time_cast<milliseconds>(steady_clock::now() - start_time);
        response.effective_url = req_url.to_string();
        response.redirect_count = redirect_count;
        update_cookies(response.cookies, req_url);
        if (!request.stream_body && config_.follow_redirects && is_followable_redirect(response.status) &&
            redirect_count < config_.max_redirects) {
            if (auto follow_up =
                        build_redirect_request(request, response, move(req_url), allow_cross_origin_redirect())) {
                finish(false);
                return do_request(move(*follow_up), redirect_count + 1, budget);
            }
        }
        finish(false);
        return move(response);
    };

    const bool h2 = config_.preferred == protocol_preference::http2;
    const bool h3 = config_.preferred == protocol_preference::http3 ||
                    (request.scheme == "https" && config_.preferred == protocol_preference::auto_select);
    if (request.stream_body && (!h3 || request.scheme != "https" || !request.body.empty())) {
        NEFORCE_THROW_EXCEPTION(value_exception("A streamed upload requires HTTPS over HTTP/3 and no buffered body"));
    }
    if (h2 || h3) {
        const auto connect_start = steady_clock::now();
        optional<http_client_response> result;
        if (config_.proxy_host.empty() && !custom_ssl_context_) {
            auto outgoing = prepare_multiplexed_request(request, req_url);
            if (h2) {
                result = try_http2_request(outgoing, failure);
            } else if (request.scheme == "https") {
                result = try_http3_request(outgoing, req_url, failure);
            }
        }
        if (result) {
            response = move(*result);
            response.connect_time = time_cast<milliseconds>(steady_clock::now() - connect_start);
            if (failure != attempt_failure::none) {
                if (response.error == http_client_error::none) {
                    response.error = failure == attempt_failure::unprocessed ? http_client_error::connect
                                                                             : http_client_error::receive;
                }
                if (response.error_message.empty()) {
                    response.error_message = response.status_message;
                }
                response.effective_url = req_url.to_string();
                response.redirect_count = redirect_count;
                finish(true);
                return response;
            }
            read_response_cookies(response, request);
            return complete();
        }
        if (request.stream_body || !config_.fallback_to_http1 ||
            (h3 && (!config_.http3_certificate_pem.empty() || !config_.http3_private_key_pem.empty()))) {
            response.status = http_status::internal_server_error;
            response.status_message = h2 ? "HTTP/2 connection failed" : "HTTP/3 connection failed";
            response.error = http_client_error::connect;
            response.error_message = response.status_message;
            response.effective_url = req_url.to_string();
            failure = attempt_failure::unprocessed;
            finish(true);
            return response;
        }
    }

    const bool had_reusable_connection = client_.is_connected() && client_.connected_host() == request.host &&
                                         client_.connected_port() == request.port;
    const auto connect_start = steady_clock::now();
    if (!prepare_connection(request)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Connection failed";
        response.error = http_client_error::connect;
        response.error_message = response.status_message;
        response.effective_url = req_url.to_string();
        failure = attempt_failure::unprocessed;
        finish(true);
        return response;
    }
    response.connect_time = time_cast<milliseconds>(steady_clock::now() - connect_start);
    http_metrics::instance().observe(http_metric_client_connect, {},
                                     static_cast<double>(response.connect_time.count()));

    optional<http_client_response> resp_opt;
    http_client_error read_error = http_client_error::none;
    const auto exchange = [&]() -> bool {
        const string request_str = build_request_str(request, req_url);
        steady_clock::time_point send_start;
        if (!send_request(request_str.view(), send_start)) {
            client_.disconnect();
            response.status_message = "Send failed";
            response.error = http_client_error::send;
            response.error_message = response.status_message;
            return false;
        }
        response.send_time = time_cast<milliseconds>(steady_clock::now() - send_start);

        steady_clock::time_point receive_start;
        read_error = http_client_error::none;
        resp_opt = read_response(receive_start, request.host, request.path, !request.method.is_head(), read_error);
        if (!resp_opt) {
            client_.disconnect();
            response.status_message = "Receive/Parse failed";
            response.error = read_error == http_client_error::none ? http_client_error::receive : read_error;
            response.error_message = response.status_message;
            return false;
        }
        response.receive_time = time_cast<milliseconds>(steady_clock::now() - receive_start);
        return true;
    };

    bool exchanged = exchange();
    if (!exchanged && had_reusable_connection && config_.proxy_host.empty() && can_replay_request(request) &&
        !request.stream_body) {
        // A kept-alive connection may have been closed by the peer while idle. Rebuild it once and resend
        // idempotent requests on a fresh connection instead of failing the caller's first request.
        if (prepare_connection(request)) {
            exchanged = exchange();
        }
    }
    if (!exchanged) {
        response.status = http_status::internal_server_error;
        if (response.status_message.empty()) {
            response.status_message = "Send failed";
        }
        if (response.error == http_client_error::none) {
            response.error = http_client_error::send;
        }
        if (response.error_message.empty()) {
            response.error_message = response.status_message;
        }
        response.effective_url = req_url.to_string();
        failure = attempt_failure::uncertain;
        finish(true);
        return response;
    }

    response = move(*resp_opt);
    response.total_time = time_cast<milliseconds>(steady_clock::now() - start_time);
    response.effective_url = req_url.to_string();
    response.redirect_count = redirect_count;
    last_activity_ = steady_clock::now();

    // If the server sent Connection:
    // close, proactively disconnect so the next request reconnects.
    // Otherwise is_connected() returns true (socket fd still open in CLOSE_WAIT)
    // and subsequent send/receive fail with 500.
    if (!response_keep_alive(response)) {
        client_.disconnect();
    }

    return complete();
}

http_client_response http_client::stream_http2(const http_client_request& request, const http_stream_observer& observer,
                                               http_stream_handle* handle, const int redirect_count,
                                               attempt_failure& failure) {
    // http_client allows a single in-flight request; the stream keeps this client busy until completion.
    const auto start = steady_clock::now();
    url origin;
    origin.scheme = request.scheme;
    origin.host = request.host;
    origin.port = request.port;
    origin.path = request.path;
    http_client_response response;
    response.http_version_major = 2;
    response.http_version_minor = 0;
    response.effective_url = origin.to_string();
    response.redirect_count = redirect_count;

    bool headers_received = false;
    optional<http_client_request> redirect;
    http2_client::response_sink sink;
    sink.cancelled_ = [handle] { return handle != nullptr && handle->is_aborted(); };
    sink.on_headers_ = [&](const http2_client_response& head) {
        if (sink.cancelled_()) {
            return false;
        }
        headers_received = true;
        response.status = http_status_from_code(head.status);
        response.status_message = head.status_message;
        response.headers = head.headers;
        read_response_cookies(response, request);
        if (config_.follow_redirects && redirect_count < config_.max_redirects &&
            is_followable_redirect(response.status)) {
            redirect = build_redirect_request(request, response, url(origin), allow_cross_origin_redirect());
        }
        if (!redirect && observer.on_headers) {
            observer.on_headers(response);
        }
        sink.progress_ = steady_clock::now();
        return !sink.cancelled_();
    };
    sink.on_data_ = [&](const string_view data) {
        if (sink.cancelled_()) {
            return false;
        }
        if (!redirect && !observer.on_data(data)) {
            if (handle != nullptr) {
                handle->abort();
            }
            return false;
        }
        return !sink.cancelled_();
    };

    http2_client_response result;
    result.ok = false;
    exception_ptr observer_error;
    const auto deliver_headers = move(sink.on_headers_);
    const auto deliver_data = move(sink.on_data_);
    sink.on_headers_ = [&](const http2_client_response& head) {
        try {
            return deliver_headers(head);
        } catch (...) {
            observer_error = current_exception();
            return false;
        }
    };
    sink.on_data_ = [&](const string_view bytes) {
        try {
            return deliver_data(bytes);
        } catch (...) {
            observer_error = current_exception();
            return false;
        }
    };

    {
        const stream_callback_scope observed(*this);
        try {
            const auto idle = config_.stream_idle_timeout > milliseconds(0) ? config_.stream_idle_timeout
                                                                            : config_.receive_timeout;
            vector<http_client_request> outgoing;
            outgoing.push_back(prepare_multiplexed_request(request, origin));
            auto results = h2_client_->request_batch(outgoing, idle, &sink);
            result = move(results.front());
        } catch (const exception& error) {
            result.error_message = sink.cancelled_() ? "Aborted" : error.what();
        }
    }
    if (observer_error) {
        rethrow_exception(observer_error);
    }
    response.receive_time = response.total_time = time_cast<milliseconds>(steady_clock::now() - start);
    response.stream_completion = result.stream_completion;
    if (!result.ok) {
        failure = http2_request_unprocessed(result) ? attempt_failure::unprocessed : attempt_failure::uncertain;
        if (response.stream_completion == http_stream_completion::not_streaming) {
            response.stream_completion =
                    sink.cancelled_() ? http_stream_completion::cancelled : http_stream_completion::failed;
        }
        if (!headers_received) {
            response.status = http_status::internal_server_error;
            response.status_message = move(result.error_message);
        }
    } else {
        response.trailers = move(result.trailers);
    }
    update_cookies(response.cookies, origin);
    if (response.stream_completion == http_stream_completion::complete && redirect && !sink.cancelled_()) {
        return do_request_stream(*redirect, observer, handle, redirect_count + 1);
    }
    return response;
}

optional<http_client_response> http_client::stream_http3(const http_client_request& request, const url& origin,
                                                         const http_stream_observer& observer,
                                                         http_stream_handle* handle, const int redirect_count,
                                                         attempt_failure& failure) {
    http_client_response response;
    response.http_version_major = 3;
    response.http_version_minor = 0;
    response.effective_url = origin.to_string();
    response.redirect_count = redirect_count;
    const auto start = steady_clock::now();
    optional<http_client_request> redirect;
    exception_ptr observer_error;
    bool headers_received = false;
    shared_ptr<http3_connection> connection;
    try {
        connection = connect_http3(request);
    } catch (...) {
        return none;
    }
    if (connection == nullptr) {
        return none;
    }
    {
        response.connect_time = time_cast<milliseconds>(steady_clock::now() - start);
        http3_client::response_sink sink;
        sink.cancelled = [handle] { return handle != nullptr && handle->is_aborted(); };
        sink.on_headers = [&](const http3_client_response& head) {
            headers_received = true;
            response.status = http_status_from_code(head.status);
            response.status_message = http_status_message(response.status);
            response.headers = head.headers;
            read_response_cookies(response, request);
            if (!request.stream_body && config_.follow_redirects && redirect_count < config_.max_redirects &&
                is_followable_redirect(response.status)) {
                redirect = build_redirect_request(request, response, url(origin), allow_cross_origin_redirect());
            }
            try {
                if (!redirect && observer.on_headers) {
                    observer.on_headers(response);
                }
            } catch (...) {
                observer_error = current_exception();
                return false;
            }
            return !sink.cancelled();
        };
        sink.on_data = [&](const string_view data) {
            try {
                if (!redirect && !observer.on_data(data)) {
                    if (handle != nullptr) {
                        handle->abort();
                    }
                    return false;
                }
            } catch (...) {
                observer_error = current_exception();
                return false;
            }
            return !sink.cancelled();
        };
        const stream_callback_scope observed(*this);
        try {
            const auto idle = config_.stream_idle_timeout > milliseconds(0) ? config_.stream_idle_timeout
                                                                            : config_.receive_timeout;
            auto outgoing = prepare_multiplexed_request(request, origin);
            const auto receive_start = steady_clock::now();
            auto result = connection->client_.request_stream(outgoing, config_.receive_timeout, idle,
                                                             config_.max_response_size, sink);
            response.receive_time = time_cast<milliseconds>(steady_clock::now() - receive_start);
            response.trailers = move(result.trailers);
            response.stream_completion = result.stream_completion;
            if (result.request_unprocessed) {
                failure = attempt_failure::unprocessed;
            }
            if ((result.stream_completion != http_stream_completion::complete) && (!headers_received)) {
                response.status = http_status::internal_server_error;
                response.status_message = move(result.stream_error);
            }
        } catch (const exception& error) {
            response.stream_completion = http_stream_completion::failed;
            if (!headers_received) {
                response.status = http_status::internal_server_error;
                response.status_message = error.what();
            }
        }
    }
    if (observer_error) {
        rethrow_exception(observer_error);
    }
    response.total_time = time_cast<milliseconds>(steady_clock::now() - start);
    update_cookies(response.cookies, origin);
    if (response.stream_completion != http_stream_completion::complete && failure == attempt_failure::none) {
        failure = response.stream_completion == http_stream_completion::cancelled ? attempt_failure::terminal
                                                                                  : attempt_failure::uncertain;
    }
    if (response.stream_completion == http_stream_completion::complete && redirect &&
        (handle == nullptr || !handle->is_aborted())) {
        return do_request_stream(*redirect, observer, handle, redirect_count + 1);
    }
    return response;
}

http_client_response http_client::stream_once(const http_client_request& request, const int redirect_count,
                                              const http_stream_observer& observer, http_stream_handle* handle,
                                              attempt_failure& failure) {
    http_client_response response;
    response.redirect_count = redirect_count;
    response.stream_completion = http_stream_completion::failed;
    const auto start_time = steady_clock::now();
    bool transport_failed = false;
    const auto classify = [&]() noexcept {
        if (failure == attempt_failure::none && transport_failed) {
            failure = attempt_failure::uncertain;
        }
    };
    scope_exit<decltype(classify)> classify_failure(classify);

    url req_url;
    req_url.scheme = request.scheme;
    req_url.host = request.host;
    req_url.port = request.port;
    req_url.path = request.path;

    if (handle != nullptr && handle->is_aborted()) {
        failure = attempt_failure::terminal;
        response.stream_completion = http_stream_completion::cancelled;
        response.status = http_status::internal_server_error;
        response.status_message = "Aborted";
        response.effective_url = req_url.to_string();
        return response;
    }

    if (request.stream_body &&
        (request.scheme != "https" || !request.body.empty() ||
         (config_.preferred != protocol_preference::http3 && config_.preferred != protocol_preference::auto_select))) {
        NEFORCE_THROW_EXCEPTION(value_exception("A streamed upload requires HTTPS over HTTP/3 and no buffered body"));
    }
    if (config_.preferred == protocol_preference::http2) {
        if (config_.proxy_host.empty() && !custom_ssl_context_ && connect_http2(request)) {
            return stream_http2(request, observer, handle, redirect_count, failure);
        }
        if (!config_.fallback_to_http1) {
            response.status = http_status::internal_server_error;
            response.status_message = "HTTP/2 connection failed";
            response.error = http_client_error::connect;
            response.error_message = response.status_message;
            response.effective_url = req_url.to_string();
            failure = attempt_failure::unprocessed;
            return response;
        }
    } else if (config_.preferred == protocol_preference::http3 ||
               (config_.preferred == protocol_preference::auto_select && request.scheme == "https")) {
        if (request.scheme == "https" && config_.proxy_host.empty() && !custom_ssl_context_) {
            if (auto streamed = stream_http3(request, req_url, observer, handle, redirect_count, failure)) {
                return move(*streamed);
            }
        }
        if (request.stream_body || !config_.fallback_to_http1 || has_http3_identity(config_)) {
            response.http_version_major = 3;
            response.stream_completion = http_stream_completion::failed;
            response.status = http_status::internal_server_error;
            response.status_message = "HTTP/3 connection failed";
            response.error = http_client_error::connect;
            response.error_message = response.status_message;
            response.effective_url = req_url.to_string();
            failure = attempt_failure::unprocessed;
            return response;
        }
    }

    const auto connect_start = steady_clock::now();
    if (!prepare_connection(request)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Connection failed";
        response.effective_url = req_url.to_string();
        failure = attempt_failure::unprocessed;
        return response;
    }
    response.connect_time = time_cast<milliseconds>(steady_clock::now() - connect_start);

    if (handle != nullptr && handle->is_aborted()) {
        failure = attempt_failure::terminal;
        response.stream_completion = http_stream_completion::cancelled;
        response.status = http_status::internal_server_error;
        response.status_message = "Aborted";
        response.effective_url = req_url.to_string();
        return response;
    }

    const string request_str = build_request_str(request, req_url);
    steady_clock::time_point send_start;
    if (!send_request(request_str.view(), send_start)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Send failed";
        response.effective_url = req_url.to_string();
        transport_failed = true;
        return response;
    }
    response.send_time = time_cast<milliseconds>(steady_clock::now() - send_start);

    if (handle != nullptr && client_.is_connected()) {
        try {
            handle->attach(client_.socket().native_handle());
        } catch (const exception& e) {
            NEFORCE_REPORT_EXCEPTION(e);
        }
    }

    // The unbinder has to outlive every return path below, so it is declared before the read loop.
    struct handle_unbinder {
        http_stream_handle* handle_;

        ~handle_unbinder() {
            if (handle_ != nullptr) {
                handle_->detach();
            }
        }
    } unbinder{handle};

    const stream_timeout_guard timeout_guard(client_, config_.stream_idle_timeout);

    const auto aborted_by_caller = [handle] { return handle != nullptr && handle->is_aborted(); };
    bool suppress_observer = false;
    const auto emit = [&observer, handle, &suppress_observer](const string_view data) {
        if (handle != nullptr && handle->is_aborted()) {
            return false;
        }
        if (suppress_observer || !observer.on_data) {
            return true;
        }
        if (observer.on_data(data)) {
            return true;
        }
        if (handle != nullptr) {
            handle->abort();
        }
        return false;
    };

    const bool plain_transport = request.scheme != "https";
    const auto idle_limit =
            config_.stream_idle_timeout > milliseconds(0) ? config_.stream_idle_timeout : config_.receive_timeout;
    auto* secure = plain_transport ? nullptr : dynamic_cast<ssl_socket*>(&client_.socket());
    const stream_nonblocking_guard nonblocking_guard(
            client_, plain_transport || (secure != nullptr && idle_limit > milliseconds(0)));
    const auto clear_deadline = [&]() {
        if (secure != nullptr && client_.is_connected()) {
            secure->get_ssl_stream().set_io_deadline(none);
        }
    };
    scope_exit<decltype(clear_deadline)> deadline_guard(clear_deadline);
    auto last_data_at = steady_clock::now();
    bool timed_out = false;
    uint64_t raw_read = 0;
    const uint64_t max_size = config_.max_response_size.bytes();

    const auto receive_chunk = [&](char* data, const size_t size) -> ssize_t {
        const auto idle_expired = [&]() {
            if (idle_limit <= milliseconds(0)) {
                return false;
            }
            if (secure != nullptr && secure->get_ssl_stream().last_error().contains("timeout")) {
                return true;
            }
            return steady_clock::now() - last_data_at + milliseconds(1) >= idle_limit;
        };
        for (;;) {
            if (aborted_by_caller()) {
                return -1;
            }
            if (idle_expired()) {
                timed_out = true;
                return -2;
            }
            try {
                if (plain_transport && !wait_socket_readable(client_.socket(), milliseconds{50})) {
                    continue;
                }
                if (secure != nullptr && idle_limit > milliseconds(0)) {
                    secure->get_ssl_stream().set_io_deadline(last_data_at + idle_limit);
                }
                const ssize_t n = receive_http1(client_, data, size);
                if (aborted_by_caller()) {
                    return -1;
                }
                if (n > 0) {
                    if (static_cast<uint64_t>(n) > max_size - raw_read) {
                        return -2;
                    }
                    raw_read += static_cast<uint64_t>(n);
                    last_data_at = steady_clock::now();
                } else if (n < 0) {
                    if (plain_transport) {
                        continue;
                    }
                    timed_out = idle_expired();
                    return -2;
                }
                if (n == 0 && idle_expired()) {
                    // TLS reads may only observe a peer close/error after the idle deadline has passed;
                    // classify by elapsed idle time so an idle timeout is not reported as a plain failure.
                    timed_out = true;
                }
                return n;
            } catch (const exception&) {
                if (aborted_by_caller()) {
                    return -1;
                }
                // TLS io deadlines surface as exceptions; mark the idle timeout explicitly.
                timed_out = idle_expired();
                return -2;
            }
        }
    };

    const auto receive_start = steady_clock::now();
    vector<char> buffer(config_.buffer_size.bytes());

    // Read the header block. Whatever follows it in the same read belongs to the body.
    string head;
    size_t header_end = string::npos;
    while (header_end == string::npos) {
        if (aborted_by_caller()) {
            response.stream_completion = http_stream_completion::cancelled;
            response.status = http_status::internal_server_error;
            response.status_message = "Aborted";
            response.effective_url = req_url.to_string();
            client_.disconnect();
            return response;
        }

        const ssize_t n = receive_chunk(buffer.data(), buffer.size());
        if (n < 0) {
            response.stream_completion =
                    n == -1 ? http_stream_completion::cancelled
                            : (timed_out ? http_stream_completion::timed_out : http_stream_completion::failed);
            response.status = http_status::internal_server_error;
            response.status_message = n == -1 ? "Aborted" : "Receive/Parse failed";
            response.effective_url = req_url.to_string();
            transport_failed = n != -1;
            client_.disconnect();
            return response;
        }
        if (n == 0) {
            response.status = http_status::internal_server_error;
            response.status_message = "Receive/Parse failed";
            response.effective_url = req_url.to_string();
            transport_failed = true;
            client_.disconnect();
            return response;
        }

        head.append(buffer.data(), static_cast<size_t>(n));
        header_end = head.find(http_split2);

        if (header_end == string::npos && raw_read > max_size) {
            response.status = http_status::internal_server_error;
            response.status_message = "Response header too large";
            response.effective_url = req_url.to_string();
            transport_failed = true;
            client_.disconnect();
            return response;
        }
    }

    http_client_response meta;
    size_t body_offset = 0;
    if (!parse_response_head(head.view(), meta, request.host, request.path, body_offset)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Receive/Parse failed";
        response.effective_url = req_url.to_string();
        transport_failed = true;
        client_.disconnect();
        return response;
    }

    string pending = head.view(body_offset);
    head.clear();

    auto status_code = static_cast<uint16_t>(meta.status);
    while (status_code >= 100 && status_code < 200 && status_code != 101) {
        string next_head = move(pending);
        size_t next_end = next_head.find(http_split2);
        while (next_end == string::npos) {
            const ssize_t n = receive_chunk(buffer.data(), buffer.size());
            if (n <= 0) {
                transport_failed = n != -1;
                response.stream_completion =
                        n == -1 ? http_stream_completion::cancelled
                                : (timed_out ? http_stream_completion::timed_out : http_stream_completion::failed);
                response.effective_url = req_url.to_string();
                client_.disconnect();
                return response;
            }
            next_head.append(buffer.data(), static_cast<size_t>(n));
            next_end = next_head.find(http_split2);
        }
        http_client_response next_meta;
        size_t next_body_offset = 0;
        if (!parse_response_head(next_head.view(), next_meta, request.host, request.path, next_body_offset)) {
            transport_failed = true;
            client_.disconnect();
            return response;
        }
        pending = next_head.view(next_body_offset);
        meta = move(next_meta);
        status_code = static_cast<uint16_t>(meta.status);
    }

    suppress_observer = config_.follow_redirects && redirect_count < config_.max_redirects &&
                        is_followable_redirect(meta.status) &&
                        build_redirect_request(request, meta, url(req_url), allow_cross_origin_redirect()).has_value();
    const auto close_on_exception = [this] { client_.disconnect(); };
    scope_fail<decltype(close_on_exception)> cleanup(close_on_exception);
    const stream_callback_scope callbacks(*this);
    if (!suppress_observer && observer.on_headers) {
        observer.on_headers(meta);
    }

    bool complete = response_no_body(meta, request.method.is_head());
    bool aborted = aborted_by_caller();
    const bool framed = complete || meta.chunked || meta.has_content_length;
    bool excess_bytes = complete && !pending.empty();

    if (!aborted && !complete && meta.chunked) {
        chunk_decoder decoder;
        decoder.push(pending.view());
        pending.clear();
        string decoded;

        while (true) {
            if (!decoder.decode(decoded, &meta.trailers)) {
                transport_failed = true;
                break;
            }
            if (!decoded.empty()) {
                const bool keep_going = emit(decoded.view());
                decoded.clear();
                if (!keep_going) {
                    aborted = true;
                    break;
                }
            }
            if (decoder.is_done()) {
                complete = true;
                break;
            }
            if (aborted_by_caller()) {
                aborted = true;
                break;
            }
            if (raw_read > max_size) {
                transport_failed = true;
                break;
            }

            const ssize_t n = receive_chunk(buffer.data(), buffer.size());
            if (n < 0) {
                if (n == -1) {
                    aborted = true;
                } else {
                    transport_failed = true;
                }
                break;
            }
            if (n == 0) {
                transport_failed = true;
                break;
            }

            decoder.push(string_view(buffer.data(), static_cast<size_t>(n)));
        }
    } else if (!aborted && !complete && meta.has_content_length) {
        uint64_t remaining = meta.content_length;
        if (remaining == 0) {
            complete = true;
            excess_bytes = !pending.empty();
        }

        while (remaining > 0) {
            if (!pending.empty()) {
                const size_t take = static_cast<size_t>(min<uint64_t>(pending.size(), remaining));
                if (take > 0) {
                    excess_bytes = pending.size() > take;
                    const bool keep_going = emit(pending.view(0, take));
                    remaining -= take;
                    pending.clear();
                    if (!keep_going) {
                        aborted = true;
                        break;
                    }
                } else {
                    pending.clear();
                }
                if (remaining == 0) {
                    complete = true;
                    break;
                }
            }
            if (aborted_by_caller()) {
                aborted = true;
                break;
            }
            if (raw_read > max_size) {
                transport_failed = true;
                break;
            }

            const ssize_t n = receive_chunk(buffer.data(), buffer.size());
            if (n < 0) {
                if (n == -1) {
                    aborted = true;
                } else {
                    transport_failed = true;
                }
                break;
            }
            if (n == 0) {
                transport_failed = true;
                break;
            }

            pending.assign(buffer.data(), static_cast<size_t>(n));
        }
    } else if (!aborted && !complete) {
        // No framing information: the body ends when the peer closes the connection.
        while (true) {
            if (!pending.empty()) {
                const bool keep_going = emit(pending.view());
                pending.clear();
                if (!keep_going) {
                    aborted = true;
                    break;
                }
            }
            if (aborted_by_caller()) {
                aborted = true;
                break;
            }
            if (raw_read > max_size) {
                transport_failed = true;
                break;
            }

            const ssize_t n = receive_chunk(buffer.data(), buffer.size());
            if (n < 0) {
                if (n == -1) {
                    aborted = true;
                } else {
                    transport_failed = true;
                }
                break;
            }
            if (n == 0) {
                complete = true;
                break;
            }

            pending.assign(buffer.data(), static_cast<size_t>(n));
        }
    }

    response = move(meta);
    response.stream_completion =
            aborted ? http_stream_completion::cancelled
                    : (timed_out ? http_stream_completion::timed_out
                                 : (!transport_failed && complete && !excess_bytes ? http_stream_completion::complete
                                                                                   : http_stream_completion::failed));
    if (aborted) {
        failure = attempt_failure::terminal;
    } else if (excess_bytes) {
        failure = attempt_failure::uncertain;
    }
    response.receive_time = time_cast<milliseconds>(steady_clock::now() - receive_start);
    response.total_time = time_cast<milliseconds>(steady_clock::now() - start_time);
    response.effective_url = req_url.to_string();
    response.redirect_count = redirect_count;

    // A stream that was cut short, canceled, or failed mid-body leaves the connection in an unknown state,
    // so it must never go back into the keep-alive pool.
    if (!framed || response.stream_completion != http_stream_completion::complete || !response_keep_alive(response)) {
        client_.disconnect();
    } else {
        last_activity_ = steady_clock::now();
    }

    update_cookies(response.cookies, req_url);

    return response;
}

http_client_response http_client::do_request_stream(const http_client_request& request,
                                                    const http_stream_observer& observer, http_stream_handle* handle,
                                                    const int redirect_count) {
    for (;;) {
        if (stream_budget_.has_deadline && steady_clock::now() >= stream_budget_.deadline) {
            http_client_response response;
            response.status = http_status::internal_server_error;
            response.status_message = "Request deadline exceeded";
            response.error = http_client_error::timeout;
            response.error_message = response.status_message;
            response.stream_completion = http_stream_completion::timed_out;
            response.redirect_count = redirect_count;
            return response;
        }
        // Once an observer has seen the response, a retry would deliver duplicate callbacks.
        bool emitted = false;
        http_stream_observer counting = observer;
        if (observer.on_headers) {
            counting.on_headers = [&observer, &emitted](const http_client_response& response) {
                emitted = true;
                observer.on_headers(response);
            };
        }
        counting.on_data = [&observer, &emitted](const string_view data) {
            emitted = true;
            return observer.on_data ? observer.on_data(data) : true;
        };

        auto failure = attempt_failure::none;
        http_client_response response = stream_once(request, redirect_count, counting, handle, failure);

        const bool cancelled = handle != nullptr && handle->is_aborted();
        if (response.http_version_major == 1 && response.stream_completion == http_stream_completion::complete &&
            !emitted && !cancelled && config_.follow_redirects && redirect_count < config_.max_redirects &&
            is_followable_redirect(response.status)) {
            url origin;
            origin.scheme = request.scheme;
            origin.host = request.host;
            origin.port = request.port;
            origin.path = request.path;
            if (auto follow_up =
                        build_redirect_request(request, response, move(origin), allow_cross_origin_redirect())) {
                return do_request_stream(*follow_up, observer, handle, redirect_count + 1);
            }
        }
        if (stream_budget_.retries_left == 0 || response.redirect_count != redirect_count || emitted || cancelled ||
            response.stream_completion == http_stream_completion::cancelled ||
            !should_retry(request, response, failure)) {
            if (response.error == http_client_error::none) {
                response.error = response.stream_completion == http_stream_completion::timed_out
                                         ? http_client_error::timeout
                                         : (cancelled ? http_client_error::cancelled
                                                      : (response.stream_completion == http_stream_completion::failed
                                                                 ? http_client_error::receive
                                                                 : http_client_error::none));
                response.error_message =
                        response.error_message.empty() ? response.status_message : response.error_message;
            }
            return response;
        }
        --stream_budget_.retries_left;
        ++stream_budget_.retry_index;

        if (client_.is_connected()) {
            client_.disconnect();
        }
        milliseconds delay = retry_backoff(stream_budget_.retry_index, response);
        if (stream_budget_.has_deadline) {
            const auto now = steady_clock::now();
            if (now >= stream_budget_.deadline) {
                return response;
            }
            delay = min(delay, time_cast<milliseconds>(stream_budget_.deadline - now));
        }
        this_thread::sleep_for(delay);
    }
}

http_client_response http_client::request_stream(const http_client_request& req, const http_stream_observer& observer,
                                                 http_stream_handle* handle) {
    if (stream_callback_scope::find(*this) != nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("Cannot reenter the HTTP client from a streaming callback"));
    }
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is already executing a request"));
    }
    if (!observer.on_data) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_stream_observer::on_data is required"));
    }
    if (handle != nullptr) {
        handle->reset();
    }
    stream_budget_ = make_request_budget();
    return do_request_stream(req, observer, handle, 0);
}

future<http_client_response> http_client::request_stream_async(http_client_request req,
                                                               const http_stream_observer& observer,
                                                               http_stream_handle* handle) {
    auto prom = make_shared<promise<http_client_response>>();
    auto result = prom->get_future();
    ctx_->post([this, req = move(req), observer, handle, prom = move(prom)]() mutable {
        try {
            prom->set_value(request_stream(req, observer, handle));
        } catch (...) {
            prom->set_exception(current_exception());
        }
    });
    return result;
}

void http_client::update_cookies(const vector<http_cookie>& resp_cookies, const url& request_url) {
    lock<mutex> guard(cookie_mutex_);
    lock<mutex> lk(mutex_);

    // RFC 6265 §5.1.4: default-path is the directory of the request URI,
    // not the full path (a path such as /a/b would otherwise never match again).
    string default_path = request_url.path.empty() ? string("/") : string(request_url.path);
    const size_t last_slash = default_path.find_last_of('/');
    if (last_slash == string::npos || last_slash == 0) {
        default_path = "/";
    } else {
        default_path = default_path.head(last_slash);
    }

    for (const auto& c: resp_cookies) {
        string domain = c.domain.empty() ? request_url.host : c.domain;
        string path = c.path.empty() ? default_path : c.path;
        if (path.empty() || path.front() != '/') {
            path = "/";
        }
        http_cookie stored = c;
        stored.domain = domain;
        stored.path = path;
        if (stored.host_only) {
            stored.domain = request_url.host;
        }
        string key = stored.name.cookie_name() + "@"_s + domain + path;

        if (stored.is_expired()) {
            cookie_jar_.erase(key);
        } else {
            cookie_jar_[key] = move(stored);
        }
    }
}

string http_client::build_cookie_header(const url& request_url) const {
    lock<mutex> guard(cookie_mutex_);
    string cookie_header;

    for (const auto& pair: cookie_jar_) {
        const auto& c = pair.second;
        if (c.is_expired()) {
            continue;
        }

        // RFC 6265 §5.1.3: a leading dot in Domain is ignored;
        // a non-host-only domain cookie matches the domain itself and all subdomains.
        bool domain_match = false;
        if (request_url.host == c.domain) {
            domain_match = true;
        } else if (!c.host_only && !c.domain.empty()) {
            const string_view domain_without_dot = c.domain.starts_with(".") ? c.domain.view(1) : c.domain.view();
            if (request_url.host.size() > domain_without_dot.size() && request_url.host.ends_with(domain_without_dot) &&
                request_url.host[request_url.host.size() - domain_without_dot.size() - 1] == '.') {
                domain_match = true;
            }
        }

        if (!domain_match) {
            continue;
        }
        if (!request_url.path.starts_with(c.path.view())) {
            continue;
        }
        if (!c.path.ends_with("/") && request_url.path.length() > c.path.length()) {
            if (request_url.path[c.path.length()] != '/') {
                continue;
            }
        }
        if (c.secure && request_url.scheme != "https") {
            continue;
        }

        if (!cookie_header.empty()) {
            cookie_header += "; ";
        }
        cookie_header += c.name.cookie_name() + "="_s + c.value;
    }
    return cookie_header;
}

void http_client::set_cookie(const http_cookie& c, const string& domain, const string& path) {
    lock<mutex> guard(cookie_mutex_);
    lock<mutex> lk(mutex_);
    const string key = c.name.cookie_name() + "@"_s + domain + path;
    cookie_jar_[key] = c;
}

flat_unordered_map<string, http_cookie> http_client::get_cookies() const {
    lock<mutex> guard(cookie_mutex_);
    lock<mutex> lk(mutex_);
    return cookie_jar_;
}

http_client::http_client(reactor& ioc) :
http_client(ioc, config()) {}

http_client::http_client(reactor& ioc, ssl_context ctx) :
http_client(ioc, move(ctx), config()) {}

http_client::http_client(reactor& ioc, config cfg) :
client_(ioc),
ctx_(&ioc),
config_(move(cfg)) {
    persistent_headers_["User-Agent"] = config_.user_agent;
    persistent_headers_["Accept"] = "*/*";

    client_.set_connect_timeout(config_.connect_timeout);
    client_.set_send_timeout(config_.send_timeout);
    client_.set_recv_timeout(config_.receive_timeout);
}

http_client::http_client(reactor& ioc, ssl_context ctx, config cfg) :
client_(ioc, ctx.clone()),
ctx_(&ioc),
config_(move(cfg)),
custom_ssl_context_(move(ctx)) {
    persistent_headers_["User-Agent"] = config_.user_agent;
    persistent_headers_["Accept"] = "*/*";

    client_.set_connect_timeout(config_.connect_timeout);
    client_.set_send_timeout(config_.send_timeout);
    client_.set_recv_timeout(config_.receive_timeout);
    client_.set_verify_peer(config_.verify_ssl);
}

void http_client::set_config(config cfg) {
    close();
    lock<mutex> lk(mutex_);
    config_ = move(cfg);
    client_.set_connect_timeout(config_.connect_timeout);
    client_.set_send_timeout(config_.send_timeout);
    client_.set_recv_timeout(config_.receive_timeout);
}

const http_client::config& http_client::get_config() const noexcept { return config_; }

void http_client::set_preference(const protocol_preference preference) noexcept { config_.preferred = preference; }

http_client::protocol_preference http_client::preference() const noexcept { return config_.preferred; }

const http_client::client_type& http_client::get_client() const noexcept { return client_; }

http_client::client_type& http_client::get_client() noexcept { return client_; }

void http_client::set_default_header(const string& key, string value) {
    lock<mutex> lk(mutex_);
    persistent_headers_[key] = move(value);
}

void http_client::remove_default_header(const string& key) {
    lock<mutex> lk(mutex_);
    persistent_headers_.erase(key);
}

void http_client::set_max_redirects(uint16_t max) { config_.max_redirects = max; }

void http_client::set_follow_redirects(bool follow) { config_.follow_redirects = follow; }

void http_client::set_timeout(milliseconds timeout) {
    config_.connect_timeout = timeout;
    config_.send_timeout = timeout;
    config_.receive_timeout = timeout;
    client_.set_connect_timeout(timeout);
    client_.set_send_timeout(timeout);
    client_.set_recv_timeout(timeout);
}

void http_client::set_proxy(string host, const ports port) {
    if (client_.is_connected()) {
        client_.disconnect();
    }
    proxy_tunnel_active_ = false;
    config_.proxy_host = move(host);
    config_.proxy_port = port;
}

void http_client::set_proxy(string host, const ports port, string username, string password) {
    set_proxy(move(host), port);
    set_proxy_auth(move(username), move(password));
}

void http_client::clear_proxy() {
    if (client_.is_connected()) {
        client_.disconnect();
    }
    proxy_tunnel_active_ = false;
    config_.proxy_host.clear();
    config_.proxy_port = ports::undef;
}

void http_client::set_proxy_auth(string username, string password) {
    config_.proxy_username = move(username);
    config_.proxy_password = move(password);
}

void http_client::clear_proxy_auth() {
    config_.proxy_username.clear();
    config_.proxy_password.clear();
}

void http_client::set_progress_callback(progress_callback_t callback) { progress_callback_ = move(callback); }

void http_client::set_error_callback(error_callback_t callback) { error_callback_ = move(callback); }

void http_client::set_ssl_context(ssl_context ctx) {
    close();
    client_.set_ssl_context(ctx.clone());
    custom_ssl_context_ = move(ctx);
}

void http_client::set_verify_ssl(const bool verify) {
    if (config_.verify_ssl != verify) {
        close();
        config_.verify_ssl = verify;
    }
}

void http_client::clear_cookies() {
    lock<mutex> guard(cookie_mutex_);
    lock<mutex> lk(mutex_);
    cookie_jar_.clear();
}

http_client_response http_client::get(const string& url, const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::GET();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }
    req.headers = headers;

    return request(move(req));
}

http_client_response http_client::post(const string& url, const string& body, const string& content_type,
                                       const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::POST();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;
    req.headers["Content-Type"] = content_type;
    req.body = body;

    return request(move(req));
}

http_client_response http_client::post_json(const string& url_str, const string& json_body,
                                            const flat_unordered_map<string, string>& headers) {
    return post(url_str, json_body, "application/json", headers);
}

http_client_response http_client::post_form(const string& url_str, const flat_unordered_map<string, string>& form_data,
                                            const flat_unordered_map<string, string>& headers) {
    const string body = url::build_query(form_data);
    return post(url_str, body, "application/x-www-form-urlencoded", headers);
}

http_client_response http_client::put(const string& url, const string& body, const string& content_type,
                                      const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::PUT();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;
    req.headers["Content-Type"] = content_type;
    req.body = body;

    return request(move(req));
}

http_client_response http_client::del(const string& url, const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::DELETE();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;

    return request(move(req));
}

http_client_response http_client::head(const string& url, const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::HEAD();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;

    return request(move(req));
}

http_client_response http_client::options(const string& url, const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::OPTIONS();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;

    return request(move(req));
}

http_client_response http_client::patch(const string& url, const string& body, const string& content_type,
                                        const flat_unordered_map<string, string>& headers) {
    auto parsed_url = url::parse(url.view());

    http_client_request req;
    req.host = parsed_url.host;
    req.scheme = parsed_url.scheme;
    req.port = parsed_url.port;
    req.method = http_method::PATCH();
    req.path = parsed_url.path.empty() ? "/" : parsed_url.path;

    if (!parsed_url.query.empty()) {
        req.path += "?" + parsed_url.query;
    }

    req.headers = headers;
    req.headers["Content-Type"] = content_type;
    req.body = body;

    return request(move(req));
}

bool http_client::download_file(const string& url, path output, const bool is_binary) {
    try {
        auto response = get(url);

        if (!response.is_success()) {
            return false;
        }

        file f(move(output), false, file_access::read_write, file_shared::share_read, file_creation::create_force);

        if (!f.is_opened()) {
            return false;
        }

        if (is_binary) {
            if (f.write(response.body.data(), response.body.size()) != response.body.size()) {
                return false;
            }
        } else {
            if (f.write(response.body) != response.body.size()) {
                return false;
            }
        }

        return true;
    } catch (const exception& e) {
        if (error_callback_) {
            error_callback_(e);
        }
        return false;
    }
}

string http_client::build_fast_request(const http_client_request& req) const {
    url origin;
    origin.scheme = req.scheme;
    origin.host = req.host;
    origin.port = req.port;
    origin.path = req.path;
    return build_request_str(req, origin);
}

http_client::raw_response http_client::read_raw_response(const bool head) {
    raw_response result;
    string data;
    const auto limit = config_.max_response_size.bytes();
    vector<char> buffer(config_.buffer_size.bytes());
    uint64_t received = 0;
    const auto read_more = [&]() -> ssize_t {
        const ssize_t n = receive_http1(client_, buffer.data(), buffer.size());
        if (n > 0) {
            if (static_cast<uint64_t>(n) > limit - received) {
                return -1;
            }
            received += static_cast<uint64_t>(n);
            data.append(buffer.data(), static_cast<size_t>(n));
        }
        return n;
    };
    try {
        http_client_response meta;
        size_t body_start = 0;
        for (;;) {
            while (!data.contains(http_split2)) {
                if (read_more() <= 0) {
                    return {};
                }
            }
            meta = http_client_response{};
            if (!parse_response_head(data.view(), meta, "", "", body_start)) {
                return {};
            }
            const auto code = static_cast<uint16_t>(meta.status);
            if (code < 100 || code >= 200 || code == 101) {
                break;
            }
            data.erase(0, body_start);
        }

        bool framed = true;
        if (response_no_body(meta, head)) {
            if (data.size() != body_start) {
                return {};
            }
        } else if (meta.chunked) {
            chunk_decoder decoder;
            size_t fed = body_start;
            for (;;) {
                decoder.push(data.view(fed));
                fed = data.size();
                string discarded;
                if (!decoder.decode(discarded)) {
                    return {};
                }
                if (decoder.is_done()) {
                    break;
                }
                if (read_more() <= 0) {
                    return {};
                }
            }
        } else if (meta.has_content_length) {
            if (meta.content_length > limit - body_start) {
                return {};
            }
            while (data.size() - body_start < meta.content_length) {
                if (read_more() <= 0) {
                    return {};
                }
            }
            if (data.size() - body_start != meta.content_length) {
                return {};
            }
        } else {
            framed = false;
            ssize_t n = 0;
            do {
                n = read_more();
            } while (n > 0);
            if (n < 0) {
                return {};
            }
        }
        result.keep_alive = framed && response_keep_alive(meta);
        result.data = move(data);
        return result;
    } catch (const exception& e) {
        if (error_callback_) {
            error_callback_(e);
        }
        return {};
    }
}

http_client::raw_response http_client::request_raw(const http_client_request& req) {
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is already executing a request"));
    }
    if (!prepare_connection(req)) {
        return raw_response{};
    }

    const string request_str = build_fast_request(req);
    time_point send_start;
    if (!send_request(request_str.view(), send_start)) {
        client_.disconnect();
        return raw_response{};
    }

    auto result = read_raw_response(req.method.is_head());
    last_activity_ = steady_clock::now();
    if (!result.keep_alive) {
        client_.disconnect();
    }
    return result;
}

http_client::raw_response http_client::request_raw(const string& scheme, const string& host, const ports port,
                                                   const string_view raw_request, const bool head) {
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is already executing a request"));
    }
    raw_response result;
    if (!prepare_connection(scheme, host, port)) {
        return result;
    }

    time_point send_start;
    if (!send_request(raw_request, send_start)) {
        client_.disconnect();
        return result;
    }

    result = read_raw_response(head);
    last_activity_ = steady_clock::now();
    if (!result.keep_alive) {
        client_.disconnect();
    }
    return result;
}

http_client_response http_client::request_fast(const http_client_request& req) {
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is already executing a request"));
    }
    http_client_response response;
    if (!prepare_connection(req)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Connection failed";
        response.error = http_client_error::connect;
        response.error_message = response.status_message;
        return response;
    }

    const string request_str = build_fast_request(req);

    time_point send_start;
    if (!send_request(request_str.view(), send_start)) {
        response.status = http_status::internal_server_error;
        response.status_message = "Send failed";
        response.error = http_client_error::send;
        response.error_message = response.status_message;
        client_.disconnect();
        return response;
    }

    time_point receive_start;
    http_client_error read_error = http_client_error::none;
    auto received = read_response(receive_start, req.host, req.path, !req.method.is_head(), read_error);
    if (!received) {
        client_.disconnect();
        response.status = http_status::internal_server_error;
        response.status_message = "Receive/Parse failed";
        response.error = read_error;
        response.error_message = response.status_message;
        return response;
    }

    response = move(*received);
    last_activity_ = steady_clock::now();
    if (!response_keep_alive(response)) {
        client_.disconnect();
    }
    return response;
}

http_client_response http_client::request(http_client_request req) {
    if (stream_callback_scope::find(*this) != nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("Cannot reenter the HTTP client from a streaming callback"));
    }
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is already executing a request"));
    }
    return do_request(move(req), 0);
}

future<http_client_response> http_client::request_async(http_client_request req) {
    auto prom = make_shared<promise<http_client_response>>();
    auto result = prom->get_future();
    ctx_->post([this, req = move(req), prom = move(prom)]() mutable {
        try {
            auto resp = request(move(req));
            prom->set_value(move(resp));
        } catch (...) {
            prom->set_exception(current_exception());
        }
    });
    return result;
}

void http_client::close() {
    if (stream_callback_scope::find(*this) != nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("Cannot close the HTTP client from a streaming callback"));
    }
    unique_lock<mutex> request_guard(request_mutex_, lock_quiet);
    if (!request_guard.owns_lock()) {
        NEFORCE_THROW_EXCEPTION(value_exception("http_client is busy and cannot be closed"));
    }
    h2_client_.reset();
    close_http3_connection();
    client_.disconnect();
    proxy_tunnel_active_ = false;
    proxy_tunnel_host_.clear();
    proxy_tunnel_port_ = ports::undef;
}

bool http_client::is_connected() const noexcept {
    if (const auto* scope = stream_callback_scope::find(*this)) {
        return scope->connected();
    }
    if (client_.is_connected() || (h2_client_ != nullptr && h2_client_->is_connected())) {
        return true;
    }
    lock<mutex> lk(h3_mutex_);
    return h3_connection_ != nullptr && h3_connection_->transport_->connected();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
