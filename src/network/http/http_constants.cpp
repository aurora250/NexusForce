#include <NeForce/network/http/http_constants.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    int cookie_month_index(const string_view mon) noexcept {
        static constexpr string_view months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                 "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        for (int i = 0; i < 12; ++i) {
            if (http_iequals(mon, months[i])) {
                return i + 1;
            }
        }
        return 0;
    }

    bool parse_cookie_uint(const string_view text, int& out) noexcept {
        if (text.empty()) {
            return false;
        }
        int value = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                return false;
            }
            value = value * 10 + (c - '0');
            if (value > 100000) {
                return false;
            }
        }
        out = value;
        return true;
    }

    bool parse_cookie_clock(const string_view text, int& hour, int& minute, int& second) noexcept {
        const size_t c1 = text.find(':');
        if (c1 == string_view::npos) {
            return false;
        }
        const size_t c2 = text.find(':', c1 + 1);
        if (c2 == string_view::npos) {
            return false;
        }
        return parse_cookie_uint(text.head(c1), hour) && parse_cookie_uint(text.view(c1 + 1, c2 - c1 - 1), minute) &&
               parse_cookie_uint(text.tail(c2 + 1), second);
    }
} // namespace


string http_status_message(const http_status status) {
    switch (status) {
        case http_status::continue_:
            return "Continue";
        case http_status::switching_protocols:
            return "Switching Protocols";
        case http_status::processing:
            return "Processing";
        case http_status::early_hints:
            return "Early Hints";
        case http_status::ok:
            return "OK";
        case http_status::created:
            return "Created";
        case http_status::accepted:
            return "Accepted";
        case http_status::non_authoritative_information:
            return "Non-Authoritative Information";
        case http_status::no_content:
            return "No Content";
        case http_status::reset_content:
            return "Reset Content";
        case http_status::partial_content:
            return "Partial Content";
        case http_status::multi_status:
            return "Multi-Status";
        case http_status::already_reported:
            return "Already Reported";
        case http_status::multiple_choices:
            return "Multiple Choices";
        case http_status::moved_permanent:
            return "Moved Permanently";
        case http_status::found:
            return "Found";
        case http_status::see_other:
            return "See Other";
        case http_status::not_modified:
            return "Not Modified";
        case http_status::temporary_redirect:
            return "Temporary Redirect";
        case http_status::permanent_redirect:
            return "Permanent Redirect";
        case http_status::bad_request:
            return "Bad Request";
        case http_status::unauthorized:
            return "Unauthorized";
        case http_status::payment_required:
            return "Payment Required";
        case http_status::forbidden:
            return "Forbidden";
        case http_status::not_found:
            return "Not Found";
        case http_status::method_not_allowed:
            return "Method Not Allowed";
        case http_status::not_acceptable:
            return "Not Acceptable";
        case http_status::proxy_auth_required:
            return "Proxy Authentication Required";
        case http_status::request_timeout:
            return "Request Timeout";
        case http_status::conflict:
            return "Conflict";
        case http_status::gone:
            return "Gone";
        case http_status::length_required:
            return "Length Required";
        case http_status::precondition_failed:
            return "Precondition Failed";
        case http_status::payload_too_large:
            return "Payload Too Large";
        case http_status::uri_too_long:
            return "URI Too Long";
        case http_status::unsupported_media_type:
            return "Unsupported Media Type";
        case http_status::range_not_satisfiable:
            return "Range Not Satisfiable";
        case http_status::expectation_failed:
            return "Expectation Failed";
        case http_status::im_a_teapot:
            return "I'm a teapot";
        case http_status::misdirected_request:
            return "Misdirected Request";
        case http_status::unprocessable_content:
            return "Unprocessable Content";
        case http_status::failed_dependency:
            return "Failed Dependency";
        case http_status::too_early:
            return "Too Early";
        case http_status::upgrade_required:
            return "Upgrade Required";
        case http_status::precondition_required:
            return "Precondition Required";
        case http_status::too_many_requests:
            return "Too Many Requests";
        case http_status::header_fields_too_large:
            return "Request Header Fields Too Large";
        case http_status::unavailable_for_legal_reasons:
            return "Unavailable For Legal Reasons";
        case http_status::internal_server_error:
            return "Internal Server Error";
        case http_status::not_implemented:
            return "Not Implemented";
        case http_status::bad_gateway:
            return "Bad Gateway";
        case http_status::service_unavailable:
            return "Service Unavailable";
        case http_status::gateway_timeout:
            return "Gateway Timeout";
        case http_status::http_version_not_supported:
            return "HTTP Version Not Supported";
        case http_status::variant_also_negotiates:
            return "Variant Also Negotiates";
        case http_status::insufficient_storage:
            return "Insufficient Storage";
        case http_status::loop_detected:
            return "Loop Detected";
        case http_status::not_extended:
            return "Not Extended";
        case http_status::network_authentication_required:
            return "Network Authentication Required";
        case http_status::none:
            return "None";
        default:
            return "";
    }
}

