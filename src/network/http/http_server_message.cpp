#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/core/file/json/json_builder.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/util/url.hpp>
#include "request_normalization.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    void parse_cookies(const string_view cookie_header, http_request& request) {
        if (cookie_header.empty()) {
            return;
        }

        size_t start = 0;
        while (start < cookie_header.length()) {
            const size_t end = cookie_header.find(';', start);
            const size_t pair_end = (end == string::npos) ? cookie_header.length() : end;

            const auto pair = cookie_header.view(start, pair_end - start).trim();
            const size_t eq_pos = pair.find('=');

            if (eq_pos != string::npos) {
                request.set_cookie(pair.head(eq_pos).trim(), pair.tail(eq_pos + 1).trim());
            }

            if (end == string::npos) {
                break;
            }
            start = end + 1;
        }
    }

    bool is_http_version(const string_view version) noexcept {
        if (version.size() != 8 || !version.starts_with("HTTP/")) {
            return false;
        }
        return version[5] >= '0' && version[5] <= '9' && version[6] == '.' && version[7] >= '0' && version[7] <= '9';
    }

    // Validate the raw request-target before decoding.
    // Encoded path separators are rejected rather than turned into routing delimiters
    // (RFC 3986 §2.2, RFC 9110 §4.2.3 leave this to the server; rejecting is the safe choice).
    void validate_raw_path(const string_view raw_path) {
        for (size_t i = 0; i < raw_path.size(); ++i) {
            if (raw_path[i] != '%') {
                if (static_cast<unsigned char>(raw_path[i]) < 0x20 || raw_path[i] == 0x7F) {
                    NEFORCE_THROW_EXCEPTION(http_exception("Invalid control character in request target"));
                }
                continue;
            }
            if (i + 2 >= raw_path.size()) {
                NEFORCE_THROW_EXCEPTION(http_exception("Invalid percent-encoding in request target"));
            }
            const byte_t hi = hexadecimal::xdigit_value(raw_path[i + 1]);
            const byte_t lo = hexadecimal::xdigit_value(raw_path[i + 2]);
            if (hi == hexadecimal::invalid_xdigit || lo == hexadecimal::invalid_xdigit) {
                NEFORCE_THROW_EXCEPTION(http_exception("Invalid percent-encoding in request target"));
            }
            const int decoded = (hi << 4) | lo;
            if (decoded == '/' || decoded == '\\' || decoded == 0) {
                NEFORCE_THROW_EXCEPTION(http_exception("Encoded path separator is not allowed"));
            }
            i += 2;
        }
    }

    void reject_dot_segments(const string_view path) {
        size_t pos = 0;
        while (pos <= path.size()) {
            const size_t slash = path.find('/', pos);
            const size_t end = slash == string_view::npos ? path.size() : slash;
            const string_view segment = path.view(pos, end - pos);
            if (segment == "." || segment == "..") {
                NEFORCE_THROW_EXCEPTION(http_exception("Dot segments are not allowed in request target"));
            }
            if (slash == string_view::npos) {
                break;
            }
            pos = slash + 1;
        }
    }

    void validate_sse_field(const string_view value, const char* name) {
        if (value.find('\r') != string_view::npos || value.find('\n') != string_view::npos) {
            NEFORCE_THROW_EXCEPTION(http_exception(string("SSE ") + name + " field must not contain CR or LF"));
        }
    }

    void append_sse_data_line(string& output, const string_view line) {
        output += "data: ";
        output.append(line.data(), line.size());
        output += '\n';
    }

    bool is_reserved_problem_member(const string_view key) noexcept {
        return key == "type" || key == "title" || key == "status" || key == "detail" || key == "instance" ||
               key == "errors";
    }

    // Build the RFC 9457 document with the library JSON builder so string escaping is never hand-rolled.
    string build_problem_detail_json(const string& type, const string& title, const string& detail,
                                     const string& instance, const http_status status,
                                     const vector<http_problem_field_error>& errors,
                                     const http_problem_extensions& extensions) {
        json_builder builder;
        builder.begin_object();
        builder.key("type").value(type.empty() ? string_view("about:blank") : type.view());
        builder.key("title").value(title.empty() ? http_status_message(status) : title);
        builder.key("status").value(static_cast<int32_t>(static_cast<uint16_t>(status)));
        if (!detail.empty()) {
            builder.key("detail").value(detail);
        }
        if (!instance.empty()) {
            builder.key("instance").value(instance);
        }
        for (const auto& extension: extensions) {
            if (is_reserved_problem_member(extension.first.view())) {
                continue;
            }
            builder.key(extension.first.view()).value(extension.second);
        }
        if (!errors.empty()) {
            builder.key("errors").begin_array();
            for (const auto& error: errors) {
                builder.begin_object();
                builder.key("field").value(error.field);
                builder.key("reason").value(error.reason);
                if (!error.code.empty()) {
                    builder.key("code").value(error.code);
                }
                builder.end_object();
            }
            builder.end_array();
        }
        builder.end_object();
        return builder.build().root().to_string();
    }
    void validate_response_header(const string_view name, const string_view value) {
        if (!http_is_token(name) || !http_is_valid_field_value(value)) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid response header"));
        }
    }
} // namespace


