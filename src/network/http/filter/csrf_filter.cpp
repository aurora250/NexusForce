#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/http/filter/csrf_filter.hpp>
#include <NeForce/network/http/multipart_parser.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view csrf_token_key = "_csrf_token";
    constexpr string_view csrf_issued_key = "_csrf_token_issued";

    bool is_state_changing(const http_method& method) {
        return method.is_post() || method.is_put() || method.is_patch() || method.is_delete();
    }

    string generate_token() {
        string token;
        token.reserve(64);
        for (int i = 0; i < 64; ++i) {
            token += format("{:x}", secret::next_int<uint32_t>(16));
        }
        return token;
    }

    uint64_t current_time_ms() { return static_cast<uint64_t>(steady_clock::now().since_epoch().count() / 1'000'000); }

    bool request_is_https(const http_request& request) {
        if (request.secure_transport) {
            return true;
        }
        if (!request.trust_forwarded_headers) {
            return false;
        }
        return http_iequals(request.header("X-Forwarded-Proto"), "https");
    }

    // Length and content are both mixed into the accumulator
    // so the comparison does not leak the position of the first differing byte.
    bool constant_time_equals(const string_view lhs, const string_view rhs) {
        const size_t length = lhs.size() > rhs.size() ? lhs.size() : rhs.size();
        size_t difference = lhs.size() ^ rhs.size();
        for (size_t i = 0; i < length; ++i) {
            const auto left = i < lhs.size() ? static_cast<unsigned char>(lhs[i]) : 0U;
            const auto right = i < rhs.size() ? static_cast<unsigned char>(rhs[i]) : 0U;
            difference |= static_cast<size_t>(left ^ right);
        }
        return difference == 0;
    }

    string extract_urlencoded_field(const string_view body, const string& field) {
        size_t pos = 0;
        while (pos <= body.size()) {
            size_t ampersand = body.find('&', pos);
            if (ampersand == string_view::npos) {
                ampersand = body.size();
            }
            const string_view pair = body.view(pos, ampersand - pos);
            const size_t equals = pair.find('=');
            if (equals != string_view::npos) {
                const auto key = url::decode(pair.head(equals));
                if (key && *key == field) {
                    const auto value = url::decode(pair.tail(equals + 1));
                    return value ? *value : string{};
                }
            }
            if (ampersand >= body.size()) {
                break;
            }
            pos = ampersand + 1;
        }
        return {};
    }

    string request_body_token(const http_request& request, const string& field_name) {
        const auto form_it = request.form_data.find(field_name);
        if (form_it != request.form_data.end()) {
            return form_it->second;
        }
        if (http_content_type_is(request.content_type(), "application/x-www-form-urlencoded")) {
            return extract_urlencoded_field(request.body.view(), field_name);
        }
        if (http_content_type_is(request.content_type(), "multipart/form-data") && !request.body.empty()) {
            multipart_parser parser;
            vector<multipart_parser::field> fields;
            auto error = multipart_error::none;
            if (parser.parse(request.content_type(), request.body.view(), fields, error)) {
                for (const auto& field: fields) {
                    if (!field.is_file() && field.name == field_name) {
                        return string(reinterpret_cast<const char*>(field.data.data()), field.data.size());
                    }
                }
            }
        }
        return {};
    }
} // namespace


string csrf_filter::rotate_token(http_session& session) {
    string token = generate_token();
    session.set(csrf_token_key, token);
    session.set(csrf_issued_key, to_string(current_time_ms()));
    return token;
}

bool csrf_filter::pre_filter(http_request& request, http_response& response) {
    if (!enabled) {
        return true;
    }

    http_session* session = request.session.get();
    const bool https_request = request_is_https(request);
    // __Host- cookies require Secure; only emit the prefix on HTTPS so plain HTTP keeps a usable cookie.
    const string effective_name = use_host_prefix && https_request && !cookie_name.starts_with("__Host-")
                                          ? "__Host-" + cookie_name
                                          : cookie_name;
    string csrf_token;
    if (session != nullptr) {
        csrf_token = string(session->get(csrf_token_key));
        bool expired = false;
        if (!csrf_token.empty() && token_max_age.count() > 0) {
            const string issued_text(session->get(csrf_issued_key));
            if (!issued_text.empty()) {
                try {
                    const uint64_t issued = uinteger64::parse(issued_text.view()).value();
                    const uint64_t age_ms = current_time_ms() - issued;
                    expired = age_ms >= static_cast<uint64_t>(token_max_age.count()) * 1000;
                } catch (...) {
                    expired = true;
                }
            }
        }
        if (csrf_token.empty() || expired) {
            csrf_token = rotate_token(*session);
        }
    } else {
        // Double-submit fallback. The cookie value is attacker-influenceable on a shared parent domain,
        // so this path cannot prevent cookie tossing.
        const auto cookie_val = request.cookie(effective_name.view());
        csrf_token = cookie_val.empty() ? generate_token() : string(cookie_val);
    }

    {
        http_cookie csrf_cookie;
        csrf_cookie.name = effective_name;
        csrf_cookie.value = csrf_token;
        csrf_cookie.http_only = false;
        csrf_cookie.same_site = http_key::Strict();
        csrf_cookie.max_age = token_max_age;
        csrf_cookie.path = "/";
        // __Host- cookies require Secure; otherwise use the transport state.
        csrf_cookie.secure = https_request || effective_name.starts_with("__Host-");
        response.cookies.emplace_back(move(csrf_cookie));
    }

    if (!is_state_changing(request.method)) {
        return true;
    }

    if (enforce_same_origin) {
        const auto origin = request.header(http_key::Origin());
        const auto referer = request.header("Referer");
        if (!origin.empty() || !referer.empty()) {
            const auto host = request.header(http_key::Host());
            const string expected = string(request_is_https(request) ? "https://" : "http://") + host;
            bool same_origin = true;
            if (!origin.empty()) {
                same_origin = http_iequals(origin, expected.view());
            } else {
                const size_t scheme_end = referer.find("://");
                if (scheme_end == string_view::npos) {
                    same_origin = false;
                } else {
                    const size_t path_start = referer.find('/', scheme_end + 3);
                    const string_view authority = path_start == string_view::npos ? referer : referer.head(path_start);
                    same_origin = http_iequals(authority, expected.view());
                }
            }
            if (!same_origin) {
                response.status = http_status::forbidden;
                response.status_message = "Forbidden";
                response.set_content_type(http_content::PLAIN_TEXT());
                response.body = "CSRF origin validation failed";
                return false;
            }
        }
    }

    string request_token;
    const auto header_val = request.header(header_name.view());
    if (!header_val.empty()) {
        request_token = string(header_val);
    } else {
        request_token = request_body_token(request, form_field_name);
    }

    if (request_token.empty() || !constant_time_equals(request_token.view(), csrf_token.view())) {
        response.status = http_status::forbidden;
        response.status_message = "Forbidden";
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = "CSRF token validation failed";
        return false;
    }

    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