http_status http_status_from_code(const uint16_t code) noexcept {
    switch (code) {
        case 100:
            return http_status::continue_;
        case 101:
            return http_status::switching_protocols;
        case 102:
            return http_status::processing;
        case 103:
            return http_status::early_hints;
        case 200:
            return http_status::ok;
        case 201:
            return http_status::created;
        case 202:
            return http_status::accepted;
        case 203:
            return http_status::non_authoritative_information;
        case 204:
            return http_status::no_content;
        case 205:
            return http_status::reset_content;
        case 206:
            return http_status::partial_content;
        case 207:
            return http_status::multi_status;
        case 208:
            return http_status::already_reported;
        case 300:
            return http_status::multiple_choices;
        case 301:
            return http_status::moved_permanent;
        case 302:
            return http_status::found;
        case 303:
            return http_status::see_other;
        case 304:
            return http_status::not_modified;
        case 307:
            return http_status::temporary_redirect;
        case 308:
            return http_status::permanent_redirect;
        case 400:
            return http_status::bad_request;
        case 401:
            return http_status::unauthorized;
        case 402:
            return http_status::payment_required;
        case 403:
            return http_status::forbidden;
        case 404:
            return http_status::not_found;
        case 405:
            return http_status::method_not_allowed;
        case 406:
            return http_status::not_acceptable;
        case 407:
            return http_status::proxy_auth_required;
        case 408:
            return http_status::request_timeout;
        case 409:
            return http_status::conflict;
        case 410:
            return http_status::gone;
        case 411:
            return http_status::length_required;
        case 412:
            return http_status::precondition_failed;
        case 413:
            return http_status::payload_too_large;
        case 414:
            return http_status::uri_too_long;
        case 415:
            return http_status::unsupported_media_type;
        case 416:
            return http_status::range_not_satisfiable;
        case 417:
            return http_status::expectation_failed;
        case 418:
            return http_status::im_a_teapot;
        case 421:
            return http_status::misdirected_request;
        case 422:
            return http_status::unprocessable_content;
        case 424:
            return http_status::failed_dependency;
        case 425:
            return http_status::too_early;
        case 426:
            return http_status::upgrade_required;
        case 428:
            return http_status::precondition_required;
        case 429:
            return http_status::too_many_requests;
        case 431:
            return http_status::header_fields_too_large;
        case 451:
            return http_status::unavailable_for_legal_reasons;
        case 500:
            return http_status::internal_server_error;
        case 501:
            return http_status::not_implemented;
        case 502:
            return http_status::bad_gateway;
        case 503:
            return http_status::service_unavailable;
        case 504:
            return http_status::gateway_timeout;
        case 505:
            return http_status::http_version_not_supported;
        case 506:
            return http_status::variant_also_negotiates;
        case 507:
            return http_status::insufficient_storage;
        case 508:
            return http_status::loop_detected;
        case 510:
            return http_status::not_extended;
        case 511:
            return http_status::network_authentication_required;
        default: {
            if (code >= 100 && code <= 599) {
                return static_cast<http_status>(code);
            }
            return http_status::internal_server_error;
        }
    }
}

http_content::http_content(http_content&& other) noexcept :
content_(move(other.content_)) {}