void normalize_request(http_request& request) {
    if (request.path.size() + request.query.size() > 8192) {
        NEFORCE_THROW_EXCEPTION(http_exception("Request target too long", http_status::uri_too_long));
    }
    parse_cookies(request.header_ci("cookie"), request);
    if (request.path != "*" && request.method.method() != "CONNECT") {
        validate_raw_path(request.path.view());
        request.path = url::decode(request.path.view()).value_or(string(request.path.view()));
        for (auto& c: request.path) {
            if (c == '\r' || c == '\n') {
                c = ' ';
            }
        }
        reject_dot_segments(request.path.view());
    }
}

http_session_handle::http_session_handle(http_session* session) noexcept :
session_(session) {}

http_session_handle::http_session_handle(shared_ptr<http_session> session) noexcept :
owner_(move(session)),
session_(owner_.get()) {}

http_session_handle& http_session_handle::operator=(http_session* session) noexcept {
    owner_.reset();
    shared_resolver_ = shared_resolver_t{};
    session_ = session;
    created_ = false;
    return *this;
}

http_session_handle& http_session_handle::operator=(shared_ptr<http_session> session) noexcept {
    set_session(move(session));
    return *this;
}

http_session_handle& http_session_handle::operator=(nullptr_t) noexcept {
    reset();
    return *this;
}

http_session* http_session_handle::get() {
    if (session_ == nullptr && shared_resolver_) {
        owner_ = shared_resolver_();
        session_ = owner_.get();
        // A loaded (non-new) session must not trigger a fresh Set-Cookie.
        created_ = session_ != nullptr && session_->is_new_session();
    }
    if (session_ == nullptr && resolver_) {
        session_ = resolver_();
        created_ = session_ != nullptr;
    }
    return session_;
}

http_session* http_session_handle::materialized() const noexcept { return session_; }

bool http_session_handle::created() const noexcept { return created_; }

void http_session_handle::mark_created() noexcept { created_ = true; }

void http_session_handle::set_resolver(resolver_t resolver) { resolver_ = move(resolver); }

void http_session_handle::set_shared_resolver(shared_resolver_t resolver) { shared_resolver_ = move(resolver); }

void http_session_handle::set_session(shared_ptr<http_session> session) noexcept {
    owner_ = move(session);
    session_ = owner_.get();
    created_ = session_ != nullptr;
    shared_resolver_ = shared_resolver_t{};
    resolver_ = resolver_t{};
}

void http_session_handle::reset() noexcept {
    owner_.reset();
    session_ = nullptr;
    created_ = false;
    resolver_ = resolver_t{};
    shared_resolver_ = shared_resolver_t{};
}

http_session_handle::operator http_session*() { return get(); }

http_session_handle::operator const http_session*() const noexcept { return session_; }

http_session* http_session_handle::operator->() { return get(); }

const http_session* http_session_handle::operator->() const noexcept { return session_; }

http_session& http_session_handle::operator*() { return *get(); }

const http_session& http_session_handle::operator*() const noexcept { return *session_; }

bool http_session_handle::operator==(nullptr_t) const noexcept { return session_ == nullptr; }

bool http_session_handle::operator!=(nullptr_t) const noexcept { return session_ != nullptr; }

http_session_handle::operator bool() const noexcept { return session_ != nullptr; }

string_view http_server_request::parameter(const string& name) const {
    const auto it = parameters.find(name);
    return it != parameters.end() ? it->second.view() : "";
}

