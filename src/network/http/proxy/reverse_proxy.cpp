#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/any.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
#include "reverse_proxy_internal.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <WS2tcpip.h>
#else
#    include <netdb.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

struct proxy_tls_lifetime {
    atomic<bool> alive{true};
};

struct proxy_thread_client_slot {
    mutex mutex_;
    weak_ptr<proxy_tls_lifetime> lifetime_;
    string key;
    unique_ptr<http_client> client;
    steady_clock::time_point idle_since;
};

namespace {
    constexpr size_t async_backend_buffer_size = static_cast<size_t>(16UL) * 1024UL;
    constexpr size_t max_backend_header_size = static_cast<size_t>(64UL) * 1024UL;

    NEFORCE_NODISCARD bool ascii_icontains(const string_view haystack, const string_view needle) noexcept {
        if (needle.size() > haystack.size()) {
            return false;
        }
        for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
            bool equal = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                char a = haystack[i + j];
                char b = needle[j];
                if (a >= 'A' && a <= 'Z') {
                    a = static_cast<char>(a + 32);
                }
                if (b >= 'A' && b <= 'Z') {
                    b = static_cast<char>(b + 32);
                }
                if (a != b) {
                    equal = false;
                    break;
                }
            }
            if (equal) {
                return true;
            }
        }
        return false;
    }

    NEFORCE_NODISCARD bool ascii_iequals(const string_view lhs, const string_view rhs) noexcept {
        return lhs.compare_ignore_case(rhs) == 0;
    }

    NEFORCE_NODISCARD bool ascii_istarts_with(const string_view value, const string_view prefix) noexcept {
        return value.size() >= prefix.size() && value.head(prefix.size()).compare_ignore_case(prefix) == 0;
    }

    NEFORCE_NODISCARD bool is_token_char(const char c) noexcept {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            return true;
        }
        switch (c) {
            case '!':
            case '#':
            case '$':
            case '%':
            case '&':
            case '\'':
            case '*':
            case '+':
            case '-':
            case '.':
            case '^':
            case '_':
            case '`':
            case '|':
            case '~':
                return true;
            default:
                return false;
        }
    }

    NEFORCE_NODISCARD bool is_valid_header_name(const string_view name) noexcept {
        if (name.empty()) {
            return false;
        }
        for (const char c: name) {
            if (!is_token_char(c)) {
                return false;
            }
        }
        return true;
    }

    // Rejects VT, CR, LF, NUL and other controls that would break the header block.
    NEFORCE_NODISCARD bool contains_unsafe_value(const string_view value) noexcept {
        for (const char c: value) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte == '\t') {
                continue;
            }
            if (byte < 0x20 || byte == 0x7F) {
                return true;
            }
        }
        return false;
    }

    void remove_header_ci(flat_unordered_map<string, string>& headers, const string_view name) {
        for (auto it = headers.begin(); it != headers.end();) {
            if (it->first.compare_ignore_case(name) == 0) {
                it = headers.erase(it);
            } else {
                ++it;
            }
        }
    }

    NEFORCE_NODISCARD bool has_header_ci(const flat_unordered_map<string, string>& headers, const string_view name) {
        for (const auto& entry: headers) {
            if (entry.first.compare_ignore_case(name) == 0) {
                return true;
            }
        }
        return false;
    }

    NEFORCE_NODISCARD const vector<string>* find_header_ci(const flat_unordered_map<string, vector<string>>& headers,
                                                           const string_view name) {
        for (const auto& entry: headers) {
            if (entry.first.compare_ignore_case(name) == 0) {
                return &entry.second;
            }
        }
        return nullptr;
    }

    void add_header_ci(flat_unordered_map<string, vector<string>>& headers, const string_view name,
                       const string_view value) {
        for (auto& entry: headers) {
            if (entry.first.compare_ignore_case(name) == 0) {
                entry.second.push_back(string(value));
                return;
            }
        }
        headers[string(name)] = vector<string>{string(value)};
    }

    NEFORCE_NODISCARD string join_values(const vector<string>& values, const string_view separator) {
        string result;
        for (const auto& value: values) {
            if (!result.empty()) {
                result += separator;
            }
            result += value;
        }
        return result;
    }

    NEFORCE_NODISCARD string backend_authority(const proxy_backend& backend) {
        string host = backend.host;
        const bool default_port =
                (backend.scheme == "https" && backend.port == 443) || (backend.scheme == "http" && backend.port == 80);
        if (!default_port) {
            host += ":";
            host += to_string(backend.port.value());
        }
        return host;
    }

    NEFORCE_NODISCARD string normalize_origin(const string_view origin) {
        string value(origin.trim());
        while (!value.empty() && value.back() == '/') {
            value.pop_back();
        }
        return value;
    }

    NEFORCE_NODISCARD bool is_rewrite_text_safe(const string_view text) noexcept {
        for (const char c: text) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20 || byte == 0x7F) {
                return false;
            }
        }
        return true;
    }

    // Literal replacement only: no regex, no escaping, no semantic parsing.
    bool replace_all_literal(string& text, const string_view from, const string_view to) {
        if (from.empty() || from == to || !is_rewrite_text_safe(from) || !is_rewrite_text_safe(to)) {
            return false;
        }
        if (text.find(from) == string_view::npos) {
            return false;
        }
        string result;
        result.reserve(text.size());
        size_t pos = 0;
        for (;;) {
            const size_t hit = text.find(from, pos);
            if (hit == string_view::npos) {
                result.append(text.view(pos));
                break;
            }
            result.append(text.view(pos, hit - pos));
            result.append(to);
            pos = hit + from.size();
        }
        text = move(result);
        return true;
    }

    bool apply_rewrite_rules(string& text, const vector<proxy_rewrite_rule>& rules) {
        bool changed = false;
        for (const auto& rule: rules) {
            if (rule.from.empty()) {
                continue;
            }
            if (replace_all_literal(text, rule.from.view(), rule.to.view())) {
                changed = true;
            }
        }
        return changed;
    }

    NEFORCE_NODISCARD string media_type_of(const string_view content_type) {
        if (content_type.empty()) {
            return {};
        }
        const size_t semicolon = content_type.find(';');
        string media(content_type.head(semicolon == string_view::npos ? content_type.size() : semicolon).trim());
        media.lowercase();
        return media;
    }

    NEFORCE_NODISCARD const vector<string>& default_body_content_types() {
        static const vector<string> types{"text/html",        "text/css",
                                          "application/json", "application/javascript",
                                          "text/javascript",  "application/xhtml+xml",
                                          "application/xml",  "text/xml"};
        return types;
    }

    NEFORCE_NODISCARD bool is_rewritable_content_type(const string_view content_type, const vector<string>& allowed) {
        const string media = media_type_of(content_type);
        if (media.empty()) {
            return false;
        }
        const auto& candidates = allowed.empty() ? default_body_content_types() : allowed;
        for (const auto& candidate: candidates) {
            string normalized(candidate);
            normalized.lowercase();
            if (normalized == media) {
                return true;
            }
        }
        return false;
    }

    NEFORCE_NODISCARD bool contains_nul_byte(const string_view text) noexcept { return text.contains('\0'); }

    NEFORCE_NODISCARD string_view origin_authority(const string_view origin) {
        const size_t scheme_end = origin.find("://");
        string_view rest = origin;
        if (scheme_end != string_view::npos) {
            rest = origin.tail(scheme_end + 3);
        } else if (origin.starts_with("//")) {
            rest = origin.tail(2);
        }
        const size_t end = rest.find_first_of("/?#");
        return end == string_view::npos ? rest : rest.head(end);
    }

    NEFORCE_NODISCARD string rewrite_location_value(const string_view value, const vector<proxy_rewrite_rule>& rules,
                                                    const string_view public_origin, const string_view backend_origin) {
        string result(value);
        static_cast<void>(apply_rewrite_rules(result, rules));
        if (public_origin.empty() || backend_origin.empty()) {
            return result;
        }
        const string_view backend_authority = origin_authority(backend_origin);
        if (backend_authority.empty()) {
            return result;
        }

        const string_view view = result.view();
        const size_t scheme_end = view.find("://");
        if (scheme_end != string_view::npos) {
            const size_t authority_start = scheme_end + 3;
            const size_t authority_end = view.find_first_of("/?#", authority_start);
            const string_view authority = authority_end == string_view::npos
                                                  ? view.tail(authority_start)
                                                  : view.view(authority_start, authority_end - authority_start);
            if (authority.compare_ignore_case(backend_authority) != 0) {
                return result;
            }
            string rewritten(public_origin);
            if (authority_end != string_view::npos) {
                rewritten.append(view.tail(authority_end));
            }
            return rewritten;
        }

        if (view.starts_with("//")) {
            const size_t authority_end = view.find_first_of("/?#", 2);
            const string_view authority =
                    authority_end == string_view::npos ? view.tail(2) : view.view(2, authority_end - 2);
            if (authority.compare_ignore_case(backend_authority) != 0) {
                return result;
            }
            string rewritten(public_origin);
            if (authority_end != string_view::npos) {
                rewritten.append(view.tail(authority_end));
            }
            return rewritten;
        }

        // Relative references are preserved verbatim.
        return result;
    }

    NEFORCE_NODISCARD bool needs_percent_encoding(const char c) noexcept {
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte >= 0x7F) {
            return true;
        }
        switch (c) {
            case '"':
            case '<':
            case '>':
            case '\\':
            case '^':
            case '`':
            case '{':
            case '|':
            case '}':
                return true;
            default:
                return false;
        }
    }

    // Rejects CTLs and encodes octets that may not appear in a request-target.
    // Percent signs are left untouched so the original percent-encoding survives.
    NEFORCE_NODISCARD bool encode_request_target(const string_view value, string& out) {
        out.clear();
        out.reserve(value.size());
        for (const char c: value) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 0x20 || byte == 0x7F) {
                return false;
            }
            if (!needs_percent_encoding(c)) {
                out += c;
                continue;
            }
            out += '%';
            out += hex_char(static_cast<uint8_t>((byte >> 4) & 0x0F), hex_case::upper);
            out += hex_char(static_cast<uint8_t>(byte & 0x0F), hex_case::upper);
        }
        return true;
    }

    void erase_skipped_headers(http_response& response, const vector<string>& skipped) {
        if (skipped.empty()) {
            return;
        }
        for (auto it = response.headers.begin(); it != response.headers.end();) {
            bool drop = false;
            for (const auto& name: skipped) {
                if (it->first.compare_ignore_case(name.view()) == 0) {
                    drop = true;
                    break;
                }
            }
            if (drop) {
                it = response.headers.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& name: skipped) {
            if (name.compare_ignore_case("set-cookie") == 0) {
                response.cookies.clear();
                break;
            }
        }
    }

    NEFORCE_NODISCARD proxy_error classify_error_code(const error_code ec, const proxy_error fallback) noexcept {
        if (ec == make_error_code(errc::timed_out) || ec == make_error_code(errc::stream_timeout)) {
            return proxy_error::timed_out;
        }
        return fallback;
    }

    struct parsed_head {
        http_client_response response;
        size_t head_size{0};
        uint64_t content_length{numeric_traits<uint64_t>::max()};
        bool has_content_length{false};
        bool chunked{false};
        bool keep_alive{false};
    };

    NEFORCE_NODISCARD bool parse_status_line(const string_view status_line, http_client_response& response) {
        if (!status_line.starts_with("HTTP/")) {
            return false;
        }
        const size_t first_space = status_line.find(' ');
        if (first_space == string_view::npos) {
            return false;
        }
        const string_view version = status_line.head(first_space);
        if (version.size() != 8 || version[6] != '.') {
            return false;
        }
        const char major = version[5];
        const char minor = version[7];
        if (major < '0' || major > '9' || minor < '0' || minor > '9') {
            return false;
        }
        response.http_version_major = static_cast<uint16_t>(major - '0');
        response.http_version_minor = static_cast<uint16_t>(minor - '0');

        size_t code_start = first_space + 1;
        while (code_start < status_line.size() && status_line[code_start] == ' ') {
            ++code_start;
        }
        if (code_start + 3 > status_line.size()) {
            return false;
        }
        const string_view code_text = status_line.view(code_start, 3);
        for (const char c: code_text) {
            if (c < '0' || c > '9') {
                return false;
            }
        }
        uint16_t code = 0;
        try {
            code = uinteger16::parse(code_text).value();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            return false;
        }
        response.status = http_status_from_code(code);

        const size_t after_code = code_start + 3;
        if (after_code < status_line.size()) {
            if (status_line[after_code] != ' ') {
                return false;
            }
            response.status_message = string(status_line.tail(after_code + 1).trim());
        }
        return true;
    }

    NEFORCE_NODISCARD bool parse_response_head(const string_view head_block, parsed_head& parsed) {
        parsed = parsed_head{};
        const size_t header_end = head_block.find("\r\n\r\n");
        if (header_end == string_view::npos) {
            return false;
        }
        const size_t status_end = head_block.find("\r\n");
        if (status_end == string_view::npos || status_end > header_end) {
            return false;
        }
        if (!parse_status_line(head_block.head(status_end), parsed.response)) {
            return false;
        }

        string connection;
        size_t pos = status_end + 2;
        while (pos < header_end) {
            const size_t line_end = head_block.find("\r\n", pos);
            if (line_end == string_view::npos || line_end > header_end) {
                return false;
            }
            const string_view line = head_block.view(pos, line_end - pos);
            pos = line_end + 2;
            if (line.empty()) {
                continue;
            }
            const size_t colon = line.find(':');
            if (colon == string_view::npos) {
                return false;
            }
            const string_view name = line.head(colon).trim();
            const string_view value = line.tail(colon + 1).trim();
            if (!is_valid_header_name(name)) {
                return false;
            }
            if (ascii_iequals(name, "content-length")) {
                uint64_t length = 0;
                try {
                    length = uinteger64::parse(value).value();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    return false;
                }
                if (parsed.has_content_length && parsed.content_length != length) {
                    return false;
                }
                parsed.content_length = length;
                parsed.has_content_length = true;
            } else if (ascii_iequals(name, "transfer-encoding")) {
                parsed.response.has_transfer_encoding = true;
                if (ascii_icontains(value, "chunked")) {
                    parsed.chunked = true;
                }
            } else if (ascii_iequals(name, "connection")) {
                if (!connection.empty()) {
                    connection += ", ";
                }
                connection += string(value);
            }
            add_header_ci(parsed.response.headers, name, value);
        }

        // RFC 9112 §6.3: a message with both Transfer-Encoding and Content-Length is ambiguous;
        // a proxy must not forward it, it has to be treated as an error.
        if (parsed.chunked && parsed.has_content_length) {
            return false;
        }

        parsed.head_size = header_end + 4;
        parsed.response.chunked = parsed.chunked;
        parsed.response.has_content_length = parsed.has_content_length;
        parsed.response.content_length = parsed.has_content_length ? parsed.content_length : 0;

        const string connection_lower = connection.lowercase();
        if (parsed.response.http_version_major == 1 && parsed.response.http_version_minor == 0) {
            parsed.keep_alive = connection_lower.contains("keep-alive");
        } else {
            parsed.keep_alive = !connection_lower.contains("close");
        }
        return true;
    }

    NEFORCE_NODISCARD bool decode_chunked_body(const string_view chunked, string& decoded, size_t& consumed) {
        decoded.clear();
        size_t pos = 0;
        while (pos < chunked.size()) {
            const size_t line_end = chunked.find("\r\n", pos);
            if (line_end == string_view::npos) {
                return false;
            }
            string_view size_line = chunked.view(pos, line_end - pos).trim();
            const size_t semicolon = size_line.find(';');
            if (semicolon != string_view::npos) {
                size_line = size_line.head(semicolon);
            }
            uint64_t chunk_size = 0;
            try {
                chunk_size = hexadecimal::parse(size_line.trim()).value();
            } catch (...) {
                return false;
            }
            pos = line_end + 2;

            if (chunk_size == 0) {
                if (pos + 2 <= chunked.size() && chunked.view(pos, 2) == "\r\n") {
                    consumed = pos + 2;
                    return true;
                }
                const size_t trailer_end = chunked.find("\r\n\r\n", pos);
                if (trailer_end == string_view::npos) {
                    return false;
                }
                consumed = trailer_end + 4;
                return true;
            }

            if (chunk_size > chunked.size() - pos || pos + chunk_size + 2 > chunked.size()) {
                return false;
            }
            decoded.append(chunked.view(pos, static_cast<size_t>(chunk_size)));
            pos += static_cast<size_t>(chunk_size);
            if (chunked.view(pos, 2) != "\r\n") {
                return false;
            }
            pos += 2;
        }
        return false;
    }

    NEFORCE_NODISCARD bool parse_forward_response(const string_view data, const bool head_request,
                                                  http_client_response& response, bool& keep_alive) {
        size_t offset = 0;
        for (;;) {
            if (offset >= data.size()) {
                return false;
            }
            parsed_head parsed;
            if (!parse_response_head(data.tail(offset), parsed)) {
                return false;
            }
            const size_t total_head_size = offset + parsed.head_size;
            const auto code = static_cast<uint16_t>(parsed.response.status);
            if (code >= 100 && code < 200 && code != 101) {
                // Interim response: anything that follows belongs to the final response.
                offset = total_head_size;
                continue;
            }

            response = move(parsed.response);
            keep_alive = parsed.keep_alive;
            if (head_request || code == 204 || code == 304 || (code >= 100 && code < 200)) {
                return true;
            }
            if (parsed.chunked) {
                string decoded;
                size_t consumed = 0;
                if (!decode_chunked_body(data.tail(total_head_size), decoded, consumed)) {
                    return false;
                }
                response.body = move(decoded);
                return true;
            }
            if (parsed.has_content_length) {
                if (parsed.content_length > data.size() - total_head_size) {
                    return false;
                }
                response.body.assign(data.data() + total_head_size, static_cast<size_t>(parsed.content_length));
                return true;
            }
            response.body.assign(data.data() + total_head_size, data.size() - total_head_size);
            keep_alive = false;
            return true;
        }
    }

    struct async_backend_response {
        http_client_response response; ///< parsed response
        string raw;                    ///< raw header + body
        bool keep_alive{false};
    };

    class async_backend_connection final : public enable_shared_from_this<async_backend_connection> {
    public:
        struct options {
            size_t max_connections{0};
            size_t max_queue{0};
            size_t max_idle{32};
            byte_size max_response_size{64_MB};
            bool verify_ssl{true};
            milliseconds connect_timeout{5000};
            milliseconds receive_timeout{30000};
            milliseconds idle_timeout{60000};
            milliseconds pool_wait_timeout{30000};
        };

        async_backend_connection(reactor& ctx, proxy_backend backend) :
        ctx_(&ctx),
        backend_(move(backend)) {
            read_buffer_.resize(async_backend_buffer_size);
        }

        ~async_backend_connection() { close(); }

        async_backend_connection(const async_backend_connection&) = delete;
        async_backend_connection& operator=(const async_backend_connection&) = delete;

        NEFORCE_NODISCARD bool is_connected() const noexcept { return client_ && client_->is_connected(); }

        void detach_fd() noexcept {
            if (!client_ || !client_->is_connected()) {
                return;
            }
            try {
                ctx_->remove_fd(client_->socket().native_handle());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
        }

        void close() noexcept {
            if (timer_id_ != 0) {
                ctx_->cancel_timer(timer_id_);
                timer_id_ = 0;
            }
            if (cancel_source_) {
                const auto source = move(cancel_source_);
                source->cancel();
            }
            detach_fd();
            if (client_) {
                client_->disconnect();
                client_.reset();
            }
        }

        void connect(const ip_address& endpoint, const options& opts, const shared_ptr<ssl_context>& client_ssl_context,
                     function<void(error_code)> handler) {
#ifdef NEFORCE_STANDARD_20
            opts_ = opts;
            try {
                if (backend_.scheme == "https") {
                    auto ssl = make_unique<ssl_client>(*ctx_);
                    ssl->set_ssl_context(client_ssl_context->share());
                    ssl->set_sni_hostname(backend_.host);
                    ssl->set_verify_peer(opts.verify_ssl);
                    client_ = move(ssl);
                } else {
                    client_ = make_unique<tcp_client>(*ctx_);
                }
                client_->set_connect_timeout(opts.connect_timeout);
                client_->set_recv_timeout(opts.receive_timeout);
            } catch (const exception&) {
                handler(error_code(static_cast<int>(errc::invalid_argument), error_category::system()));
                return;
            }

            auto self = shared_from_this();
            _NEFORCE inner::spawn_callback(ctx_->get_executor(), client_->async_connect(endpoint),
                                           [self, handler = move(handler)](result<void> outcome) mutable {
                                               const error_code ec = outcome ? error_code{} : outcome.error();
                                               if (ec) {
                                                   self->close();
                                                   handler(ec);
                                                   return;
                                               }
                                               try {
                                                   self->client_->socket().set_nonblocking(true);
                                                   // NOLINTNEXTLINE(bugprone-empty-catch)
                                               } catch (const exception&) {
                                               }
                                               handler(error_code{});
                                           });
#else
            static_cast<void>(endpoint);
            static_cast<void>(opts);
            static_cast<void>(client_ssl_context);
            handler(make_error_code(errc::not_supported));
#endif
        }

        void start_request(string data, const bool head,
                           function<void(error_code, shared_ptr<async_backend_response>)> handler) {
            request_ = move(data);
            write_offset_ = 0;
            buffer_.clear();
            callback_ = move(handler);
            head_request_ = head;
            completed_ = false;
            head_parsed_ = false;
            body_start_ = 0;
            content_length_ = 0;
            has_content_length_ = false;
            chunked_ = false;
            body_expected_ = true;
            read_until_close_ = false;
            keep_alive_ = false;
            response_.reset();
            timed_out_ = false;
            cancel_source_ = make_unique<cancellation_source>();
            cancel_slot_ = cancellation_slot(cancel_source_->signal());

            if (!is_connected()) {
                finish(error_code(static_cast<int>(errc::not_connected), error_category::system()), nullptr);
                return;
            }

            if (opts_.receive_timeout.count() > 0) {
                timer_id_ = ctx_->schedule_timer(opts_.receive_timeout,
                                                 [self = shared_from_this()] { self->on_timeout(); });
            }

            write_next();
        }

    private:
        void on_timeout() {
            if (completed_) {
                return;
            }
            timer_id_ = 0;
            timed_out_ = true;
            if (cancel_source_) {
                const auto source = move(cancel_source_);
                source->cancel();
            }
            if (!completed_) {
                finish(make_error_code(errc::timed_out), nullptr);
            }
        }

        void fail(const error_code ec) { finish(ec, nullptr); }

        void finish(error_code ec, shared_ptr<async_backend_response> response) {
            if (completed_) {
                return;
            }
            completed_ = true;
            if (timer_id_ != 0) {
                ctx_->cancel_timer(timer_id_);
                timer_id_ = 0;
            }
            const auto cb = move(callback_);
            callback_ = nullptr;
            if (cb) {
                cb(ec, move(response));
            }
        }

        void write_next() {
#ifdef NEFORCE_STANDARD_20
            if (completed_) {
                return;
            }
            if (write_offset_ >= request_.size()) {
                read_next();
                return;
            }
            auto self = shared_from_this();
            _NEFORCE inner::spawn_callback(
                    ctx_->get_executor(),
                    client_->async_write_some(
                            memory_view<const char>(request_.data() + write_offset_, request_.size() - write_offset_),
                            cancel_slot_),
                    [self](result<size_t> outcome) {
                        const error_code ec = outcome ? error_code{} : outcome.error();
                        const size_t bytes = outcome ? *outcome : 0;
                        if (self->completed_) {
                            return;
                        }
                        if (ec || bytes == 0) {
                            if (self->timed_out_) {
                                self->fail(make_error_code(errc::timed_out));
                                return;
                            }
                            self->fail(ec ? ec
                                          : error_code(static_cast<int>(errc::connection_reset),
                                                       error_category::system()));
                            return;
                        }
                        self->write_offset_ += bytes;
                        if (self->write_offset_ < self->request_.size()) {
                            self->write_next();
                        } else {
                            self->read_next();
                        }
                    });
#else
            fail(make_error_code(errc::not_supported));
#endif
        }

        void read_next() {
#ifdef NEFORCE_STANDARD_20
            if (completed_) {
                return;
            }
            auto self = shared_from_this();
            _NEFORCE inner::spawn_callback(
                    ctx_->get_executor(),
                    client_->async_read_some(memory_view<char>(read_buffer_.data(), read_buffer_.size()), cancel_slot_),
                    [self](result<size_t> outcome) {
                        const error_code ec = outcome ? error_code{} : outcome.error();
                        const size_t bytes = outcome ? *outcome : 0;
                        if (self->completed_) {
                            return;
                        }
                        if (ec) {
                            if (self->timed_out_) {
                                self->fail(make_error_code(errc::timed_out));
                                return;
                            }
                            if (self->read_until_close_ && self->head_parsed_) {
                                self->complete_until_close();
                            } else {
                                self->fail(ec);
                            }
                            return;
                        }
                        if (bytes == 0) {
                            if (self->read_until_close_ && self->head_parsed_) {
                                self->complete_until_close();
                            } else {
                                self->fail(
                                        error_code(static_cast<int>(errc::connection_reset), error_category::system()));
                            }
                            return;
                        }
                        self->buffer_.append(self->read_buffer_.data(), bytes);
                        if (self->buffer_.size() > self->opts_.max_response_size.bytes()) {
                            self->fail(error_code(static_cast<int>(errc::value_too_large), error_category::system()));
                            return;
                        }
                        self->process();
                    });
#else
            fail(make_error_code(errc::not_supported));
#endif
        }

        void process() {
            if (completed_) {
                return;
            }

            if (!head_parsed_) {
                for (;;) {
                    const size_t header_end = buffer_.find("\r\n\r\n");
                    if (header_end == string::npos) {
                        if (buffer_.size() > max_backend_header_size) {
                            fail(error_code(static_cast<int>(errc::value_too_large), error_category::system()));
                            return;
                        }
                        read_next();
                        return;
                    }

                    parsed_head parsed;
                    if (!parse_response_head(buffer_.view(0, header_end + 4), parsed)) {
                        fail(error_code(static_cast<int>(errc::invalid_argument), error_category::system()));
                        return;
                    }

                    const auto code = static_cast<uint16_t>(parsed.response.status);
                    if (code >= 100 && code < 200 && code != 101) {
                        buffer_.erase(0, parsed.head_size);
                        continue;
                    }

                    head_parsed_ = true;
                    body_start_ = parsed.head_size;
                    content_length_ = parsed.content_length;
                    has_content_length_ = parsed.has_content_length;
                    chunked_ = parsed.chunked;
                    keep_alive_ = parsed.keep_alive;
                    response_ = make_shared<http_client_response>(move(parsed.response));

                    if (head_request_ || code == 204 || code == 304 || (code >= 100 && code < 200)) {
                        body_expected_ = false;
                    }
                    if (code == 101) {
                        keep_alive_ = false;
                    }
                    break;
                }
            }

            if (!body_expected_) {
                complete_body(0);
                return;
            }

            if (chunked_) {
                string decoded;
                size_t consumed = 0;
                if (decode_chunked_body(buffer_.view(body_start_), decoded, consumed)) {
                    response_->body = move(decoded);
                    complete_body(consumed);
                    return;
                }
                if (buffer_.size() > opts_.max_response_size.bytes()) {
                    fail(error_code(static_cast<int>(errc::value_too_large), error_category::system()));
                    return;
                }
                read_next();
                return;
            }

            if (has_content_length_) {
                const size_t available = buffer_.size() - body_start_;
                if (available >= content_length_) {
                    response_->body.assign(buffer_.data() + body_start_, static_cast<size_t>(content_length_));
                    complete_body(static_cast<size_t>(content_length_));
                    return;
                }
                read_next();
                return;
            }

            read_until_close_ = true;
            read_next();
        }

        void complete_until_close() {
            keep_alive_ = false;
            const size_t available = buffer_.size() - body_start_;
            if (available > 0) {
                response_->body.assign(buffer_.data() + body_start_, available);
            }
            complete_body(available);
        }

        void complete_body(const size_t body_size) {
            auto result = make_shared<async_backend_response>();
            result->keep_alive = keep_alive_;
            result->response = move(*response_);
            result->raw = buffer_.head(body_start_ + body_size);
            finish(error_code{}, move(result));
        }

        reactor* ctx_;
        proxy_backend backend_;
        unique_ptr<tcp_client_base> client_;
        options opts_;
        string request_;
        size_t write_offset_{0};
        vector<char> read_buffer_;
        string buffer_;
        size_t body_start_{0};
        uint64_t content_length_{0};
        size_t timer_id_{0};
        function<void(error_code, shared_ptr<async_backend_response>)> callback_;
        shared_ptr<http_client_response> response_;
        bool head_request_{false};
        bool head_parsed_{false};
        bool body_expected_{true};
        bool has_content_length_{false};
        bool chunked_{false};
        bool read_until_close_{false};
        bool keep_alive_{false};
        atomic<bool> completed_{false};
        bool timed_out_{false};
        unique_ptr<cancellation_source> cancel_source_;
        cancellation_slot cancel_slot_;
    };

    struct async_idle_entry {
        shared_ptr<async_backend_connection> connection;
        steady_clock::time_point idle_since;
    };

    struct async_pool_waiter {
        function<void(shared_ptr<async_backend_connection>, error_code)> callback;
        size_t timer_id{0};
        bool settled{false};
    };

    struct async_pool_bucket {
        proxy_backend backend;
        async_backend_connection::options options;
        vector<async_idle_entry> idle;
        deque<shared_ptr<async_pool_waiter>> waiters;
        size_t active{0};
        size_t waiting{0};
    };

    shared_ptr<proxy_thread_client_slot>& thread_client_slot() {
        thread_local shared_ptr<proxy_thread_client_slot> slot;
        return slot;
    }
} // namespace


NEFORCE_BEGIN_INNER__

optional<ip_address> resolve_backend_endpoint(const string& host, const ports port) {
    if (const auto numeric = ip_address::parse(host, port)) {
        return numeric;
    }

    ::addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    ::addrinfo* result = nullptr;
    const string service = to_string(port.value());
    if (::getaddrinfo(host.data(), service.data(), &hints, &result) != 0 || result == nullptr) {
        return none;
    }

    optional<ip_address> endpoint;
    optional<ip_address> ipv6_endpoint;
    for (const auto* ai = result; ai != nullptr; ai = ai->ai_next) {
        if (ai->ai_family == AF_INET && ai->ai_addrlen >= sizeof(::sockaddr_in)) {
            ::sockaddr_in addr{};
            memory_copy(&addr, ai->ai_addr, sizeof(addr));
            endpoint = ip_address(addr);
            break;
        }
        if (ai->ai_family == AF_INET6 && ai->ai_addrlen >= sizeof(::sockaddr_in6) && !ipv6_endpoint) {
            ::sockaddr_in6 addr{};
            memory_copy(&addr, ai->ai_addr, sizeof(addr));
            ipv6_endpoint = ip_address(addr);
        }
    }
    ::freeaddrinfo(result);
    return endpoint ? endpoint : ipv6_endpoint;
}

const vector<string>& hop_by_hop_header_names() {
    static const vector<string> names{"Connection",        "Proxy-Connection",  "Keep-Alive", "TE",
                                      "Trailer",           "Transfer-Encoding", "Upgrade",    "Proxy-Authorization",
                                      "Proxy-Authenticate"};
    return names;
}

bool is_hop_by_hop_header(const string_view name) {
    for (const auto& hop: hop_by_hop_header_names()) {
        if (hop.view().compare_ignore_case(name) == 0) {
            return true;
        }
    }
    return false;
}

vector<string> connection_option_tokens(const string_view connection_value) {
    vector<string> tokens;
    size_t pos = 0;
    while (pos <= connection_value.size()) {
        const size_t comma = connection_value.find(',', pos);
        const size_t end = comma == string_view::npos ? connection_value.size() : comma;
        const string_view token = connection_value.view(pos, end - pos).trim();
        if (!token.empty() && is_valid_header_name(token)) {
            bool duplicate = false;
            for (const auto& existing: tokens) {
                if (existing.view().compare_ignore_case(token) == 0) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                tokens.push_back(string(token));
            }
        }
        if (comma == string_view::npos) {
            break;
        }
        pos = comma + 1;
    }
    return tokens;
}

void strip_hop_by_hop_headers(flat_unordered_map<string, string>& headers) {
    vector<string> listed;
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case("connection") == 0 ||
            entry.first.compare_ignore_case("proxy-connection") == 0) {
            for (auto& token: connection_option_tokens(entry.second.view())) {
                listed.push_back(move(token));
            }
        }
    }
    for (const auto& hop: hop_by_hop_header_names()) {
        remove_header_ci(headers, hop.view());
    }
    for (const auto& token: listed) {
        remove_header_ci(headers, token.view());
    }
}