http_content& http_content::operator=(http_content&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    content_ = move(other.content_);
    return *this;
}

http_content::http_content(string content) :
content_(move(content)) {}

http_content& http_content::operator=(const string& content) {
    content_ = content;
    return *this;
}

const http_content& http_content::HTML_TEXT() {
    static http_content content{"text/html"};
    return content;
}

const http_content& http_content::XML_TEXT() {
    static http_content content{"text/xml"};
    return content;
}

const http_content& http_content::CSS_TEXT() {
    static http_content content{"text/css"};
    return content;
}

const http_content& http_content::PLAIN_TEXT() {
    static http_content content{"text/plain"};
    return content;
}

const http_content& http_content::JSON_APP() {
    static http_content content{"application/json"};
    return content;
}

const http_content& http_content::FORM_APP() {
    static http_content content{"application/x-www-form-urlencoded"};
    return content;
}

const http_content& http_content::JPEG_IMG() {
    static http_content content{"image/jpeg"};
    return content;
}

const http_content& http_content::PNG_IMG() {
    static http_content content{"image/png"};
    return content;
}

const http_content& http_content::BMP_IMG() {
    static http_content content{"image/bmp"};
    return content;
}

const http_content& http_content::WEBP_IMG() {
    static http_content content{"image/webp"};
    return content;
}

const http_content& http_content::HTML_MSG() {
    static http_content content{"message/http"};
    return content;
}

const http_content& http_content::PROBLEM_JSON() {
    static const http_content value{"application/problem+json"};
    return value;
}

const http_content& http_content::OCTET_STREAM() {
    static const http_content value{"application/octet-stream"};
    return value;
}

const http_content& http_content::MULTIPART_FORM_DATA() {
    static const http_content value{"multipart/form-data"};
    return value;
}

bool http_content::is_html_text() const { return is_html_text(content_.view()); }

bool http_content::is_xml_text() const { return is_xml_text(content_.view()); }

bool http_content::is_css_text() const { return is_css_text(content_.view()); }

bool http_content::is_plain_text() const { return is_plain_text(content_.view()); }

bool http_content::is_json_app() const { return is_json_app(content_.view()); }

bool http_content::is_form_app() const { return is_form_app(content_.view()); }

bool http_content::is_jpeg_img() const { return is_jpeg_img(content_.view()); }

bool http_content::is_png_img() const { return is_png_img(content_.view()); }

bool http_content::is_bmp_img() const { return is_bmp_img(content_.view()); }

bool http_content::is_webp_img() const { return is_webp_img(content_.view()); }

bool http_content::is_html_msg() const { return is_html_msg(content_.view()); }

bool http_content::is_html_text(const string_view view) { return view == HTML_TEXT().content_; }

bool http_content::is_xml_text(const string_view view) { return view == XML_TEXT().content_; }

bool http_content::is_css_text(const string_view view) { return view == CSS_TEXT().content_; }

bool http_content::is_plain_text(const string_view view) { return view == PLAIN_TEXT().content_; }

bool http_content::is_json_app(const string_view view) {
    return http_content_type_is(view, JSON_APP().content_.view());
}

bool http_content::is_form_app(const string_view view) {
    return http_content_type_is(view, FORM_APP().content_.view());
}

bool http_content::is_jpeg_img(const string_view view) {
    return http_content_type_is(view, JPEG_IMG().content_.view());
}

bool http_content::is_png_img(const string_view view) { return http_content_type_is(view, PNG_IMG().content_.view()); }

bool http_content::is_bmp_img(const string_view view) { return http_content_type_is(view, BMP_IMG().content_.view()); }

bool http_content::is_webp_img(const string_view view) {
    return http_content_type_is(view, WEBP_IMG().content_.view());
}

bool http_content::is_html_msg(const string_view view) {
    return http_content_type_is(view, HTML_MSG().content_.view());
}

const string& http_content::content() const& noexcept { return content_; }

string http_content::content() && noexcept { return move(content_); }

string http_content::to_string() const { return content_; }

http_content http_content::with_charset(string charset) const {
    return http_content(content_ + "; charset=" + move(charset));
}