void http_server_request::set_parameter(const string& name, string value) { parameters[name] = move(value); }

bool http_server_request::has_parameter(const string& name) const { return parameters.find(name) != parameters.end(); }

bool http_server_request::push(const string_view path, const flat_unordered_map<string, string>& headers) {
    if (!push_callback) {
        return false;
    }
    return push_callback(path, headers);
}

string_view http_server_request::cookie(const string& name) const {
    const auto it = cookies.find(name);
    return it != cookies.end() ? it->second.view() : "";
}

void http_server_request::set_cookie(const string& name, string value) { cookies[name] = move(value); }

bool http_server_request::has_cookie(const string& name) const { return cookies.find(name) != cookies.end(); }

string_view http_server_request::header(const string& name) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            return entry.second.view();
        }
    }
    return "";
}

string_view http_server_request::header_ci(const string_view name) const {
    for (const auto& header: headers) {
        if (header.first.size() != name.size()) {
            continue;
        }
        bool equal = true;
        for (size_t i = 0; i < name.size(); ++i) {
            const auto lhs = header.first[i] >= 'A' && header.first[i] <= 'Z' ? static_cast<char>(header.first[i] + 32)
                                                                              : header.first[i];
            const auto rhs = name[i] >= 'A' && name[i] <= 'Z' ? static_cast<char>(name[i] + 32) : name[i];
            if (lhs != rhs) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return header.second.view();
        }
    }
    return "";
}

void http_server_request::set_header(const string& name, string value) {
    for (auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            entry.second = move(value);
            return;
        }
    }
    headers[name] = move(value);
}

bool http_server_request::has_header(const string& name) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            return true;
        }
    }
    return false;
}

bool http_server_request::has_session() const noexcept {
    const auto* current = session.materialized();
    return current != nullptr && current->is_valid();
}

void http_server_request::set_session_resolver(http_session_handle::resolver_t resolver) {
    session.set_resolver(move(resolver));
}

void http_server_request::set_shared_session_resolver(http_session_handle::shared_resolver_t resolver) {
    session.set_shared_resolver(move(resolver));
}

string_view http_server_request::content_type() const { return header(http_key::Content_Type()); }

bool http_server_request::is_keep_alive() const {
    // RFC 9112 §9.3: Connection is a comma-separated token list and field
    // names are case-insensitive, so substring/full-string checks are wrong.
    const auto conn = header(http_key::Connection());
    if (http_header_list_contains(conn, "close")) {
        return false;
    }
    // HTTP/1.1+ defaults to persistent; HTTP/1.0 requires explicit keep-alive.
    if (!version.starts_with("HTTP/1.0")) {
        return true;
    }
    return http_header_list_contains(conn, "keep-alive");
}

string_view http_server_request::client_ip() const {
    // The forwarding headers are attacker-controlled unless the deployment
    // explicitly declares a trusted reverse proxy (RFC 9110 §7.6).
    if (trust_forwarded_headers) {
        const auto xff = header("X-Forwarded-For");
        if (!xff.empty()) {
            const auto comma = xff.find(',');
            return comma != string::npos ? xff.view(0, comma) : xff;
        }
        const auto xri = header("X-Real-IP");
        if (!xri.empty()) {
            return xri;
        }
    }
    return remote_address.view();
}

string_view http_server_request::user_agent() const { return header("User-Agent"); }

string_view http_server_request::referer() const { return header("Referer"); }

bool http_server_request::is_ajax() const { return header("X-Requested-With") == "XMLHttpRequest"; }

void http_server_request::clear() {
    method = http_method::GET();
    path = "/";
    version = "HTTP/1.1";
    query.clear();
    body.clear();
    headers.clear();
    cookies.clear();
    parameters.clear();
    session = nullptr;
}