string append_via_value(const string_view existing, const string_view pseudonym, const string_view protocol) {
    string entry = protocol.empty() ? string("1.1") : string(protocol);
    entry += " ";
    entry += pseudonym.empty() ? string("NexusForce") : string(pseudonym);

    const string_view trimmed = existing.trim();
    if (trimmed.empty()) {
        return entry;
    }
    return string(trimmed) + ", " + entry;
}

void append_via_header(flat_unordered_map<string, string>& headers, const string_view pseudonym) {
    for (auto& entry: headers) {
        if (entry.first.compare_ignore_case("via") == 0) {
            entry.second = append_via_value(entry.second.view(), pseudonym);
            return;
        }
    }
    headers[string("Via")] = append_via_value(string_view{}, pseudonym);
}

http_status proxy_error_status(const proxy_error error) noexcept {
    switch (error) {
        case proxy_error::invalid_request:
            return http_status::bad_request;
        case proxy_error::connect_failed:
        case proxy_error::send_failed:
        case proxy_error::receive_failed:
            return http_status::bad_gateway;
        case proxy_error::timed_out:
            return http_status::gateway_timeout;
        case proxy_error::rejected:
        case proxy_error::circuit_open:
            return http_status::service_unavailable;
        case proxy_error::cancelled:
            return http_status::request_timeout;
        case proxy_error::none:
            break;
    }
    return http_status::internal_server_error;
}