http_method::http_method(http_method&& other) noexcept :
method_(move(other.method_)) {}

http_method& http_method::operator=(http_method&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    method_ = move(other.method_);
    return *this;
}

http_method::http_method(const string& method) :
method_(method) {}

http_method& http_method::operator=(const string& method) {
    method_ = method;
    return *this;
}

http_method::http_method(string&& method) :
method_(move(method)) {}

http_method& http_method::operator=(string&& method) {
    method_ = move(method);
    return *this;
}

const http_method& http_method::GET() {
    static http_method mth{"GET"};
    return mth;
}

const http_method& http_method::POST() {
    static http_method mth{"POST"};
    return mth;
}

const http_method& http_method::HEAD() {
    static http_method mth{"HEAD"};
    return mth;
}

const http_method& http_method::PUT() {
    static http_method mth{"PUT"};
    return mth;
}

const http_method& http_method::DELETE() {
    static http_method mth{"DELETE"};
    return mth;
}

const http_method& http_method::OPTIONS() {
    static http_method mth{"OPTIONS"};
    return mth;
}

const http_method& http_method::TRACE() {
    static http_method mth{"TRACE"};
    return mth;
}

const http_method& http_method::CONNECT() {
    static http_method mth{"CONNECT"};
    return mth;
}

const http_method& http_method::PATCH() {
    static http_method mth{"PATCH"};
    return mth;
}

const http_method& http_method::DEFAULT() {
    static http_method mth = GET() & POST() & DELETE() & PUT() & OPTIONS();
    return mth;
}

const string& http_method::method() const& noexcept { return method_; }

string http_method::method() && noexcept { return move(method_); }

http_method http_method::operator&(const http_method& rhs) const& { return http_method(method_ + ", " + rhs.method_); }

http_method http_method::operator&(http_method&& rhs) const& { return http_method(method_ + ", " + move(rhs.method_)); }

http_method http_method::operator&(const http_method& rhs) && {
    return http_method(move(method_) + ", " + rhs.method_);
}

http_method http_method::operator&(http_method&& rhs) && {
    return http_method(move(method_) + ", " + move(rhs.method_));
}

bool http_method::is_get() const noexcept { return method_ == GET().method_; }

bool http_method::is_post() const noexcept { return method_ == POST().method_; }

bool http_method::is_head() const noexcept { return method_ == HEAD().method_; }

bool http_method::is_put() const noexcept { return method_ == PUT().method_; }

bool http_method::is_delete() const noexcept { return method_ == DELETE().method_; }

bool http_method::is_options() const noexcept { return method_ == OPTIONS().method_; }

bool http_method::is_trace() const noexcept { return method_ == TRACE().method_; }

bool http_method::is_connect() const noexcept { return method_ == CONNECT().method_; }

bool http_method::is_patch() const noexcept { return method_ == PATCH().method_; }

string http_method::to_string() const { return method_; }

http_cookie_name::http_cookie_name(http_cookie_name&& other) noexcept :
cookie_(move(other.cookie_)) {}

http_cookie_name& http_cookie_name::operator=(http_cookie_name&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }
    cookie_ = move(other.cookie_);
    return *this;
}

http_cookie_name::http_cookie_name(string cookie) :
cookie_(move(cookie)) {}

http_cookie_name& http_cookie_name::operator=(const string& cookie) {
    cookie_ = cookie;
    return *this;
}

const http_cookie_name& http_cookie_name::JSESSIONID() {
    static http_cookie_name name{"JSESSIONID"};
    return name;
}

const http_cookie_name& http_cookie_name::SESSIONID() {
    static http_cookie_name name{"SESSIONID"};
    return name;
}

const http_cookie_name& http_cookie_name::PHPSESSID() {
    static http_cookie_name name{"PHPSESSID"};
    return name;
}

const http_cookie_name& http_cookie_name::ASPSESSIONID() {
    static http_cookie_name name{"ASP.NET_SessionId"};
    return name;
}

const string& http_cookie_name::cookie_name() const& noexcept { return cookie_; }