http_request http_request::parse(const string_view str) {
    http_request request;

    // RFC 9112 §3: request-line = method SP request-target SP HTTP-version CRLF.
    const size_t line_end = str.find("\r\n");
    if (line_end == string_view::npos) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }
    const string_view request_line = str.head(line_end);
    if (request_line.empty() || request_line.front() == ' ' || request_line.front() == '\t') {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }
    const size_t pos1 = request_line.find(' ');
    if (pos1 == string_view::npos || pos1 == 0) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }
    const size_t pos2 = request_line.find(' ', pos1 + 1);
    if (pos2 == string_view::npos) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }
    if (request_line.find(' ', pos2 + 1) != string_view::npos) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }

    const string_view method = request_line.view(0, pos1);
    const string_view target = request_line.view(pos1 + 1, pos2 - pos1 - 1);
    const string_view version = request_line.tail(pos2 + 1);
    if (!http_is_token(method) || target.empty() || !is_http_version(version)) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid request line"));
    }
    request.method = method;
    request.version = version;

    // RFC 9112 §3.2: four request-target forms.
    if (method.compare_ignore_case("CONNECT") == 0) {
        request.path = target;
    } else if (target == "*") {
        request.path = "*";
    } else if (http_iequals(target.head(min<size_t>(target.size(), 7)), "http://") ||
               http_iequals(target.head(min<size_t>(target.size(), 8)), "https://")) {
        try {
            const url absolute = url::parse(target);
            request.path = absolute.path.empty() ? "/" : absolute.path;
            request.query = absolute.query;
        } catch (...) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid absolute-form request target"));
        }
    } else {
        if (target.front() != '/') {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid origin-form request target"));
        }
        const size_t query_pos = target.find('?');
        if (query_pos != string_view::npos) {
            request.path = string(target.head(query_pos));
            request.query = string(target.tail(query_pos + 1));
        } else {
            request.path = target;
        }
    }

    // Header fields: RFC 9112 §5. Reject obs-fold,
    // whitespace before the colon and invalid field names/values instead of repairing them silently.
    size_t line_pos = line_end + 2;
    size_t body_start = str.size();
    bool header_end_found = false;
    while (line_pos < str.size()) {
        const size_t eol = str.find("\r\n", line_pos);
        if (eol == string_view::npos) {
            NEFORCE_THROW_EXCEPTION(http_exception("Incomplete request header section"));
        }
        const string_view line = str.view(line_pos, eol - line_pos);
        line_pos = eol + 2;
        if (line.empty()) {
            body_start = line_pos;
            header_end_found = true;
            break;
        }
        if (line.front() == ' ' || line.front() == '\t') {
            NEFORCE_THROW_EXCEPTION(http_exception("Obsolete line folding is not allowed"));
        }
        const size_t colon_pos = line.find(':');
        if (colon_pos == string_view::npos || colon_pos == 0) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid header field line"));
        }
        const string_view name = line.head(colon_pos);
        const string_view raw_value = line.tail(colon_pos + 1);
        if (!http_is_token(name)) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid header field name"));
        }
        if (!http_is_valid_field_value(raw_value)) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid header field value"));
        }
        const string_view value = http_trim_ows(raw_value);

        if (request.has_header(string(name))) {
            if (http_iequals(name, http_key::Host().view())) {
                NEFORCE_THROW_EXCEPTION(http_exception("Multiple Host headers"));
            }
            if (http_iequals(name, http_key::Content_Length().view())) {
                try {
                    const auto previous = uinteger64::parse(request.header_ci(name)).value();
                    const auto current = uinteger64::parse(value).value();
                    if (previous != current) {
                        NEFORCE_THROW_EXCEPTION(http_exception("Conflicting Content-Length headers"));
                    }
                } catch (const http_exception&) {
                    throw;
                } catch (...) {
                    NEFORCE_THROW_EXCEPTION(http_exception("Invalid Content-Length header"));
                }
                continue;
            }
            const string combined = string(request.header_ci(name)) +
                                    (http_iequals(name, http_key::Cookie().view()) ? "; " : ", ") + string(value);
            request.set_header(string(name), combined);
        } else {
            request.set_header(string(name), string(value));
        }
    }
    if (!header_end_found) {
        NEFORCE_THROW_EXCEPTION(http_exception("Incomplete request header section"));
    }

    request.body = str.substr(body_start);

    normalize_request(request);

    // RFC 9112 §3.2: HTTP/1.1 requests MUST include exactly one Host field.
    if ((request.version.starts_with("HTTP/1.1")) && (request.header(http_key::Host()).empty())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Missing Host header"));
    }

    return request;
}