string proxy_error_body(const proxy_error error) {
    switch (error) {
        case proxy_error::invalid_request:
            return "Invalid proxy request";
        case proxy_error::connect_failed:
            return "Upstream connection failed";
        case proxy_error::send_failed:
            return "Upstream request failed";
        case proxy_error::receive_failed:
            return "Upstream response failed";
        case proxy_error::timed_out:
            return "Upstream request timed out";
        case proxy_error::rejected:
            return "Upstream concurrency limit reached";
        case proxy_error::circuit_open:
            return "Upstream circuit is open";
        case proxy_error::cancelled:
            return "Proxy request cancelled";
        case proxy_error::none:
            break;
    }
    return "";
}

void set_proxy_error_response(http_response& response, const proxy_error error) {
    if (error == proxy_error::none) {
        return;
    }
    response.status = proxy_error_status(error);
    response.status_message = http_status_message(response.status);
    response.body = proxy_error_body(error);
    response.set_content_type(http_content::PLAIN_TEXT());
}

optional<string> build_origin_form_target(const string_view path, const string_view query) {
    string_view path_part = path;
    string_view query_part = query;

    if (ascii_istarts_with(path_part, "http://") || ascii_istarts_with(path_part, "https://")) {
        const string_view absolute = path_part;
        const size_t scheme_end = absolute.find("://");
        const size_t authority_start = scheme_end + 3;
        const size_t slash = absolute.find('/', authority_start);
        const size_t question = absolute.find('?', authority_start);
        if (slash == string_view::npos && question == string_view::npos) {
            path_part = "/";
        } else if (slash == string_view::npos || (question != string_view::npos && question < slash)) {
            path_part = "/";
            if (query_part.empty() && question != string_view::npos) {
                query_part = absolute.tail(question + 1);
            }
        } else {
            path_part = absolute.tail(slash);
        }
    }

    const size_t path_fragment = path_part.find('#');
    if (path_fragment != string_view::npos) {
        path_part = path_part.head(path_fragment);
    }
    const size_t embedded_query = path_part.find('?');
    if (embedded_query != string_view::npos) {
        if (query_part.empty()) {
            query_part = path_part.tail(embedded_query + 1);
        }
        path_part = path_part.head(embedded_query);
    }
    const size_t query_fragment = query_part.find('#');
    if (query_fragment != string_view::npos) {
        query_part = query_part.head(query_fragment);
    }

    if (path_part == "*") {
        return string("*");
    }
    if (path_part.empty()) {
        path_part = "/";
    }

    string encoded_path;
    if (!encode_request_target(path_part, encoded_path)) {
        return none;
    }
    string target;
    if (!encoded_path.starts_with("/")) {
        target = "/";
        target += encoded_path;
    } else {
        target = move(encoded_path);
    }
    if (!query_part.empty()) {
        string encoded_query;
        if (!encode_request_target(query_part, encoded_query)) {
            return none;
        }
        target += "?";
        target += encoded_query;
    }
    return target;
}

bool has_ambiguous_request_framing(const http_request& request) noexcept {
    try {
        const string_view transfer_encoding = request.header("Transfer-Encoding");
        const string_view content_length = request.header("Content-Length");

        if (!transfer_encoding.empty() && !content_length.empty()) {
            return true;
        }
        if (!transfer_encoding.empty()) {
            string_view last_coding = transfer_encoding;
            const size_t comma = transfer_encoding.rfind(',');
            if (comma != string_view::npos) {
                last_coding = transfer_encoding.tail(comma + 1);
            }
            last_coding = last_coding.trim();
            return !ascii_iequals(last_coding, "chunked");
        }
        if (!content_length.empty()) {
            string_view reference;
            size_t pos = 0;
            while (pos <= content_length.size()) {
                const size_t comma = content_length.find(',', pos);
                const size_t end = comma == string_view::npos ? content_length.size() : comma;
                const string_view item = content_length.view(pos, end - pos).trim();
                if (item.empty()) {
                    return true;
                }
                for (const char c: item) {
                    if (c < '0' || c > '9') {
                        return true;
                    }
                }
                if (reference.empty()) {
                    reference = item;
                } else if (!ascii_iequals(reference, item)) {
                    return true;
                }
                if (comma == string_view::npos) {
                    break;
                }
                pos = comma + 1;
            }
        }
        return false;
    } catch (...) {
        return true;
    }
}

string build_forward_request(const proxy_backend& backend, const http_request& request,
                             const proxy_forward_options& options) {
    const auto target = build_origin_form_target(request.path.view(), request.query.view());
    const string request_target = target ? *target : string("/");

    flat_unordered_map<string, string> headers;
    for (const auto& entry: request.headers) {
        if (!is_valid_header_name(entry.first.view()) || contains_unsafe_value(entry.second.view())) {
            continue;
        }
        headers[entry.first] = entry.second;
    }

    strip_hop_by_hop_headers(headers);
    remove_header_ci(headers, "content-length");
    remove_header_ci(headers, "transfer-encoding");
    remove_header_ci(headers, "expect");
    remove_header_ci(headers, "host");
    remove_header_ci(headers, "x-forwarded-for");
    remove_header_ci(headers, "x-forwarded-proto");
    remove_header_ci(headers, "x-forwarded-host");

    string host_header;
    if (options.passthrough_host_header) {
        host_header = string(request.header("Host"));
    }
    if (host_header.empty()) {
        host_header = backend_authority(backend);
    }
    headers[string("Host")] = move(host_header);

    string forwarded_for;
    if (options.trust_forwarded_headers) {
        forwarded_for = string(request.header("X-Forwarded-For").trim());
    }
    string_view peer = request.remote_address.view();
    if (peer.empty()) {
        peer = request.client_ip();
    }
    if (!peer.empty()) {
        if (!forwarded_for.empty()) {
            forwarded_for += ", ";
        }
        forwarded_for += peer;
    }
    if (!forwarded_for.empty()) {
        headers[string("X-Forwarded-For")] = move(forwarded_for);
    }
    headers[string("X-Forwarded-Proto")] = request.secure_transport ? string("https") : string("http");

    const string_view inbound_host = request.header("Host");
    if (!inbound_host.empty()) {
        headers[string("X-Forwarded-Host")] = string(inbound_host);
    }

    if (!has_header_ci(headers, "cookie") && !request.cookies.empty()) {
        string cookie_header;
        for (const auto& cookie: request.cookies) {
            if (!cookie_header.empty()) {
                cookie_header += "; ";
            }
            cookie_header += cookie.first;
            cookie_header += "=";
            cookie_header += cookie.second;
        }
        if (!cookie_header.empty()) {
            headers[string("Cookie")] = move(cookie_header);
        }
    }

    if (options.header_rewrite) {
        options.header_rewrite(headers);
        // Invariants must survive a user rewrite: no hop-by-hop headers and framing is rebuilt here.
        strip_hop_by_hop_headers(headers);
        remove_header_ci(headers, "content-length");
        remove_header_ci(headers, "transfer-encoding");
        remove_header_ci(headers, "expect");
    }

    append_via_header(headers, options.via_pseudonym.view());

    string result;
    result.reserve(512 + request_target.size() + request.body.size());
    result += request.method.method();
    result += " ";
    result += request_target;
    result += " HTTP/1.1\r\n";
    for (const auto& header: headers) {
        if (!is_valid_header_name(header.first.view()) || contains_unsafe_value(header.second.view())) {
            continue;
        }
        result += header.first;
        result += ": ";
        result += header.second;
        result += "\r\n";
    }
    if (!request.body.empty()) {
        result += "Content-Length: ";
        result += to_string(request.body.size());
        result += "\r\n";
    }
    result += "Connection: keep-alive\r\n\r\n";
    if (!request.body.empty()) {
        result += request.body;
    }
    return result;
}