string http_cookie_name::cookie_name() && noexcept { return move(cookie_); }

string http_cookie_name::to_string() const { return cookie_; }

#ifdef __NEFORCE_HTTP_KEY_IMPL
#    undef __NEFORCE_HTTP_KEY_IMPL
#endif
#define __NEFORCE_HTTP_KEY_IMPL(NAME, VALUE) \
    const string& http_key::NAME() {         \
        static string key{VALUE};            \
        return key;                          \
    }

__NEFORCE_HTTP_KEY_IMPL(Access_Control_Allow_Credentials, "Access-Control-Allow-Credentials")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Allow_Headers, "Access-Control-Allow-Headers")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Allow_Methods, "Access-Control-Allow-Methods")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Allow_Origin, "Access-Control-Allow-Origin")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Max_Age, "Access-Control-Max-Age")
__NEFORCE_HTTP_KEY_IMPL(Connection, "Connection")
__NEFORCE_HTTP_KEY_IMPL(Content_Length, "Content-Length")
__NEFORCE_HTTP_KEY_IMPL(Content_Type, "Content-Type")
__NEFORCE_HTTP_KEY_IMPL(Lax, "Lax")
__NEFORCE_HTTP_KEY_IMPL(Strict, "Strict")
__NEFORCE_HTTP_KEY_IMPL(X_Forwarded_Proto, "X-Forwarded-Proto")
__NEFORCE_HTTP_KEY_IMPL(Strict_Transport_Security, "Strict-Transport-Security")
__NEFORCE_HTTP_KEY_IMPL(X_Frame_Options, "X-Frame-Options")
__NEFORCE_HTTP_KEY_IMPL(X_Content_Type_Options, "X-Content-Type-Options")
__NEFORCE_HTTP_KEY_IMPL(Content_Security_Policy, "Content-Security-Policy")
__NEFORCE_HTTP_KEY_IMPL(X_XSS_Protection, "X-XSS-Protection")
__NEFORCE_HTTP_KEY_IMPL(Referrer_Policy, "Referrer-Policy")
__NEFORCE_HTTP_KEY_IMPL(Permissions_Policy, "Permissions-Policy")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Expose_Headers, "Access-Control-Expose-Headers")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Request_Headers, "Access-Control-Request-Headers")
__NEFORCE_HTTP_KEY_IMPL(Access_Control_Request_Method, "Access-Control-Request-Method")
__NEFORCE_HTTP_KEY_IMPL(Age, "Age")
__NEFORCE_HTTP_KEY_IMPL(Allow, "Allow")
__NEFORCE_HTTP_KEY_IMPL(Authorization, "Authorization")
__NEFORCE_HTTP_KEY_IMPL(Cache_Control, "Cache-Control")
__NEFORCE_HTTP_KEY_IMPL(Content_Encoding, "Content-Encoding")
__NEFORCE_HTTP_KEY_IMPL(Content_Range, "Content-Range")
__NEFORCE_HTTP_KEY_IMPL(Cookie, "Cookie")
__NEFORCE_HTTP_KEY_IMPL(Date, "Date")
__NEFORCE_HTTP_KEY_IMPL(ETag, "ETag")
__NEFORCE_HTTP_KEY_IMPL(Expect, "Expect")
__NEFORCE_HTTP_KEY_IMPL(Expires, "Expires")
__NEFORCE_HTTP_KEY_IMPL(Forwarded, "Forwarded")
__NEFORCE_HTTP_KEY_IMPL(Host, "Host")
__NEFORCE_HTTP_KEY_IMPL(If_Modified_Since, "If-Modified-Since")
__NEFORCE_HTTP_KEY_IMPL(If_None_Match, "If-None-Match")
__NEFORCE_HTTP_KEY_IMPL(If_Range, "If-Range")
__NEFORCE_HTTP_KEY_IMPL(Last_Modified, "Last-Modified")
__NEFORCE_HTTP_KEY_IMPL(Location, "Location")
__NEFORCE_HTTP_KEY_IMPL(Origin, "Origin")
__NEFORCE_HTTP_KEY_IMPL(Proxy_Authenticate, "Proxy-Authenticate")
__NEFORCE_HTTP_KEY_IMPL(Proxy_Authorization, "Proxy-Authorization")
__NEFORCE_HTTP_KEY_IMPL(Range, "Range")
__NEFORCE_HTTP_KEY_IMPL(Retry_After, "Retry-After")
__NEFORCE_HTTP_KEY_IMPL(Sec_WebSocket_Accept, "Sec-WebSocket-Accept")
__NEFORCE_HTTP_KEY_IMPL(Sec_WebSocket_Extensions, "Sec-WebSocket-Extensions")
__NEFORCE_HTTP_KEY_IMPL(Sec_WebSocket_Key, "Sec-WebSocket-Key")
__NEFORCE_HTTP_KEY_IMPL(Sec_WebSocket_Protocol, "Sec-WebSocket-Protocol")
__NEFORCE_HTTP_KEY_IMPL(Sec_WebSocket_Version, "Sec-WebSocket-Version")
__NEFORCE_HTTP_KEY_IMPL(Server, "Server")
__NEFORCE_HTTP_KEY_IMPL(Set_Cookie, "Set-Cookie")
__NEFORCE_HTTP_KEY_IMPL(TE, "TE")
__NEFORCE_HTTP_KEY_IMPL(Trailer, "Trailer")
__NEFORCE_HTTP_KEY_IMPL(Transfer_Encoding, "Transfer-Encoding")
__NEFORCE_HTTP_KEY_IMPL(Upgrade, "Upgrade")
__NEFORCE_HTTP_KEY_IMPL(User_Agent, "User-Agent")
__NEFORCE_HTTP_KEY_IMPL(Vary, "Vary")
__NEFORCE_HTTP_KEY_IMPL(Via, "Via")
__NEFORCE_HTTP_KEY_IMPL(WWW_Authenticate, "WWW-Authenticate")
__NEFORCE_HTTP_KEY_IMPL(X_Forwarded_For, "X-Forwarded-For")
__NEFORCE_HTTP_KEY_IMPL(X_Forwarded_Host, "X-Forwarded-Host")
__NEFORCE_HTTP_KEY_IMPL(X_Real_IP, "X-Real-IP")
#undef __NEFORCE_HTTP_KEY_IMPL