string http_request::to_string() const {
    string result;
    result.reserve(512 + body.size());

    string full_path = path;
    if (!query.empty()) {
        full_path += "?" + query;
    }
    result += method.to_string() + " " + full_path + " " + version + "\r\n";

    for (const auto& header: headers) {
        result += header.first + ": " + header.second + "\r\n";
    }

    if (!cookies.empty()) {
        result += "Cookie: ";
        bool first = true;
        for (const auto& cookie: cookies) {
            if (!first) {
                result += "; ";
            }
            result += cookie.first + "=" + cookie.second;
            first = false;
        }
        result += "\r\n";
    }

    if (!body.empty() && !has_header(http_key::Content_Length())) {
        result += http_key::Content_Length() + ": " + _NEFORCE to_string(body.size()) + "\r\n";
    }

    result += "\r\n";
    result += body;
    return result;
}

string http_response::build_header_string() const {
    if (!http_is_valid_field_value(version.view()) || !http_is_valid_field_value(status_message.view())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid response status line"));
    }
    if (!redirect_url.empty() && !http_is_valid_field_value(redirect_url.view())) {
        NEFORCE_THROW_EXCEPTION(http_exception("Invalid redirect URL header value"));
    }

    string result;
    result.reserve(1024);

    if (!redirect_url.empty()) {
        const auto code = static_cast<uint16_t>(status);
        const bool is_redirect = code >= 300 && code < 400;
        const http_status effective_status = is_redirect ? status : http_status::found;
        const string use_status_msg =
                (is_redirect && !status_message.empty()) ? status_message : http_status_message(effective_status);
        result += version + " " + _NEFORCE to_string(static_cast<uint16_t>(effective_status)) + " " + use_status_msg +
                  "\r\n";
        result += "Location: " + redirect_url + "\r\n";
    } else {
        const string use_status_msg = !status_message.empty() ? status_message : http_status_message(status);
        result += version + " " + _NEFORCE to_string(static_cast<uint16_t>(status)) + " " + use_status_msg + "\r\n";
    }

    const bool streaming = static_cast<bool>(stream_body);
    const bool use_chunked = redirect_url.empty() && (chunked_encoding || streaming) && allows_body() &&
                             !version.starts_with("HTTP/1.0") && !has_header(http_key::Transfer_Encoding());
    for (const auto& header: headers) {
        validate_response_header(header.first.view(), header.second.view());
        if ((use_chunked || streaming) && header.first.compare_ignore_case(http_key::Content_Length().view()) == 0) {
            // RFC 9112 §6.1: Transfer-Encoding and Content-Length must not both appear.
            continue;
        }
        result += header.first + ": " + header.second + "\r\n";
    }

    // RFC 9110 §6.6.1: an origin server MUST generate Date unless it has no reliable clock.
    // Forwarded/cached responses keep the upstream value.
    if (!has_header(http_key::Date())) {
        result += http_key::Date();
        result += ": ";
        result += http::http_format_date(datetime::now());
        result += "\r\n";
    }

    for (const auto& cookie: cookies) {
        const auto cs = cookie.to_string();
        if (!http_is_valid_field_value(cs.view())) {
            NEFORCE_THROW_EXCEPTION(http_exception("Invalid Set-Cookie header value"));
        }
        result += "Set-Cookie: ";
        result += cs;
        result += "\r\n";
    }

    if (use_chunked) {
        result += http_key::Transfer_Encoding() + ": chunked\r\n";
    } else if (redirect_url.empty() && !suppress_content_length && !streaming && allows_body() &&
               !has_header(http_key::Content_Length())) {
        result += http_key::Content_Length() + ": " + _NEFORCE to_string(body_view().size()) + "\r\n";
    }

    result += "\r\n";
    return result;
}

http_server_response::http_server_response() {
    headers[http_key::Content_Type()] = http_content::PLAIN_TEXT().to_string() + "; charset=utf-8";
}

string_view http_server_response::header(const string& name) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            return entry.second.view();
        }
    }
    return "";
}

void http_server_response::set_header(const string& name, string value) {
    validate_response_header(name.view(), value.view());
    for (auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            entry.second = move(value);
            return;
        }
    }
    headers[name] = move(value);
}

bool http_server_response::push(const string_view path, const flat_unordered_map<string, string>& headers) {
    if (!push_callback) {
        return false;
    }
    return push_callback(path, headers);
}

bool http_server_response::has_header(const string& name) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(name.view()) == 0) {
            return true;
        }
    }
    return false;
}