vector<http_cookie> collect_set_cookies(const vector<string>& values) {
    vector<http_cookie> cookies;
    for (const auto& value: values) {
        if (value.empty()) {
            continue;
        }
        const string_view raw = value.view();
        auto cookie = http_cookie::parse(raw);
        if (cookie.name.cookie_name().empty()) {
            continue;
        }
        // Do not invent attributes that the upstream did not send:
        // http_cookie defaults Path to "/" and SameSite to Strict, which would silently change scope.
        if (!ascii_icontains(raw, "path=")) {
            cookie.path.clear();
        }
        if (!ascii_icontains(raw, "samesite=")) {
            cookie.same_site.clear();
        }
        if (!ascii_icontains(raw, "domain=")) {
            cookie.domain.clear();
            cookie.host_only = true;
        }
        cookies.push_back(move(cookie));
    }
    return cookies;
}

void build_forward_response(http_client_response&& from, http_response& to, const proxy_forward_options& options) {
    to.status = from.status;
    to.status_message = from.status_message.empty() ? http_status_message(from.status) : move(from.status_message);
    to.version = "HTTP/1.1";

    vector<string> connection_options;
    if (const auto* connection = find_header_ci(from.headers, "connection")) {
        for (const auto& value: *connection) {
            for (auto& token: connection_option_tokens(value.view())) {
                connection_options.push_back(move(token));
            }
        }
    }
    if (const auto* connection = find_header_ci(from.headers, "proxy-connection")) {
        for (const auto& value: *connection) {
            for (auto& token: connection_option_tokens(value.view())) {
                connection_options.push_back(move(token));
            }
        }
    }

    vector<http_cookie> cookies;
    string via_value;
    bool has_via = false;
    for (auto& entry: from.headers) {
        const string_view name = entry.first.view();
        if (is_hop_by_hop_header(name) || ascii_iequals(name, "content-length") ||
            ascii_iequals(name, "transfer-encoding") || ascii_iequals(name, "set-cookie")) {
            continue;
        }
        bool listed = false;
        for (const auto& token: connection_options) {
            if (token.view().compare_ignore_case(name) == 0) {
                listed = true;
                break;
            }
        }
        if (listed) {
            continue;
        }
        if (ascii_iequals(name, "via")) {
            has_via = true;
            via_value = join_values(entry.second, ", ");
            continue;
        }
        to.headers[entry.first] = join_values(entry.second, ", ");
    }

    if (const auto* set_cookie = find_header_ci(from.headers, "set-cookie")) {
        cookies = collect_set_cookies(*set_cookie);
    }
    for (auto& cookie: cookies) {
        to.cookies.push_back(move(cookie));
    }

    to.headers[string("Via")] = append_via_value(has_via ? via_value.view() : string_view{},
                                                 options.via_pseudonym.view(), options.via_protocol.view());

    to.chunked_encoding = false;
    to.suppress_content_length = false;
    to.body = move(from.body);

    const auto code = static_cast<uint16_t>(to.status);
    const bool body_allowed = code >= 200 && code != 204 && code != 205 && code != 304;
    if (options.head_request) {
        if (from.has_content_length) {
            to.headers[string("Content-Length")] = to_string(from.content_length);
        }
    } else if (body_allowed) {
        to.headers[string("Content-Length")] = to_string(to.body.size());
    }
}

optional<string> sanitize_raw_response(const string_view raw, const proxy_forward_options& options) {
    size_t offset = 0;
    string status_line;
    vector<string> header_lines;
    vector<string> connection_options;
    string via_value;
    bool has_via = false;
    bool chunked = false;
    bool has_content_length = false;
    uint64_t content_length = 0;
    size_t body_start = 0;
    uint16_t code = 0;

    for (;;) {
        if (offset >= raw.size()) {
            return none;
        }
        const size_t header_end = raw.find("\r\n\r\n", offset);
        if (header_end == string_view::npos) {
            return none;
        }
        const size_t status_end = raw.find("\r\n", offset);
        if (status_end == string_view::npos || status_end > header_end) {
            return none;
        }

        parsed_head parsed;
        if (!parse_response_head(raw.view(offset, header_end + 4 - offset), parsed)) {
            return none;
        }
        code = static_cast<uint16_t>(parsed.response.status);
        chunked = parsed.chunked;
        has_content_length = parsed.has_content_length;
        content_length = parsed.content_length;

        status_line = string(raw.view(offset, status_end - offset));
        header_lines.clear();
        connection_options.clear();
        via_value.clear();
        has_via = false;

        size_t pos = status_end + 2;
        while (pos < header_end) {
            const size_t line_end = raw.find("\r\n", pos);
            if (line_end == string_view::npos || line_end > header_end) {
                return none;
            }
            const string_view line = raw.view(pos, line_end - pos);
            pos = line_end + 2;
            if (line.empty()) {
                continue;
            }
            const size_t colon = line.find(':');
            if (colon == string_view::npos) {
                return none;
            }
            const string_view name = line.head(colon).trim();
            const string_view value = line.tail(colon + 1).trim();
            if (!is_valid_header_name(name)) {
                return none;
            }
            bool skip_header = false;
            for (const auto& skipped: options.skip_response_headers) {
                if (ascii_iequals(name, skipped.view())) {
                    skip_header = true;
                    break;
                }
            }
            if (skip_header) {
                continue;
            }
            if (ascii_iequals(name, "connection") || ascii_iequals(name, "proxy-connection")) {
                for (auto& token: connection_option_tokens(value)) {
                    connection_options.push_back(move(token));
                }
                continue;
            }
            if (ascii_iequals(name, "via")) {
                if (has_via && !via_value.empty()) {
                    via_value += ", ";
                }
                has_via = true;
                via_value += string(value);
                continue;
            }
            header_lines.push_back(string(line));
        }

        body_start = header_end + 4;
        if (code >= 100 && code < 200 && code != 101) {
            offset = body_start;
            continue;
        }
        break;
    }

    vector<string> kept;
    kept.reserve(header_lines.size());
    for (const auto& line: header_lines) {
        const size_t colon = line.find(':');
        const string_view name = line.view(0, colon).trim();
        if (is_hop_by_hop_header(name) || ascii_iequals(name, "content-length") ||
            ascii_iequals(name, "transfer-encoding")) {
            continue;
        }
        bool listed = false;
        for (const auto& token: connection_options) {
            if (token.view().compare_ignore_case(name) == 0) {
                listed = true;
                break;
            }
        }
        if (listed) {
            continue;
        }
        kept.push_back(line);
    }

    string body;
    if (options.head_request) {
        // A HEAD response carries no body even though it advertises the entity length.
        body.clear();
    } else if (chunked) {
        string decoded;
        size_t consumed = 0;
        if (!decode_chunked_body(raw.tail(body_start), decoded, consumed)) {
            return none;
        }
        body = move(decoded);
    } else if (has_content_length) {
        if (content_length > raw.size() - body_start) {
            return none;
        }
        body.assign(raw.data() + body_start, static_cast<size_t>(content_length));
    } else {
        body.assign(raw.data() + body_start, raw.size() - body_start);
    }

    const bool body_allowed = code >= 200 && code != 204 && code != 205 && code != 304;
    const bool write_body = body_allowed && !options.head_request;

    string result;
    result.reserve(raw.size() + 128);
    result += status_line;
    result += "\r\n";
    for (const auto& line: kept) {
        result += line;
        result += "\r\n";
    }
    result += "Via: ";
    result += append_via_value(has_via ? via_value.view() : string_view{}, options.via_pseudonym.view(),
                               options.via_protocol.view());
    result += "\r\n";
    if (options.head_request) {
        if (has_content_length) {
            result += "Content-Length: ";
            result += to_string(content_length);
            result += "\r\n";
        }
    } else if (body_allowed) {
        result += "Content-Length: ";
        result += to_string(body.size());
        result += "\r\n";
    }
    result += "Connection: ";
    result += options.close_after_send ? "close" : "keep-alive";
    result += "\r\n\r\n";
    if (write_body) {
        result += body;
    }
    return result;
}

proxy_error classify_proxy_failure(const milliseconds elapsed, const milliseconds timeout_budget) noexcept {
    if (timeout_budget.count() > 0 && elapsed.count() >= timeout_budget.count()) {
        return proxy_error::timed_out;
    }
    return proxy_error::receive_failed;
}