bool http_iequals(const string_view lhs, const string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t i = 0; i < lhs.size(); ++i) {
        char l = lhs[i];
        char r = rhs[i];
        if (l >= 'A' && l <= 'Z') {
            l = static_cast<char>(l + ('a' - 'A'));
        }
        if (r >= 'A' && r <= 'Z') {
            r = static_cast<char>(r + ('a' - 'A'));
        }
        if (l != r) {
            return false;
        }
    }
    return true;
}

bool http_is_token(const string_view value) noexcept {
    if (value.empty()) {
        return false;
    }
    for (const char c: value) {
        const auto uc = static_cast<unsigned char>(c);
        const bool alpha = (uc >= 'a' && uc <= 'z') || (uc >= 'A' && uc <= 'Z');
        const bool digit = uc >= '0' && uc <= '9';
        const bool special = c == '!' || c == '#' || c == '$' || c == '%' || c == '&' || c == '\'' || c == '*' ||
                             c == '+' || c == '-' || c == '.' || c == '^' || c == '_' || c == '`' || c == '|' ||
                             c == '~';
        if (!alpha && !digit && !special) {
            return false;
        }
    }
    return true;
}

bool http_is_valid_field_value(const string_view value) noexcept {
    for (const char c: value) {
        const auto uc = static_cast<unsigned char>(c);
        if (uc == '\t' || uc == ' ' || (uc >= 0x21 && uc <= 0x7E) || uc >= 0x80) {
            continue;
        }
        return false;
    }
    return true;
}

bool http_header_list_contains(const string_view list, const string_view token) noexcept {
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t comma = list.find(',', pos);
        if (comma == string_view::npos) {
            comma = list.size();
        }
        string_view item = http_trim_ows(list.view(pos, comma - pos));
        const size_t semi = item.find(';');
        if (semi != string_view::npos) {
            item = http_trim_ows(item.head(semi));
        }
        if (http_iequals(item, token)) {
            return true;
        }
        if (comma == list.size()) {
            break;
        }
        pos = comma + 1;
    }
    return false;
}