bool http_server_response::allows_body() const noexcept {
    const auto code = static_cast<uint16_t>(status);
    return code >= 200 && code != 204 && code != 205 && code != 304;
}

void http_server_response::set_content_type(http_content value) {
    headers[http_key::Content_Type()] = move(value).content();
}

void http_server_response::set_content_type(string value) { headers[http_key::Content_Type()] = move(value); }

void http_server_response::set_problem_detail(const string& type, const string& title, const string& detail,
                                              const string& instance, const http_status status,
                                              const http_problem_extensions& extensions) {
    set_problem_detail(type, title, detail, instance, status, vector<http_problem_field_error>{}, extensions);
}

void http_server_response::set_problem_detail(const string& type, const string& title, const string& detail,
                                              const string& instance, const http_status status,
                                              const vector<http_problem_field_error>& errors,
                                              const http_problem_extensions& extensions) {
    this->status = status;
    status_message = http_status_message(status);
    set_content_type(http_content::PROBLEM_JSON());
    redirect_url.clear();
    chunked_encoding = false;
    suppress_content_length = false;
    stream_body = body_producer{};
    body_ref = memory_view<const char>{};
    body = build_problem_detail_json(type, title, detail, instance, status, errors, extensions);
}

string http_server_response::to_string() const {
    string result = build_header_string();
    if (redirect_url.empty() && allows_body()) {
        if (chunked_encoding || is_streaming()) {
            // A streaming body is produced by the server send path;
            // serialization can only emit the framing header plus an empty last-chunk.
            const string_view data = is_streaming() ? string_view{} : body_view();
            if (!data.empty()) {
                result += format("{:x}", data.size());
                result += "\r\n";
                result += data;
                result += "\r\n";
            }
            result += "0\r\n";
            for (const auto& trailer: trailers) {
                validate_response_header(trailer.first.view(), trailer.second.view());
                result += trailer.first + ": " + trailer.second + "\r\n";
            }
            result += "\r\n";
        } else {
            result += body_view();
        }
    }
    return result;
}

string_view http_server_response::body_view() const {
    return body_ref.empty() ? string_view(body.data(), body.size()) : string_view(body_ref.data(), body_ref.size());
}

void http_server_response::set_body_view(string_view view) {
    body_ref = memory_view<const char>(view.data(), view.size());
    body.clear();
}

void http_server_response::set_sse() {
    set_content_type("text/event-stream");
    set_header("Cache-Control", "no-cache");
    set_header("Connection", "keep-alive");
    set_header("X-Accel-Buffering", "no");
    chunked_encoding = true;
    suppress_content_length = true;
}

void http_server_response::set_sse_stream(body_producer producer) {
    set_sse();
    stream_body = move(producer);
}

string sse_event(const sse_event_fields& fields) {
    validate_sse_field(fields.event.view(), "event");
    validate_sse_field(fields.id.view(), "id");

    string result;
    result.reserve(64 + fields.event.size() + fields.id.size());
    if (!fields.event.empty()) {
        result += "event: ";
        result += fields.event;
        result += '\n';
    }
    if (!fields.id.empty()) {
        result += "id: ";
        result += fields.id;
        result += '\n';
    }
    if (fields.retry) {
        result += "retry: ";
        result += _NEFORCE to_string(fields.retry->count());
        result += '\n';
    }
    if (fields.data.empty()) {
        append_sse_data_line(result, string_view{});
    } else {
        for (const auto& line: fields.data) {
            append_sse_data_line(result, line.view());
        }
    }
    result += '\n';
    return result;
}

string sse_event(const string_view data) {
    sse_event_fields fields;
    size_t start = 0;
    while (true) {
        const size_t newline = data.find('\n', start);
        string_view line = newline == string_view::npos ? data.tail(start) : data.view(start, newline - start);
        if (!line.empty() && line[line.size() - 1] == '\r') {
            line = line.head(line.size() - 1);
        }
        fields.data.emplace_back(line.data(), line.size());
        if (newline == string_view::npos) {
            break;
        }
        start = newline + 1;
    }
    return sse_event(fields);
}

string sse_comment(const string_view comment) {
    validate_sse_field(comment, "comment");

    string result;
    result.reserve(comment.size() + 4);
    result += ": ";
    result.append(comment.data(), comment.size());
    result += "\n\n";
    return result;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