void apply_response_transform(http_response& response, const proxy_response_transform& transform,
                              const string_view public_origin, const string_view backend_origin) {
    if (!transform.rewrite_location && !transform.rewrite_cookies && !transform.rewrite_body_urls) {
        return;
    }
    const string normalized_public = normalize_origin(public_origin);
    const string normalized_backend = normalize_origin(backend_origin);

    if (transform.rewrite_location) {
        for (auto& header: response.headers) {
            if (header.first.compare_ignore_case("location") != 0) {
                continue;
            }
            header.second = rewrite_location_value(header.second.view(), transform.rewrite_rules,
                                                   normalized_public.view(), normalized_backend.view());
        }
    }

    if (transform.rewrite_cookies) {
        for (auto& cookie: response.cookies) {
            if (transform.cookie_domain.empty()) {
                cookie.domain.clear();
                cookie.host_only = true;
            } else {
                cookie.domain = transform.cookie_domain;
                cookie.host_only = false;
            }
            if (!transform.cookie_path.empty()) {
                cookie.path = transform.cookie_path;
            }
        }
    }

    if (transform.rewrite_body_urls && !response.is_streaming()) {
        const string_view content_encoding = response.header("Content-Encoding");
        const bool compressed = !content_encoding.empty() && !ascii_iequals(content_encoding, "identity");
        const string_view content_type = response.header("Content-Type");
        const bool within_limit = response.body.size() <= transform.max_body_size.bytes();
        if (!compressed && within_limit && is_rewritable_content_type(content_type, transform.allowed_content_types) &&
            !contains_nul_byte(response.body.view())) {
            string rewritten = response.body;
            bool changed = apply_rewrite_rules(rewritten, transform.rewrite_rules);
            if (!normalized_backend.empty() && !normalized_public.empty() &&
                normalized_backend.view().compare_ignore_case(normalized_public.view()) != 0) {
                if (replace_all_literal(rewritten, normalized_backend.view(), normalized_public.view())) {
                    changed = true;
                }
            }
            if (changed) {
                response.body = move(rewritten);
                if (response.allows_body()) {
                    response.headers[string("Content-Length")] = to_string(response.body.size());
                }
                // The rewritten body invalidates entity validators.
                for (auto it = response.headers.begin(); it != response.headers.end();) {
                    if (it->first.compare_ignore_case("etag") == 0 ||
                        it->first.compare_ignore_case("content-md5") == 0) {
                        it = response.headers.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
        }
    }
}

NEFORCE_END_INNER__


proxy_circuit_breaker::proxy_circuit_breaker() = default;

void proxy_circuit_breaker::set_policy(const size_t threshold, const milliseconds cooldown, const size_t probes) {
    lock<mutex> lk(mutex_);
    this->failure_threshold = threshold;
    this->recovery_timeout = cooldown;
    this->half_open_max_requests = probes == 0 ? 1 : probes;
    if (this->failure_threshold == 0 && state_ != circuit_state::closed) {
        state_ = circuit_state::closed;
        failures_ = 0;
        half_open_inflight_ = 0;
    }
}

bool proxy_circuit_breaker::allow_request(const steady_clock::time_point now) {
    lock<mutex> lk(mutex_);
    if (failure_threshold == 0) {
        return true;
    }
    if (state_ == circuit_state::open) {
        const auto elapsed = duration<double, milli>(now - open_since_).count();
        if (recovery_timeout.count() <= 0 || elapsed >= static_cast<double>(recovery_timeout.count())) {
            state_ = circuit_state::half_open;
            half_open_inflight_ = 0;
        } else {
            return false;
        }
    }
    if (state_ == circuit_state::closed) {
        return true;
    }
    const size_t limit = half_open_max_requests == 0 ? 1 : half_open_max_requests;
    if (half_open_inflight_ >= limit) {
        return false;
    }
    ++half_open_inflight_;
    return true;
}

void proxy_circuit_breaker::record_success(const steady_clock::time_point /*now*/) {
    lock<mutex> lk(mutex_);
    state_ = circuit_state::closed;
    failures_ = 0;
    half_open_inflight_ = 0;
}

void proxy_circuit_breaker::record_failure(const steady_clock::time_point now) {
    lock<mutex> lk(mutex_);
    if (failure_threshold == 0) {
        return;
    }
    if (state_ == circuit_state::half_open) {
        state_ = circuit_state::open;
        open_since_ = now;
        half_open_inflight_ = 0;
        return;
    }
    if (failures_ < numeric_traits<size_t>::max()) {
        ++failures_;
    }
    if (failures_ >= failure_threshold) {
        state_ = circuit_state::open;
        open_since_ = now;
        half_open_inflight_ = 0;
    }
}

circuit_state proxy_circuit_breaker::state(const steady_clock::time_point now) const {
    lock<mutex> lk(mutex_);
    if (state_ == circuit_state::open) {
        const auto elapsed = duration<double, milli>(now - open_since_).count();
        if (recovery_timeout.count() <= 0 || elapsed >= static_cast<double>(recovery_timeout.count())) {
            state_ = circuit_state::half_open;
            half_open_inflight_ = 0;
        }
    }
    return state_;
}

void proxy_circuit_breaker::release_probe(const steady_clock::time_point /*now*/) {
    lock<mutex> lk(mutex_);
    if (state_ == circuit_state::half_open && half_open_inflight_ > 0) {
        --half_open_inflight_;
    }
}

void proxy_circuit_breaker::reset() {
    lock<mutex> lk(mutex_);
    state_ = circuit_state::closed;
    failures_ = 0;
    half_open_inflight_ = 0;
    open_since_ = steady_clock::time_point{};
}

size_t proxy_circuit_breaker::consecutive_failures() const {
    lock<mutex> lk(mutex_);
    return failures_;
}

struct reverse_proxy_filter::sync_backend_result {
    string raw;                           ///< unsanitised upstream bytes
    http_client_response parsed;          ///< parsed upstream response
    bool keep_alive{false};               ///< backend connection reusable
    proxy_error error{proxy_error::none}; ///< failure class
};

struct reverse_proxy_filter::reverse_proxy_async_state
: enable_shared_from_this<reverse_proxy_filter::reverse_proxy_async_state> {
    explicit reverse_proxy_async_state(reactor& ctx) :
    ctx_(&ctx) {}

    ~reverse_proxy_async_state() noexcept {
        try {
            close_all();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }
    }

    void acquire(const proxy_backend& backend, const async_backend_connection::options& options,
                 function<void(shared_ptr<async_backend_connection>, error_code)> callback) {
        const string key = backend.scheme + "://" + backend.host + ":" + to_string(backend.port.value());
        shared_ptr<async_backend_connection> reuse;
        vector<shared_ptr<async_backend_connection>> expired;
        bool create = false;
        bool reject = false;
        {
            lock<mutex> lk(mutex_);
            if (stopping_) {
                reject = true;
            } else {
                auto& bucket = buckets_[key];
                bucket.backend = backend;
                bucket.options = options;
                if (options.idle_timeout.count() > 0 && !bucket.idle.empty()) {
                    const auto now = steady_clock::now();
                    size_t kept = 0;
                    for (size_t i = 0; i < bucket.idle.size(); ++i) {
                        const auto idle = duration<double, milli>(now - bucket.idle[i].idle_since).count();
                        if (idle >= static_cast<double>(options.idle_timeout.count())) {
                            if (bucket.idle[i].connection) {
                                expired.push_back(move(bucket.idle[i].connection));
                            }
                            idle_evictions_.fetch_add(1, memory_order_relaxed);
                            if (bucket.active > 0) {
                                --bucket.active;
                            }
                            continue;
                        }
                        if (kept != i) {
                            bucket.idle[kept] = move(bucket.idle[i]);
                        }
                        ++kept;
                    }
                    bucket.idle.resize(kept);
                }
                if (!bucket.idle.empty()) {
                    reuse = move(bucket.idle.back().connection);
                    bucket.idle.pop_back();
                } else if (options.max_connections == 0 || bucket.active < options.max_connections) {
                    ++bucket.active;
                    create = true;
                } else if (options.max_queue > 0 && bucket.waiting >= options.max_queue) {
                    ++queue_rejections_;
                    reject = true;
                } else {
                    ++bucket.waiting;
                    auto waiter = make_shared<async_pool_waiter>();
                    waiter->callback = move(callback);
                    bucket.waiters.push_back(waiter);
                    if (options.pool_wait_timeout.count() > 0) {
                        auto self = shared_from_this();
                        waiter->timer_id =
                                // NOLINTNEXTLINE(bugprone-exception-escape)
                                ctx_->schedule_timer(options.pool_wait_timeout, [self, key, waiter]() noexcept {
                                    self->on_waiter_timeout(key, waiter);
                                });
                    }
                    pool_waits_.fetch_add(1, memory_order_relaxed);
                    return;
                }
            }
        }

        if (reject) {
            callback(nullptr, make_error_code(errc::resource_unavailable_try_again));
            return;
        }
        if (reuse) {
            if (reuse->is_connected()) {
                callback(move(reuse), error_code{});
                return;
            }
            reuse->close();
            create = true;
        }
        if (create) {
            start_connect(key, backend, options, move(callback));
        }
    }

    void release(const string& key, shared_ptr<async_backend_connection> connection, const bool reusable) {
        function<void(shared_ptr<async_backend_connection>, error_code)> waiter;
        size_t waiter_timer = 0;
        shared_ptr<async_backend_connection> evicted;
        bool close_connection = false;
        bool start_new = false;
        proxy_backend backend;
        async_backend_connection::options options;
        {
            lock<mutex> lk(mutex_);
            const auto it = buckets_.find(key);
            if (it == buckets_.end()) {
                close_connection = true;
            } else {
                auto& bucket = it->second;
                backend = bucket.backend;
                options = bucket.options;
                auto take_waiter = [&bucket]() -> shared_ptr<async_pool_waiter> {
                    while (!bucket.waiters.empty()) {
                        auto candidate = bucket.waiters.front();
                        bucket.waiters.pop_front();
                        if (bucket.waiting > 0) {
                            --bucket.waiting;
                        }
                        if (candidate->settled) {
                            continue;
                        }
                        candidate->settled = true;
                        return candidate;
                    }
                    return {};
                };
                if (stopping_) {
                    close_connection = true;
                    if (bucket.active > 0) {
                        --bucket.active;
                    }
                } else if (reusable && connection && connection->is_connected()) {
                    if (auto next_waiter = take_waiter()) {
                        waiter = move(next_waiter->callback);
                        waiter_timer = next_waiter->timer_id;
                    } else if (bucket.options.max_idle == 0) {
                        close_connection = true;
                        if (bucket.active > 0) {
                            --bucket.active;
                        }
                    } else {
                        if (bucket.idle.size() >= bucket.options.max_idle) {
                            evicted = move(bucket.idle.front().connection);
                            bucket.idle.erase(bucket.idle.begin());
                            idle_evictions_.fetch_add(1, memory_order_relaxed);
                            if (bucket.active > 0) {
                                --bucket.active;
                            }
                        }
                        bucket.idle.push_back(async_idle_entry{move(connection), steady_clock::now()});
                    }
                } else {
                    close_connection = true;
                    if (bucket.active > 0) {
                        --bucket.active;
                    }
                    if (auto next_waiter = take_waiter()) {
                        waiter = move(next_waiter->callback);
                        waiter_timer = next_waiter->timer_id;
                        ++bucket.active;
                        start_new = true;
                    }
                }
            }
        }

        if (waiter_timer != 0) {
            ctx_->cancel_timer(waiter_timer);
        }
        if (close_connection && connection) {
            connection->close();
        }
        if (evicted) {
            evicted->close();
        }
        if (waiter) {
            if (!start_new && connection) {
                waiter(move(connection), error_code{});
            } else {
                start_connect(key, backend, options, move(waiter));
            }
        }
    }

    void on_waiter_timeout(const string& key, const shared_ptr<async_pool_waiter>& waiter) noexcept {
        try {
            function<void(shared_ptr<async_backend_connection>, error_code)> callback;
            {
                lock<mutex> lk(mutex_);
                const auto it = buckets_.find(key);
                if (it == buckets_.end() || waiter->settled) {
                    return;
                }
                waiter->settled = true;
                auto& bucket = it->second;
                for (auto wit = bucket.waiters.begin(); wit != bucket.waiters.end(); ++wit) {
                    if (*wit == waiter) {
                        bucket.waiters.erase(wit);
                        if (bucket.waiting > 0) {
                            --bucket.waiting;
                        }
                        break;
                    }
                }
                callback = move(waiter->callback);
            }
            if (callback) {
                callback(nullptr, make_error_code(errc::timed_out));
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Timer callbacks must not let callback or lock exceptions escape into the reactor.
        }
    }

    void close_idle() {
        vector<shared_ptr<async_backend_connection>> idle;
        {
            lock<mutex> lk(mutex_);
            for (auto& entry: buckets_) {
                for (auto& item: entry.second.idle) {
                    if (item.connection) {
                        idle.push_back(move(item.connection));
                    }
                }
                if (entry.second.active >= entry.second.idle.size()) {
                    entry.second.active -= entry.second.idle.size();
                } else {
                    entry.second.active = 0;
                }
                entry.second.idle.clear();
            }
        }
        for (auto& connection: idle) {
            if (connection) {
                connection->close();
            }
        }
    }

    void close_all() {
        vector<shared_ptr<async_backend_connection>> idle;
        vector<shared_ptr<async_pool_waiter>> drained;
        {
            lock<mutex> lk(mutex_);
            stopping_ = true;
            for (auto& entry: buckets_) {
                for (auto& waiter: entry.second.waiters) {
                    if (waiter && !waiter->settled) {
                        waiter->settled = true;
                        drained.push_back(waiter);
                    }
                }
                entry.second.waiters.clear();
                entry.second.waiting = 0;
                for (auto& item: entry.second.idle) {
                    if (item.connection) {
                        idle.push_back(move(item.connection));
                    }
                }
                entry.second.idle.clear();
            }
        }
        for (auto& waiter: drained) {
            if (waiter->timer_id != 0) {
                ctx_->cancel_timer(waiter->timer_id);
            }
        }
        for (auto& waiter: drained) {
            if (waiter->callback) {
                waiter->callback(nullptr, make_error_code(errc::resource_unavailable_try_again));
            }
        }
        for (auto& connection: idle) {
            if (connection) {
                connection->close();
            }
        }
    }

    NEFORCE_NODISCARD shared_ptr<ssl_context> ssl_client_context() {
        lock<mutex> lk(mutex_);
        if (!ssl_context_) {
            ssl_context_ = make_shared<ssl_context>(ssl_method::tls_client);
        }
        return ssl_context_;
    }

    NEFORCE_NODISCARD optional<ip_address> resolve(const proxy_backend& backend) {
        const string key = backend.host + ":" + to_string(backend.port.value());
        {
            lock<mutex> lk(mutex_);
            const auto it = resolved_.find(key);
            if (it != resolved_.end()) {
                return it->second;
            }
        }
        auto endpoint = inner::resolve_backend_endpoint(backend.host, backend.port);
        if (endpoint) {
            lock<mutex> lk(mutex_);
            resolved_[key] = *endpoint;
        }
        return endpoint;
    }

    void start_connect(const string& key, const proxy_backend& backend,
                       const async_backend_connection::options& options,
                       function<void(shared_ptr<async_backend_connection>, error_code)> callback) {
        const auto endpoint = resolve(backend);
        if (!endpoint) {
            on_connect_failure(key, backend, options, move(callback),
                               error_code(static_cast<int>(errc::host_unreachable), error_category::system()));
            return;
        }

        auto connection = make_shared<async_backend_connection>(*ctx_, backend);
        shared_ptr<ssl_context> ssl_ctx;
        if (backend.scheme == "https") {
            try {
                ssl_ctx = ssl_client_context();
            } catch (const exception&) {
                on_connect_failure(key, backend, options, move(callback),
                                   error_code(static_cast<int>(errc::invalid_argument), error_category::system()));
                return;
            }
        }

        auto self = shared_from_this();
        connection->connect(
                *endpoint, options, ssl_ctx,
                // NOLINTNEXTLINE(bugprone-exception-escape)
                [self, key, backend, options, connection, callback = move(callback)](error_code ec) mutable {
                    if (ec) {
                        self->on_connect_failure(key, backend, options, move(callback), ec);
                        return;
                    }
                    self->connections_.fetch_add(1, memory_order_relaxed);
                    callback(move(connection), error_code{});
                });
    }

    NEFORCE_NODISCARD size_t pool_size() {
        vector<shared_ptr<async_backend_connection>> expired;
        size_t total = 0;
        const auto now = steady_clock::now();
        {
            lock<mutex> lk(mutex_);
            for (auto& entry: buckets_) {
                auto& bucket = entry.second;
                if (bucket.options.idle_timeout.count() > 0 && !bucket.idle.empty()) {
                    size_t kept = 0;
                    for (size_t i = 0; i < bucket.idle.size(); ++i) {
                        const auto idle = duration<double, milli>(now - bucket.idle[i].idle_since).count();
                        if (idle >= static_cast<double>(bucket.options.idle_timeout.count())) {
                            if (bucket.idle[i].connection) {
                                expired.push_back(move(bucket.idle[i].connection));
                            }
                            idle_evictions_.fetch_add(1, memory_order_relaxed);
                            if (bucket.active > 0) {
                                --bucket.active;
                            }
                            continue;
                        }
                        if (kept != i) {
                            bucket.idle[kept] = move(bucket.idle[i]);
                        }
                        ++kept;
                    }
                    bucket.idle.resize(kept);
                }
                total += bucket.idle.size();
            }
        }
        for (auto& connection: expired) {
            if (connection) {
                connection->close();
            }
        }
        return total;
    }

    void on_connect_failure(const string& key, const proxy_backend& backend,
                            const async_backend_connection::options& options,
                            function<void(shared_ptr<async_backend_connection>, error_code)> callback,
                            const error_code ec) {
        function<void(shared_ptr<async_backend_connection>, error_code)> waiter;
        size_t waiter_timer = 0;
        {
            lock<mutex> lk(mutex_);
            auto& bucket = buckets_[key];
            while (!bucket.waiters.empty()) {
                auto candidate = bucket.waiters.front();
                bucket.waiters.pop_front();
                if (bucket.waiting > 0) {
                    --bucket.waiting;
                }
                if (candidate->settled) {
                    continue;
                }
                candidate->settled = true;
                waiter = move(candidate->callback);
                waiter_timer = candidate->timer_id;
                break;
            }
            if (!waiter && bucket.active > 0) {
                --bucket.active;
            }
        }
        if (waiter_timer != 0) {
            ctx_->cancel_timer(waiter_timer);
        }
        if (waiter) {
            start_connect(key, backend, options, move(waiter));
        }
        callback(nullptr, ec);
    }

    reactor* ctx_;
    mutex mutex_;
    flat_unordered_map<string, async_pool_bucket> buckets_;
    flat_unordered_map<string, ip_address> resolved_;
    shared_ptr<ssl_context> ssl_context_;
    atomic<uint64_t> requests_{0};
    atomic<uint64_t> connections_{0};
    atomic<uint64_t> errors_{0};
    atomic<uint64_t> pool_waits_{0};
    atomic<uint64_t> queue_rejections_{0};
    atomic<uint64_t> idle_evictions_{0};
    bool stopping_{false};
};


bool reverse_proxy_filter::should_proxy(const string& path) const {
    if (path_prefix_.empty()) {
        return true;
    }
    return path.starts_with(path_prefix_);
}

proxy_backend reverse_proxy_filter::select_backend(const http_request& request) {
    vector<proxy_backend> candidates;
    shared_ptr<load_balancer> health_source;
    {
        lock<mutex> lk(mutex_);
        if (selector_) {
            return selector_(request);
        }
        health_source = health_source_;
        for (const auto& backend: backends_) {
            if (backend.enabled && backend.weight > 0) {
                candidates.push_back(backend);
            }
        }
    }
    if (candidates.empty()) {
        return {};
    }
    if (health_source) {
        vector<proxy_backend> healthy;
        for (const auto& backend: candidates) {
            if (health_source->is_healthy(backend.host, backend.port)) {
                healthy.push_back(backend);
            }
        }
        if (healthy.empty()) {
            return {};
        }
        candidates = move(healthy);
    }

    vector<proxy_backend> healthy;
    for (const auto& backend: candidates) {
        const string key(backend.scheme + "://" + backend.host + ":" + to_string(backend.port.value()));
        shared_ptr<proxy_circuit_breaker> breaker;
        {
            lock<mutex> lk(circuit_mutex_);
            const auto it = circuits_.find(key);
            if (it != circuits_.end()) {
                breaker = it->second;
            }
        }
        if (!breaker || breaker->state() != circuit_state::open) {
            healthy.push_back(backend);
        }
    }
    const auto& pool = healthy.empty() ? candidates : healthy;
    size_t total_weight = 0;
    for (const auto& backend: pool) {
        total_weight += backend.weight;
    }
    if (total_weight == 0) {
        return pool.front();
    }
    size_t pick = 0;
    {
        lock<mutex> lk(mutex_);
        pick = rr_counter_++ % total_weight;
    }
    size_t cumulative = 0;
    for (const auto& backend: pool) {
        cumulative += backend.weight;
        if (pick < cumulative) {
            return backend;
        }
    }
    return pool.back();
}

const string& reverse_proxy_filter::backend_key(const proxy_backend& backend) const {
    thread_local const reverse_proxy_filter* cached_filter = nullptr;
    thread_local string cached_scheme;
    thread_local string cached_host;
    thread_local ports cached_port;
    thread_local string cached_key;
    if (cached_filter != this || cached_scheme != backend.scheme || cached_host != backend.host ||
        cached_port != backend.port) {
        cached_filter = this;
        cached_scheme = backend.scheme;
        cached_host = backend.host;
        cached_port = backend.port;
        cached_key = backend.scheme + "://" + backend.host + ":" + to_string(backend.port.value());
    }
    return cached_key;
}

http_client::config reverse_proxy_filter::backend_client_config() const {
    http_client::config cfg;
    cfg.connect_timeout = connect_timeout;
    cfg.send_timeout = send_timeout;
    cfg.receive_timeout = receive_timeout;
    cfg.follow_redirects = follow_redirects;
    cfg.keep_alive = true;
    cfg.verify_ssl = verify_backend_ssl;
    return cfg;
}

proxy_forward_options reverse_proxy_filter::forward_options(const http_request& request) const {
    proxy_forward_options options;
    options.via_pseudonym = via_pseudonym;
    options.trust_forwarded_headers = trust_forwarded_headers || request.trust_forwarded_headers;
    options.passthrough_host_header = passthrough_host_header;
    options.head_request = request.method.is_head();
    {
        lock<mutex> lk(mutex_);
        options.header_rewrite = header_rewriter_;
        options.skip_response_headers = skip_resp_headers_;
    }
    return options;
}

void reverse_proxy_filter::set_response_transform(proxy_response_transform transform) {
    lock<mutex> lk(mutex_);
    response_transform_ = move(transform);
}

void reverse_proxy_filter::set_cancel_check(cancel_check check) {
    lock<mutex> lk(mutex_);
    cancel_check_ = move(check);
}

void reverse_proxy_filter::set_load_balancer(shared_ptr<load_balancer> balancer) {
    lock<mutex> lk(mutex_);
    health_source_ = move(balancer);
}

const string& reverse_proxy_filter::cancel_token_context_key() {
    static const string key("proxy.cancel_token");
    return key;
}

void reverse_proxy_filter::attach_cancel_token(http_request& request, shared_ptr<proxy_cancel_token> token) {
    request.context[cancel_token_context_key()] = move(token);
}

shared_ptr<proxy_cancel_token> reverse_proxy_filter::request_cancel_token(const http_request& request) {
    const auto it = request.context.find(cancel_token_context_key());
    if (it == request.context.end()) {
        return {};
    }
    const auto* token = any_cast<shared_ptr<proxy_cancel_token>>(&it->second);
    return token != nullptr ? *token : shared_ptr<proxy_cancel_token>{};
}

void reverse_proxy_filter::apply_connect_policy(http_server& server) const {
    server.enable_connect = enable_connect_tunnel;
    server.connect_allowlist = connect_targets;
}

proxy_response_transform reverse_proxy_filter::response_transform_config() const {
    lock<mutex> lk(mutex_);
    return response_transform_;
}

bool reverse_proxy_filter::response_transform_enabled(const proxy_response_transform& transform) noexcept {
    return transform.rewrite_location || transform.rewrite_cookies || transform.rewrite_body_urls;
}

string reverse_proxy_filter::resolve_public_origin(const http_request& request,
                                                   const proxy_response_transform& transform) {
    string configured = normalize_origin(transform.public_origin.view());
    if (!configured.empty()) {
        return configured;
    }
    const string_view host = request.header("Host");
    if (host.empty()) {
        return {};
    }
    string origin = request.secure_transport ? string("https://") : string("http://");
    origin.append(host);
    return origin;
}

string reverse_proxy_filter::resolve_backend_origin(const proxy_backend& backend,
                                                    const proxy_response_transform& transform) {
    if (!transform.backend_origin.empty()) {
        return normalize_origin(transform.backend_origin.view());
    }
    if (backend.host.empty()) {
        return {};
    }
    string origin = backend.scheme == "https" ? string("https://") : string("http://");
    origin.append(backend_authority(backend));
    return origin;
}

bool reverse_proxy_filter::is_connect_target_allowed(const string_view target) const {
    if (target.empty()) {
        return false;
    }
    vector<string> allowed;
    {
        lock<mutex> lk(mutex_);
        allowed = connect_targets;
    }
    if (allowed.empty()) {
        return false;
    }

    const auto parse_authority = [](const string_view value, string_view& host, uint16_t& port,
                                    bool& has_port) -> bool {
        host = value;
        port = 0;
        has_port = false;
        if (value.empty()) {
            return false;
        }
        if (value.starts_with("[")) {
            const size_t close = value.find(']');
            if (close == string_view::npos) {
                return false;
            }
            host = value.view(1, close - 1);
            if (close + 1 < value.size()) {
                if (value[close + 1] != ':') {
                    return false;
                }
                const string_view port_text = value.tail(close + 2);
                if (port_text.empty()) {
                    return false;
                }
                uint64_t parsed = 0;
                try {
                    parsed = uinteger64::parse(port_text).value();
                } catch (...) {
                    return false;
                }
                if (parsed > 65535) {
                    return false;
                }
                port = static_cast<uint16_t>(parsed);
                has_port = true;
            }
            return true;
        }
        const size_t colon = value.rfind(':');
        if (colon != string_view::npos && value.find(':') == colon) {
            host = value.head(colon);
            const string_view port_text = value.tail(colon + 1);
            if (port_text.empty()) {
                return false;
            }
            uint64_t parsed = 0;
            try {
                parsed = uinteger64::parse(port_text).value();
            } catch (...) {
                return false;
            }
            if (parsed > 65535) {
                return false;
            }
            port = static_cast<uint16_t>(parsed);
            has_port = true;
        }
        return !host.empty();
    };

    string_view target_host;
    uint16_t target_port = 0;
    bool target_has_port = false;
    if (!parse_authority(target, target_host, target_port, target_has_port)) {
        return false;
    }
    for (const auto& entry: allowed) {
        string_view allowed_host;
        uint16_t allowed_port = 0;
        bool allowed_has_port = false;
        if (!parse_authority(entry.view(), allowed_host, allowed_port, allowed_has_port)) {
            continue;
        }
        if (target_host.compare_ignore_case(allowed_host) == 0 &&
            (!allowed_has_port || (target_has_port && allowed_port == target_port))) {
            return true;
        }
    }
    return false;
}

bool reverse_proxy_filter::breaker_allows(const string& key) const {
    if (failure_threshold == 0) {
        lock<mutex> lk(circuit_mutex_);
        for (auto& entry: circuits_) {
            entry.second->set_policy(0, recovery_timeout, half_open_max_requests);
        }
        return true;
    }
    shared_ptr<proxy_circuit_breaker> breaker;
    {
        lock<mutex> lk(circuit_mutex_);
        auto it = circuits_.find(key);
        if (it == circuits_.end()) {
            breaker = make_shared<proxy_circuit_breaker>();
            circuits_[key] = breaker;
        } else {
            breaker = it->second;
        }
    }
    breaker->set_policy(failure_threshold, recovery_timeout, half_open_max_requests);
    if (!breaker->allow_request()) {
        circuit_rejection_count_.fetch_add(1, memory_order_relaxed);
        return false;
    }
    return true;
}

void reverse_proxy_filter::breaker_record(const string& key, const bool success) const {
    if (failure_threshold == 0) {
        return;
    }
    shared_ptr<proxy_circuit_breaker> breaker;
    {
        lock<mutex> lk(circuit_mutex_);
        const auto it = circuits_.find(key);
        if (it == circuits_.end()) {
            return;
        }
        breaker = it->second;
    }
    if (success) {
        breaker->record_success();
        return;
    }
    const auto before = breaker->state();
    breaker->record_failure();
    const auto after = breaker->state();
    if (before != circuit_state::open && after == circuit_state::open) {
        circuit_open_count_.fetch_add(1, memory_order_relaxed);
    }
}

void reverse_proxy_filter::breaker_release_probe(const string& key) const {
    if (failure_threshold == 0) {
        return;
    }
    shared_ptr<proxy_circuit_breaker> breaker;
    {
        lock<mutex> lk(circuit_mutex_);
        const auto it = circuits_.find(key);
        if (it == circuits_.end()) {
            return;
        }
        breaker = it->second;
    }
    breaker->release_probe();
}

unique_ptr<http_client> reverse_proxy_filter::acquire_backend_client(const proxy_backend& backend,
                                                                     const cancel_check& cancelled,
                                                                     bool& was_cancelled) {
    was_cancelled = false;
    purge_expired_idle();
    if (stopping_.load(memory_order_relaxed)) {
        return nullptr;
    }
    if (cancelled && cancelled()) {
        was_cancelled = true;
        return nullptr;
    }

    const string& key = backend_key(backend);
    if (enable_thread_local_clients && max_connections_per_backend == 0) {
        auto& slot = thread_client_slot();
        if (!slot) {
            slot = make_shared<proxy_thread_client_slot>();
        }
        unique_ptr<http_client> result;
        {
            lock<mutex> slot_lock(slot->mutex_);
            const auto owner = slot->lifetime_.lock();
            if (!owner || owner != tls_lifetime_) {
                if (slot->client) {
                    slot->client->close();
                    slot->client.reset();
                }
                slot->lifetime_ = tls_lifetime_;
                slot->key.clear();
            }
            const auto now = steady_clock::now();
            const bool expired = idle_timeout.count() > 0 && slot->client != nullptr &&
                                 duration<double, milli>(now - slot->idle_since).count() >=
                                         static_cast<double>(idle_timeout.count());
            if (slot->key == key) {
                if (slot->client && slot->client->is_connected() && !expired) {
                    result = move(slot->client);
                } else {
                    if (slot->client) {
                        slot->client->close();
                        slot->client.reset();
                        if (expired) {
                            idle_eviction_count_.fetch_add(1, memory_order_relaxed);
                        }
                    }
                    result = make_unique<http_client>(*ctx_, backend_client_config());
                    backend_connection_count_.fetch_add(1, memory_order_relaxed);
                }
            } else {
                if (slot->client) {
                    slot->client->close();
                    slot->client.reset();
                }
                slot->key = key;
                result = make_unique<http_client>(*ctx_, backend_client_config());
                backend_connection_count_.fetch_add(1, memory_order_relaxed);
            }
        }
        {
            lock<mutex> lk(tls_mutex_);
            bool found = false;
            for (auto it = tls_slots_.begin(); it != tls_slots_.end();) {
                if (auto existing = it->lock()) {
                    if (existing.get() == slot.get()) {
                        found = true;
                    }
                    ++it;
                } else {
                    it = tls_slots_.erase(it);
                }
            }
            if (!found) {
                tls_slots_.push_back(slot);
            }
        }
        return result;
    }

    for (;;) {
        if (cancelled && cancelled()) {
            was_cancelled = true;
            return nullptr;
        }
        unique_ptr<http_client> client;
        {
            unique_lock<mutex> lk(pool_mutex_);
            auto& state = backend_states_[key];

            if (max_connections_per_backend > 0 && state.active >= max_connections_per_backend) {
                if (max_queue_per_backend > 0 && state.waiting >= max_queue_per_backend) {
                    queue_rejection_count_.fetch_add(1, memory_order_relaxed);
                    return nullptr;
                }
                ++state.waiting;
                const auto wait_begin = steady_clock::now();
                bool admitted = false;
                bool wait_cancelled = false;
                const bool has_deadline = pool_wait_timeout > milliseconds(0);
                const auto deadline = wait_begin + pool_wait_timeout;
                while (!stopping_.load(memory_order_relaxed)) {
                    if (cancelled && cancelled()) {
                        wait_cancelled = true;
                        break;
                    }
                    if (state.active < max_connections_per_backend) {
                        admitted = true;
                        break;
                    }
                    if (has_deadline && steady_clock::now() >= deadline) {
                        break;
                    }
                    auto slice = milliseconds(20);
                    if (has_deadline) {
                        const auto remaining = time_cast<milliseconds>(deadline - steady_clock::now());
                        if (remaining < slice) {
                            slice = remaining;
                        }
                    }
                    if (slice <= milliseconds(0)) {
                        break;
                    }
                    pool_cv_.wait_for(lk, slice);
                }
                --state.waiting;
                if (wait_cancelled) {
                    was_cancelled = true;
                    return nullptr;
                }
                if (!admitted || stopping_.load(memory_order_relaxed)) {
                    queue_rejection_count_.fetch_add(1, memory_order_relaxed);
                    return nullptr;
                }
                pool_wait_count_.fetch_add(1, memory_order_relaxed);
                const auto wait_us =
                        static_cast<uint32_t>(duration<double, micro>(steady_clock::now() - wait_begin).count());
                pool_wait_us_.push_back(wait_us);
            }

            auto& idle = idle_clients_[key];
            if (!idle.empty()) {
                client = move(idle.back().client);
                idle.pop_back();
            }
            ++state.active;
        }

        if (!client) {
            break;
        }
        if (client->is_connected()) {
            return client;
        }
        client->close();
        {
            lock<mutex> lk(pool_mutex_);
            auto& state = backend_states_[key];
            if (state.active > 0) {
                --state.active;
            }
        }
        pool_cv_.notify_one();
    }

    try {
        auto client = make_unique<http_client>(*ctx_, backend_client_config());
        backend_connection_count_.fetch_add(1, memory_order_relaxed);
        return client;
    } catch (...) {
        lock<mutex> lk(pool_mutex_);
        auto& state = backend_states_[key];
        if (state.active > 0) {
            --state.active;
        }
        pool_cv_.notify_one();
        throw;
    }
}

void reverse_proxy_filter::release_backend_client(const proxy_backend& backend, unique_ptr<http_client> client) {
    const string& key = backend_key(backend);
    const bool reusable = client && client->is_connected();
    if (client && !reusable) {
        client->close();
    }

    if (enable_thread_local_clients && max_connections_per_backend == 0) {
        auto& slot = thread_client_slot();
        if (!slot) {
            slot = make_shared<proxy_thread_client_slot>();
        }
        {
            lock<mutex> slot_lock(slot->mutex_);
            const auto owner = slot->lifetime_.lock();
            if (!owner || owner != tls_lifetime_ || slot->key != key) {
                if (slot->client) {
                    slot->client->close();
                    slot->client.reset();
                }
                slot->lifetime_ = tls_lifetime_;
                slot->key = key;
            }
            if (reusable) {
                slot->client = move(client);
                slot->idle_since = steady_clock::now();
            }
        }
        {
            lock<mutex> lk(tls_mutex_);
            bool found = false;
            for (auto it = tls_slots_.begin(); it != tls_slots_.end();) {
                if (auto existing = it->lock()) {
                    if (existing.get() == slot.get()) {
                        found = true;
                    }
                    ++it;
                } else {
                    it = tls_slots_.erase(it);
                }
            }
            if (!found) {
                tls_slots_.push_back(slot);
            }
        }
        if (reusable) {
            ensure_reaper_started();
        }
        return;
    }

    unique_ptr<http_client> evicted;
    {
        lock<mutex> lk(pool_mutex_);
        auto& state = backend_states_[key];
        if (state.active > 0) {
            --state.active;
        }
        if (reusable && max_idle_connections > 0) {
            auto& idle = idle_clients_[key];
            if (idle.size() >= max_idle_connections) {
                evicted = move(idle.front().client);
                for (size_t i = 0; i + 1 < idle.size(); ++i) {
                    idle[i] = move(idle[i + 1]);
                }
                idle.pop_back();
                idle_eviction_count_.fetch_add(1, memory_order_relaxed);
            }
            idle.push_back(idle_client{move(client), steady_clock::now()});
            ensure_reaper_started();
        }
    }
    if (evicted) {
        evicted->close();
    }
    pool_cv_.notify_one();
}

reverse_proxy_filter::sync_backend_result reverse_proxy_filter::forward_sync(const proxy_backend& backend,
                                                                             const http_request& request,
                                                                             const cancel_check& cancelled) {
    // TODO: P2 cancellation is checked around queue/send but not during a blocking send_all; migrate the sync
    // proxy client to non-blocking/poll with the cancel token so a disconnected client frees upstream work promptly.
    sync_backend_result result;

    bool was_cancelled = false;
    auto client = acquire_backend_client(backend, cancelled, was_cancelled);
    if (!client) {
        result.error = was_cancelled ? proxy_error::cancelled : proxy_error::rejected;
        return result;
    }
    if (cancelled && cancelled()) {
        release_backend_client(backend, move(client));
        result.error = proxy_error::cancelled;
        return result;
    }

    string raw_request;
    try {
        raw_request = inner::build_forward_request(backend, request, forward_options(request));
    } catch (const exception&) {
        release_backend_client(backend, move(client));
        result.error = proxy_error::invalid_request;
        return result;
    }

    milliseconds timeout_budget = receive_timeout;
    if (connect_timeout.count() > 0 && (timeout_budget.count() <= 0 || connect_timeout < timeout_budget)) {
        timeout_budget = connect_timeout;
    }

    const auto started = steady_clock::now();
    auto raw = client->request_raw(backend.scheme, backend.host, backend.port, raw_request.view(),
                                   request.method.is_head());
    const auto elapsed_f = duration<double, milli>(steady_clock::now() - started);
    if (cancelled && cancelled()) {
        release_backend_client(backend, move(client));
        result.error = proxy_error::cancelled;
        return result;
    }
    release_backend_client(backend, move(client));

    if (raw.data.empty()) {
        const auto elapsed = milliseconds{static_cast<int64_t>(elapsed_f.count())};
        result.error = inner::classify_proxy_failure(elapsed, timeout_budget);
        return result;
    }

    if (!parse_forward_response(raw.data.view(), request.method.is_head(), result.parsed, result.keep_alive)) {
        result.error = proxy_error::receive_failed;
        return result;
    }
    result.raw = move(raw.data);
    result.error = proxy_error::none;
    return result;
}

void reverse_proxy_filter::copy_response(http_client_response&& from, http_response& to,
                                         const proxy_forward_options& options) {
    inner::build_forward_response(move(from), to, options);
    apply_response_skip_headers(to);
}

void reverse_proxy_filter::apply_response_skip_headers(http_response& response) const {
    vector<string> skipped;
    {
        lock<mutex> lk(mutex_);
        skipped = skip_resp_headers_;
    }
    erase_skipped_headers(response, skipped);
}

bool reverse_proxy_filter::reject_invalid_request(const http_request& request, http_response& response) const {
    if (request.method.is_connect()) {
        return false;
    }
    if (inner::has_ambiguous_request_framing(request)) {
        inner::set_proxy_error_response(response, proxy_error::invalid_request);
        return true;
    }
    if (!inner::build_origin_form_target(request.path.view(), request.query.view())) {
        inner::set_proxy_error_response(response, proxy_error::invalid_request);
        return true;
    }
    return false;
}

bool reverse_proxy_filter::handle_connect(const http_request& request, http_response& response) const {
    // TODO: P2 tunnel count/duration limits are enforced only by http_server, which is outside the proxy filter scope
    if (!request.method.is_connect()) {
        return false;
    }
    if (!request.body.empty()) {
        response.status = http_status::bad_request;
        response.status_message = "Bad Request";
        response.body = "CONNECT request must not carry a body";
        response.set_content_type(http_content::PLAIN_TEXT());
        return true;
    }
    if (!enable_connect_tunnel) {
        response.status = http_status::not_implemented;
        response.status_message = "Not Implemented";
        response.body = "CONNECT tunnelling is disabled";
        response.set_content_type(http_content::PLAIN_TEXT());
        return true;
    }
    if (!is_connect_target_allowed(request.path.view())) {
        response.status = http_status::forbidden;
        response.status_message = "Forbidden";
        response.body = "CONNECT target is not allowed";
        response.set_content_type(http_content::PLAIN_TEXT());
        return true;
    }

    // CONNECT is a transport-level operation; the filter chain has no raw socket ownership.
    // The server performs the relay when enable_connect is set and the authority matches connect_allowlist.
    response.status = http_status::not_implemented;
    response.status_message = "Not Implemented";
    response.body = "CONNECT tunnelling is handled by http_server::enable_connect + connect_allowlist";
    response.set_content_type(http_content::PLAIN_TEXT());
    return true;
}

void reverse_proxy_filter::purge_expired_idle() const {
    if (idle_timeout.count() <= 0) {
        return;
    }
    vector<unique_ptr<http_client>> expired;
    const auto now = steady_clock::now();
    {
        lock<mutex> lk(pool_mutex_);
        for (auto& entry: idle_clients_) {
            auto& idles = entry.second;
            size_t kept = 0;
            for (size_t i = 0; i < idles.size(); ++i) {
                const auto idle = duration<double, milli>(now - idles[i].idle_since).count();
                if (idle >= static_cast<double>(idle_timeout.count())) {
                    if (idles[i].client) {
                        expired.push_back(move(idles[i].client));
                    }
                    idle_eviction_count_.fetch_add(1, memory_order_relaxed);
                    continue;
                }
                if (kept != i) {
                    idles[kept] = move(idles[i]);
                }
                ++kept;
            }
            while (idles.size() > kept) {
                idles.pop_back();
            }
        }
    }
    {
        vector<shared_ptr<proxy_thread_client_slot>> slots;
        {
            lock<mutex> lk(tls_mutex_);
            for (auto it = tls_slots_.begin(); it != tls_slots_.end();) {
                if (auto slot = it->lock()) {
                    slots.push_back(move(slot));
                    ++it;
                } else {
                    it = tls_slots_.erase(it);
                }
            }
        }
        for (auto& slot: slots) {
            lock<mutex> slot_lock(slot->mutex_);
            if (slot->lifetime_.lock() != tls_lifetime_ || !slot->client) {
                continue;
            }
            const auto idle = duration<double, milli>(now - slot->idle_since).count();
            if (idle >= static_cast<double>(idle_timeout.count())) {
                slot->client->close();
                slot->client.reset();
                idle_eviction_count_.fetch_add(1, memory_order_relaxed);
            }
        }
    }
    for (auto& client: expired) {
        if (client) {
            client->close();
        }
    }
}

void reverse_proxy_filter::ensure_reaper_started() {
    if (stopping_.load(memory_order_relaxed)) {
        return;
    }
    lock<mutex> lk(reaper_mutex_);
    if (reaper_started_ || reaper_stop_) {
        return;
    }
    reaper_started_ = true;
    // TODO: P3 share one idle-connection reaper across proxy filter instances (or a global timer wheel); the current
    // lazy 250ms thread costs one extra thread per filter with idle-connection tracking enabled.
    try {
        reaper_thread_ = thread([this] { reaper_loop(); });
    } catch (...) {
        reaper_started_ = false;
    }
}

void reverse_proxy_filter::stop_reaper() {
    {
        lock<mutex> lk(reaper_mutex_);
        reaper_stop_ = true;
    }
    reaper_cv_.notify_all();
    if (reaper_thread_.joinable()) {
        reaper_thread_.join();
    }
}

void reverse_proxy_filter::reaper_loop() {
    for (;;) {
        {
            unique_lock<mutex> lk(reaper_mutex_);
            if (reaper_cv_.wait_for(lk, milliseconds(250), [this] { return reaper_stop_; })) {
                return;
            }
        }
        try {
            purge_expired_idle();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
        shared_ptr<reverse_proxy_async_state> state;
        {
            lock<mutex> lk(async_mutex_);
            state = async_state_;
        }
        if (state) {
            try {
                static_cast<void>(state->pool_size());
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }
    }
}

size_t reverse_proxy_filter::idle_pool_size() const {
    lock<mutex> lk(pool_mutex_);
    size_t total = 0;
    for (const auto& entry: idle_clients_) {
        total += entry.second.size();
    }
    return total;
}

reverse_proxy_filter::stats reverse_proxy_filter::stats_collect() const {
    stats result;
    result.requests = request_count_.load(memory_order_relaxed);
    result.backend_connections = backend_connection_count_.load(memory_order_relaxed);
    result.pool_waits = pool_wait_count_.load(memory_order_relaxed);
    result.queue_rejections = queue_rejection_count_.load(memory_order_relaxed);
    result.direct_requests = direct_request_count_.load(memory_order_relaxed);
    result.circuit_open_rejections = circuit_rejection_count_.load(memory_order_relaxed);
    result.circuit_opens = circuit_open_count_.load(memory_order_relaxed);

    purge_expired_idle();
    const size_t sync_pool_size = idle_pool_size();

    shared_ptr<reverse_proxy_async_state> async_state;
    {
        lock<mutex> lk(async_mutex_);
        async_state = async_state_;
    }
    if (async_state) {
        result.async_requests = async_state->requests_.load(memory_order_relaxed);
        result.async_connections = async_state->connections_.load(memory_order_relaxed);
        result.async_errors = async_state->errors_.load(memory_order_relaxed);
        result.requests += result.async_requests;
        result.backend_connections += result.async_connections;
        result.pool_waits += async_state->pool_waits_.load(memory_order_relaxed);
        result.queue_rejections += async_state->queue_rejections_.load(memory_order_relaxed);
        result.pool_size += async_state->pool_size();
        result.idle_evictions += async_state->idle_evictions_.load(memory_order_relaxed);
    }

    result.idle_evictions += idle_eviction_count_.load(memory_order_relaxed);
    result.pool_size += sync_pool_size;

    lock<mutex> lk(pool_mutex_);
    if (!pool_wait_us_.empty()) {
        vector<uint32_t> sorted = pool_wait_us_;
        sort(sorted.begin(), sorted.end());
        result.pool_wait_p99 = sorted[min<size_t>(sorted.size() - 1, sorted.size() * 99 / 100)];
    }
    return result;
}

void reverse_proxy_filter::close_idle_connections() {
    {
        lock<mutex> lk(pool_mutex_);
        for (auto& entry: idle_clients_) {
            for (auto& idle: entry.second) {
                if (idle.client) {
                    idle.client->close();
                }
            }
        }
        idle_clients_.clear();
        pool_cv_.notify_all();
    }

    shared_ptr<reverse_proxy_async_state> async_state;
    {
        lock<mutex> lk(async_mutex_);
        async_state = async_state_;
    }
    if (async_state) {
        async_state->close_idle();
    }
}

reverse_proxy_filter::reverse_proxy_filter(reactor& ctx) :
ctx_(&ctx),
tls_lifetime_(make_shared<proxy_tls_lifetime>()) {}

reverse_proxy_filter::reverse_proxy_filter(reactor& ctx, string host, ports port, string scheme) :
ctx_(&ctx),
tls_lifetime_(make_shared<proxy_tls_lifetime>()) {
    add_backend({move(host), port, move(scheme)});
}

reverse_proxy_filter::~reverse_proxy_filter() noexcept {
    try {
        stop_reaper();
        stopping_.store(true, memory_order_relaxed);
        if (tls_lifetime_) {
            tls_lifetime_->alive.store(false, memory_order_relaxed);
        }
        vector<shared_ptr<proxy_thread_client_slot>> tls_slots;
        {
            lock<mutex> lk(tls_mutex_);
            for (const auto& weak: tls_slots_) {
                if (auto slot = weak.lock()) {
                    tls_slots.push_back(move(slot));
                }
            }
            tls_slots_.clear();
        }
        for (auto& slot: tls_slots) {
            lock<mutex> lk(slot->mutex_);
            if (slot->lifetime_.lock() == tls_lifetime_) {
                if (slot->client) {
                    slot->client->close();
                    slot->client.reset();
                }
                slot->lifetime_.reset();
                slot->key.clear();
            }
        }
        {
            lock<mutex> lk(pool_mutex_);
            pool_cv_.notify_all();
        }
        shared_ptr<reverse_proxy_async_state> async_state;
        {
            lock<mutex> lk(async_mutex_);
            async_state = async_state_;
        }
        if (async_state) {
            async_state->close_all();
        }
        close_idle_connections();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

void reverse_proxy_filter::add_backend(proxy_backend backend) {
    lock<mutex> lk(mutex_);
    backends_.push_back(move(backend));
}

void reverse_proxy_filter::set_path_prefix(string prefix) {
    lock<mutex> lk(mutex_);
    path_prefix_ = move(prefix);
}

void reverse_proxy_filter::set_backend_selector(backend_selector_callback selector) {
    lock<mutex> lk(mutex_);
    selector_ = move(selector);
}

void reverse_proxy_filter::set_header_rewrite(header_rewrite_callback rewriter) {
    lock<mutex> lk(mutex_);
    header_rewriter_ = move(rewriter);
}

void reverse_proxy_filter::add_skip_response_header(string header) {
    lock<mutex> lk(mutex_);
    skip_resp_headers_.push_back(move(header));
}

shared_ptr<reverse_proxy_filter::reverse_proxy_async_state> reverse_proxy_filter::ensure_async_state() {
    lock<mutex> lk(async_mutex_);
    if (!async_state_) {
        async_state_ = make_shared<reverse_proxy_async_state>(*ctx_);
    }
    return async_state_;
}

void reverse_proxy_filter::pre_filter_async(http_request& request, http_response& response, http_context& /*ctx*/,
                                            async_filter::next_callback next) {
    if (!should_proxy(request.path)) {
        next(true);
        return;
    }

    if (handle_connect(request, response)) {
        next(false);
        return;
    }
    if (reject_invalid_request(request, response)) {
        next(false);
        return;
    }

    cancel_check configured_cancel;
    {
        lock<mutex> lk(mutex_);
        configured_cancel = cancel_check_;
    }
    const auto token = request_cancel_token(request);
    cancel_check cancelled;
    if (token || configured_cancel) {
        cancelled = [token, configured_cancel]() {
            return (token && token->is_cancelled()) || (configured_cancel && configured_cancel());
        };
    }
    if (cancelled && cancelled()) {
        inner::set_proxy_error_response(response, proxy_error::cancelled);
        next(false);
        return;
    }

    if (direct_backend || !enable_async_backend) {
        const bool should_continue = pre_filter(request, response);
        next(should_continue);
        return;
    }

    const auto backend = select_backend(request);
    if (backend.scheme == "https") {
#ifndef NEFORCE_STANDARD_20
        const bool should_continue = pre_filter(request, response);
        next(should_continue);
        return;
#endif
    }
    if (backend.host.empty()) {
        inner::set_proxy_error_response(response, proxy_error::connect_failed);
        next(false);
        return;
    }

    const string key = backend.scheme + "://" + backend.host + ":" + to_string(backend.port.value());
    if (!breaker_allows(key)) {
        inner::set_proxy_error_response(response, proxy_error::circuit_open);
        next(false);
        return;
    }

    const auto transform_config = response_transform_config();
    const bool transform_active = response_transform_enabled(transform_config);
    const string public_origin = transform_active ? resolve_public_origin(request, transform_config) : string{};
    const string backend_origin = transform_active ? resolve_backend_origin(backend, transform_config) : string{};

    const auto options = forward_options(request);
    string request_data;
    try {
        request_data = inner::build_forward_request(backend, request, options);
    } catch (const exception&) {
        breaker_release_probe(key);
        inner::set_proxy_error_response(response, proxy_error::connect_failed);
        next(false);
        return;
    }

    vector<string> skipped_headers;
    {
        lock<mutex> lk(mutex_);
        skipped_headers = skip_resp_headers_;
    }

    const bool raw = raw_response_passthrough && !transform_active;
    const bool head = request.method.is_head();

    async_backend_connection::options connection_options;
    connection_options.max_connections = max_connections_per_backend;
    connection_options.max_queue = max_queue_per_backend;
    connection_options.max_idle = async_max_idle_connections;
    connection_options.max_response_size = async_max_response_size;
    connection_options.verify_ssl = verify_backend_ssl;
    connection_options.connect_timeout = connect_timeout;
    connection_options.receive_timeout = receive_timeout;
    connection_options.idle_timeout = idle_timeout;
    connection_options.pool_wait_timeout = pool_wait_timeout;

    shared_ptr<reverse_proxy_async_state> state;
    try {
        state = ensure_async_state();
    } catch (const exception&) {
        breaker_release_probe(key);
        inner::set_proxy_error_response(response, proxy_error::connect_failed);
        next(false);
        return;
    }

    state->requests_.fetch_add(1, memory_order_relaxed);
    ensure_reaper_started();
    state->acquire(
            backend, connection_options,
            // NOLINTNEXTLINE(bugprone-exception-escape)
            [this, state, key, request_data = move(request_data), raw, head, skipped_headers, options, transform_config,
             transform_active, public_origin, backend_origin, token, &response,
             next = move(next)](shared_ptr<async_backend_connection> connection, error_code ec) mutable {
                if (token && token->is_cancelled()) {
                    if (connection) {
                        state->release(key, connection, connection->is_connected());
                    } else {
                        breaker_release_probe(key);
                    }
                    inner::set_proxy_error_response(response, proxy_error::cancelled);
                    next(false);
                    return;
                }
                if (ec || !connection) {
                    state->errors_.fetch_add(1, memory_order_relaxed);
                    if (ec == make_error_code(errc::resource_unavailable_try_again)) {
                        breaker_release_probe(key);
                        inner::set_proxy_error_response(response, proxy_error::rejected);
                    } else {
                        breaker_record(key, false);
                        inner::set_proxy_error_response(response, classify_error_code(ec, proxy_error::connect_failed));
                    }
                    next(false);
                    return;
                }

                auto connection_holder = connection;
                connection->start_request(
                        move(request_data), head,
                        // NOLINTNEXTLINE(bugprone-exception-escape)
                        [this, state, key, &response, raw, skipped_headers, options, transform_config, transform_active,
                         public_origin, backend_origin, token, next = move(next), connection_holder](
                                error_code error, shared_ptr<async_backend_response> backend_response) mutable {
                            if (token && token->is_cancelled()) {
                                state->release(key, connection_holder, false);
                                breaker_release_probe(key);
                                inner::set_proxy_error_response(response, proxy_error::cancelled);
                                next(false);
                                return;
                            }
                            if (error || !backend_response) {
                                state->errors_.fetch_add(1, memory_order_relaxed);
                                state->release(key, connection_holder, false);
                                breaker_record(key, false);
                                inner::set_proxy_error_response(
                                        response, classify_error_code(error, proxy_error::receive_failed));
                                next(false);
                                return;
                            }

                            if (raw) {
                                auto raw_options = options;
                                raw_options.close_after_send = !backend_response->keep_alive;
                                auto sanitized =
                                        inner::sanitize_raw_response(backend_response->raw.view(), raw_options);
                                if (sanitized) {
                                    response.raw_response = move(*sanitized);
                                    response.close_after_send = raw_options.close_after_send;
                                    breaker_record(key, true);
                                    state->release(key, connection_holder,
                                                   backend_response->keep_alive && connection_holder->is_connected());
                                    next(false);
                                    return;
                                }
                            }

                            inner::build_forward_response(move(backend_response->response), response, options);
                            erase_skipped_headers(response, skipped_headers);
                            if (transform_active) {
                                inner::apply_response_transform(response, transform_config, public_origin.view(),
                                                                backend_origin.view());
                            }
                            response.close_after_send = !backend_response->keep_alive;
                            breaker_record(key, true);
                            state->release(key, connection_holder,
                                           backend_response->keep_alive && connection_holder->is_connected());
                            next(false);
                        });
            });
}

bool reverse_proxy_filter::pre_filter(http_request& request, http_response& response) {
    if (!should_proxy(request.path)) {
        return true;
    }

    if (handle_connect(request, response)) {
        return false;
    }
    if (reject_invalid_request(request, response)) {
        return false;
    }

    cancel_check configured_cancel;
    {
        lock<mutex> lk(mutex_);
        configured_cancel = cancel_check_;
    }
    const auto token = request_cancel_token(request);
    cancel_check cancelled;
    if (token || configured_cancel) {
        cancelled = [token, configured_cancel]() {
            return (token && token->is_cancelled()) || (configured_cancel && configured_cancel());
        };
    }
    if (cancelled && cancelled()) {
        inner::set_proxy_error_response(response, proxy_error::cancelled);
        return false;
    }

    request_count_.fetch_add(1, memory_order_relaxed);

    if (direct_backend) {
        direct_request_count_.fetch_add(1, memory_order_relaxed);
        try {
            direct_backend(request, response);
        } catch (const exception&) {
            inner::set_proxy_error_response(response, proxy_error::connect_failed);
        }
        return false;
    }

    const auto backend = select_backend(request);
    if (backend.host.empty()) {
        inner::set_proxy_error_response(response, proxy_error::connect_failed);
        return false;
    }

    const string circuit_key(backend_key(backend));
    if (!breaker_allows(circuit_key)) {
        inner::set_proxy_error_response(response, proxy_error::circuit_open);
        return false;
    }

    const auto options = forward_options(request);

    sync_backend_result result;
    try {
        result = forward_sync(backend, request, cancelled);
    } catch (const exception&) {
        breaker_record(circuit_key, false);
        inner::set_proxy_error_response(response, proxy_error::connect_failed);
        return false;
    }
    switch (result.error) {
        case proxy_error::none:
            breaker_record(circuit_key, true);
            break;
        case proxy_error::connect_failed:
        case proxy_error::send_failed:
        case proxy_error::receive_failed:
        case proxy_error::timed_out:
            breaker_record(circuit_key, false);
            break;
        default:
            breaker_release_probe(circuit_key);
            break;
    }
    if (result.error != proxy_error::none) {
        inner::set_proxy_error_response(response, result.error);
        return false;
    }

    const auto transform_config = response_transform_config();
    const bool transform_active = response_transform_enabled(transform_config);
    const string public_origin = transform_active ? resolve_public_origin(request, transform_config) : string{};
    const string backend_origin = transform_active ? resolve_backend_origin(backend, transform_config) : string{};

    if (raw_response_passthrough && !transform_active) {
        auto raw_options = options;
        raw_options.close_after_send = !result.keep_alive;
        auto sanitized = inner::sanitize_raw_response(result.raw.view(), raw_options);
        if (sanitized) {
            response.close_after_send = raw_options.close_after_send;
            response.raw_response = move(*sanitized);
            return false;
        }
        // Fall back to the structured path when the raw response cannot be sanitized.
    }

    copy_response(move(result.parsed), response, options);
    if (transform_active) {
        inner::apply_response_transform(response, transform_config, public_origin.view(), backend_origin.view());
    }
    response.close_after_send = !result.keep_alive;
    return false;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