string_view http_trim_ows(const string_view value) noexcept {
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && (value[begin] == ' ' || value[begin] == '\t')) {
        ++begin;
    }
    while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) {
        --end;
    }
    return value.view(begin, end - begin);
}

string_view http_media_type(const string_view content_type) noexcept {
    const string_view trimmed = http_trim_ows(content_type);
    const size_t semi = trimmed.find(';');
    return http_trim_ows(semi == string_view::npos ? trimmed : trimmed.head(semi));
}

bool http_content_type_is(const string_view content_type, const string_view media_type) noexcept {
    return http_iequals(http_media_type(content_type), media_type);
}

string http_format_date(const datetime& value) { return value.to_RFC1123(); }

bool http_parse_cookie_date(const string_view value, datetime& out) noexcept {
    try {
        out = datetime::parse_RFC1123(value);
        return true;
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // Fall through to the tolerant RFC 6265 §5.1.1 parser below.
    }

    string_view tokens[16];
    size_t token_count = 0;
    size_t pos = 0;
    while (pos < value.size() && token_count < 16) {
        while (pos < value.size() && (value[pos] == ' ' || value[pos] == '\t' || value[pos] == ',')) {
            ++pos;
        }
        const size_t begin = pos;
        while (pos < value.size() && value[pos] != ' ' && value[pos] != '\t' && value[pos] != ',') {
            ++pos;
        }
        if (pos > begin) {
            tokens[token_count++] = value.view(begin, pos - begin);
        }
    }

    int month = 0;
    int day = 0;
    int year = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    int time_index = -1;
    int month_index = -1;
    for (size_t i = 0; i < token_count; ++i) {
        if (time_index < 0 && tokens[i].find(':') != string_view::npos) {
            int h = 0;
            int m = 0;
            int s = 0;
            if (parse_cookie_clock(tokens[i], h, m, s)) {
                hour = h;
                minute = m;
                second = s;
                time_index = static_cast<int>(i);
            }
            continue;
        }
        if (month == 0) {
            const int mon = cookie_month_index(tokens[i]);
            if (mon != 0) {
                month = mon;
                month_index = static_cast<int>(i);
            }
        }
    }
    if (month == 0) {
        return false;
    }

    int small_day = 0;
    int small_year = 0;
    int four_digit_year = 0;
    for (size_t i = 0; i < token_count; ++i) {
        if (static_cast<int>(i) == time_index || static_cast<int>(i) == month_index) {
            continue;
        }
        int number = 0;
        if (!parse_cookie_uint(tokens[i], number)) {
            continue;
        }
        if (tokens[i].size() == 4 && number >= 1900) {
            four_digit_year = number;
        } else if (number >= 1 && number <= 31 && day == 0) {
            // Prefer a day adjacent to the month token; both RFC 850 and
            // asctime place it there, so the first such token is safe.
            day = number;
        } else if (tokens[i].size() <= 2 && small_year == 0) {
            small_year = number;
        } else if (small_day == 0 && number >= 1 && number <= 31) {
            small_day = number;
        }
    }
    if (day == 0) {
        day = small_day;
    }
    if (four_digit_year != 0) {
        year = four_digit_year;
    } else if (small_year != 0) {
        if (small_year >= 70 && small_year <= 99) {
            year = 1900 + small_year;
        } else if (small_year >= 0 && small_year <= 69) {
            year = 2000 + small_year;
        }
    }
    if (year < 1900 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) {
        return false;
    }

    const datetime parsed(year, month, day, hour, minute, second);
    if (!parsed.date().is_valid()) {
        return false;
    }
    out = parsed;
    return true;
}

NEFORCE_END_HTTP__

string http_error_category::message(const int32_t ev) const {
    return http::http_status_message(static_cast<http::http_status>(ev));
}

const error_category& http_category() noexcept {
    static http_error_category instance;
    return instance;
}

NEFORCE_END_NAMESPACE__
