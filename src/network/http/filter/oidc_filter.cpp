#include <NeForce/network/http/filter/oidc_filter.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/numeric/random.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/util/url.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view access_token_key = "oidc.access_token";
    constexpr string_view id_token_key = "oidc.id_token";
    constexpr string_view refresh_token_key = "oidc.refresh_token";
    constexpr string_view expires_at_key = "oidc.expires_at";
    constexpr string_view subject_key = "oidc.subject";
    constexpr string_view email_key = "oidc.email";
    constexpr string_view name_key = "oidc.name";
    constexpr string_view nonce_key = "oidc.nonce";
    constexpr string_view issuer_key = "oidc.issuer";
    constexpr string_view roles_key = "oidc.roles";

    string base64url_encode(const const_byte_view value) { return base64::encode_url(value, false); }

    string base64url_encode(const string_view value) { return base64url_encode(bytes_of(value)); }

    byte_vector base64url_decode(const string_view value) { return base64::decode_url(value); }

    string random_token(const size_t byte_count) {
        string raw(byte_count, '\0');
        for (size_t offset = 0; offset < byte_count; offset += 8) {
            const uint64_t value = secret::next_uint64();
            for (size_t i = 0; i < 8 && offset + i < byte_count; ++i) {
                raw[offset + i] = static_cast<char>((value >> (8 * i)) & 0xFFU);
            }
        }
        return base64url_encode(raw.view());
    }

    void append_u32(string& output, const uint32_t value) {
        output.push_back(static_cast<char>((value >> 24) & 0xFFU));
        output.push_back(static_cast<char>((value >> 16) & 0xFFU));
        output.push_back(static_cast<char>((value >> 8) & 0xFFU));
        output.push_back(static_cast<char>(value & 0xFFU));
    }

    void append_u64(string& output, const uint64_t value) {
        append_u32(output, static_cast<uint32_t>(value >> 32));
        append_u32(output, static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    void append_bytes(string& output, const string_view value) {
        append_u32(output, static_cast<uint32_t>(value.size()));
        output += string(value.data(), value.size());
    }

    struct payload_reader {
        string_view data;
        size_t position{0};

        NEFORCE_NODISCARD bool read_u32(uint32_t& value) noexcept {
            if (position + 4 > data.size()) {
                return false;
            }
            value = (static_cast<uint32_t>(static_cast<unsigned char>(data[position])) << 24) |
                    (static_cast<uint32_t>(static_cast<unsigned char>(data[position + 1])) << 16) |
                    (static_cast<uint32_t>(static_cast<unsigned char>(data[position + 2])) << 8) |
                    static_cast<uint32_t>(static_cast<unsigned char>(data[position + 3]));
            position += 4;
            return true;
        }

        NEFORCE_NODISCARD bool read_u64(uint64_t& value) noexcept {
            uint32_t high = 0;
            uint32_t low = 0;
            if (!read_u32(high) || !read_u32(low)) {
                return false;
            }
            value = (static_cast<uint64_t>(high) << 32) | low;
            return true;
        }

        NEFORCE_NODISCARD bool read_string(string& value) {
            uint32_t size = 0;
            if (!read_u32(size) || position + size > data.size()) {
                return false;
            }
            value.assign(data.data() + position, size);
            position += size;
            return true;
        }
    };

    struct state_data {
        uint64_t expires_at{0};
        string state;
        string nonce;
        string code_verifier;
        string original_uri;
    };

    string build_state_payload(const state_data& data) {
        string payload;
        payload.push_back(1);
        append_u64(payload, data.expires_at);
        append_bytes(payload, data.state.view());
        append_bytes(payload, data.nonce.view());
        append_bytes(payload, data.code_verifier.view());
        append_bytes(payload, data.original_uri.view());
        return payload;
    }

    optional<state_data> parse_state_payload(const string_view payload) {
        if (payload.empty() || payload[0] != 1) {
            return none;
        }
        payload_reader reader_data{payload.tail(1), 0};
        state_data data;
        if (!reader_data.read_u64(data.expires_at) || !reader_data.read_string(data.state) ||
            !reader_data.read_string(data.nonce) || !reader_data.read_string(data.code_verifier) ||
            !reader_data.read_string(data.original_uri)) {
            return none;
        }
        return data;
    }

    byte_vector sign_payload(const string_view payload, const string& key) {
        return HMAC::hash(hmac_algorithm::sha256, bytes_of(key), bytes_of(payload));
    }

    string state_cookie_value(const string& payload, const string& key) {
        const byte_vector mac = sign_payload(payload.view(), key);
        return base64url_encode(payload.view()) + "." + base64url_encode(bytes_of(mac));
    }

    optional<string> decode_state_cookie(const string_view cookie, const string& key) {
        const size_t dot = cookie.find('.');
        if (dot == string_view::npos) {
            return none;
        }
        try {
            const byte_vector payload = base64url_decode(cookie.head(dot));
            const byte_vector signature = base64url_decode(cookie.tail(dot + 1));
            const string_view payload_text(reinterpret_cast<const char*>(payload.data()), payload.size());
            const byte_vector expected = sign_payload(payload_text, key);
            if (!constant_time_equal(bytes_of(signature), bytes_of(expected))) {
                return none;
            }
            return payload_text;
        } catch (...) {
            return none;
        }
    }

    flat_unordered_map<string, string> parse_form(const string_view query) {
        flat_unordered_map<string, string> fields;
        url::parse_query(query, fields);
        return fields;
    }

    string json_string_value(const json_value* value) {
        if (value == nullptr || !value->is_string()) {
            return {};
        }
        const auto text = value->as_string().get_value();
        return text;
    }

    int64_t json_integer(const json_value* value) {
        if (value == nullptr) {
            return 0;
        }
        if (value->is_number()) {
            return value->as_number().as_integer();
        }
        return 0;
    }

    bool request_is_https(const http_request& request) {
        if (request.secure_transport) {
            return true;
        }
        if (!request.trust_forwarded_headers) {
            return false;
        }
        return http_iequals(request.header("X-Forwarded-Proto"), "https");
    }

    // Only same-origin absolute paths are safe post-login redirect targets.
    string sanitize_local_uri(const string& uri) {
        if (uri.empty() || uri.front() != '/' || uri.starts_with("//") || uri.find('\\') != string::npos) {
            return "/";
        }
        return uri;
    }

    string token_kid(const string_view token) {
        const size_t dot = token.find('.');
        if (dot == string_view::npos) {
            return {};
        }
        try {
            const byte_vector header_bytes = base64url_decode(token.head(dot));
            json_parser parser(string_view(reinterpret_cast<const char*>(header_bytes.data()), header_bytes.size()));
            const auto document = parser.try_parse();
            if (!document || !document->root().is_object()) {
                return {};
            }
            return json_string_value(document->root().as_object().get_member("kid"));
        } catch (...) {
            return {};
        }
    }

    void set_error(http_response& response, const http_status status, const string& message) {
        response.status = status;
        response.status_message = message;
        response.set_content_type(http_content::PLAIN_TEXT());
        response.body = message;
    }

    optional<http_jwks> fetch_jwks(const string& uri) {
        if (uri.empty()) {
            return none;
        }
        try {
            reactor ioc;
            http_client client(ioc);
            flat_unordered_map<string, string> headers;
            headers["Accept"] = "application/json";
            const http_client_response response = client.get(uri, headers);
            if (!response.is_success()) {
                return none;
            }
            return http_jwks::parse(response.body.view());
        } catch (...) {
            return none;
        }
    }

    optional<oidc_token_result> http_token_exchange(const oidc_config& config, const oidc_token_request& request) {
        if (config.token_endpoint.empty()) {
            return none;
        }
        try {
            flat_unordered_map<string, string> form;
            if (request.refresh) {
                form["grant_type"] = "refresh_token";
                form["refresh_token"] = request.refresh_token;
            } else {
                form["grant_type"] = "authorization_code";
                form["code"] = request.code;
                form["redirect_uri"] = config.redirect_uri;
                if (!request.code_verifier.empty()) {
                    form["code_verifier"] = request.code_verifier;
                }
            }

            flat_unordered_map<string, string> headers;
            if (!config.client_id.empty() || !config.client_secret.empty()) {
                // RFC 6749 §2.3.1: form-urlencode the client credentials before base64 encoding.
                headers["Authorization"] =
                        "Basic " + base64::encode(bytes_of(url::encode_form(config.client_id.view()) + ":" +
                                                           url::encode_form(config.client_secret.view())));
            }
            headers["Accept"] = "application/json";

            reactor ioc;
            http_client client(ioc);
            const http_client_response response = client.post(config.token_endpoint, url::build_query(form),
                                                              "application/x-www-form-urlencoded", headers);
            if (!response.is_success()) {
                return none;
            }

            json_parser parser(response.body.view());
            const auto document = parser.try_parse();
            if (!document || !document->root().is_object()) {
                return none;
            }
            const auto object = document->root().as_object();
            oidc_token_result result;
            result.access_token = json_string_value(object.get_member("access_token"));
            result.id_token = json_string_value(object.get_member("id_token"));
            result.refresh_token = json_string_value(object.get_member("refresh_token"));
            result.token_type = json_string_value(object.get_member("token_type"));
            result.expires_in = json_integer(object.get_member("expires_in"));
            if (result.access_token.empty() && result.id_token.empty()) {
                return none;
            }
            return result;
        } catch (...) {
            return none;
        }
    }
} // namespace


oidc_filter::oidc_filter(oidc_config config) :
config_(move(config)) {
    id_token_secret_ = config_.id_token_hs256_secret;
    cookie_key_ = !config_.cookie_secret.empty() ? config_.cookie_secret : config_.client_secret;
    if (cookie_key_.empty()) {
        cookie_key_ = random_token(32);
        cookie_key_ephemeral_ = true;
        eprintln("[WARN] oidc_filter: neither cookie_secret nor client_secret is configured; using a per-process "
                 "random cookie HMAC key. Multi-instance deployments will reject each other's state cookies; set "
                 "oidc_config::cookie_secret (or require_stable_cookie_secret=true to fail closed).");
    }
}

void oidc_filter::set_token_exchanger(oidc_token_exchanger exchanger) {
    lock<mutex> lk(mutex_);
    exchanger_ = move(exchanger);
}

void oidc_filter::set_jwks(http_jwks keys) {
    lock<mutex> lk(jwks_mutex_);
    jwks_ = move(keys);
    jwks_loaded_ = true;
    jwks_fetched_at_ = steady_clock::now_milliseconds();
    jwks_attempt_at_ = jwks_fetched_at_;
}

void oidc_filter::set_id_token_secret(string secret) {
    lock<mutex> lk(mutex_);
    id_token_secret_ = move(secret);
}

void oidc_filter::set_session_rotator(function<bool(http_request&)> rotator) {
    lock<mutex> lk(mutex_);
    session_rotator_ = move(rotator);
}

void oidc_filter::bind_session_rotator(http_server& server) {
    set_session_rotator([&server](http_request& request) { return !server.regenerate_session(request).empty(); });
}

string oidc_filter::pkce_code_challenge(const string_view verifier) {
    const byte_vector digest = SHA256::hash(bytes_of(verifier));
    return base64url_encode(bytes_of(digest));
}

string oidc_filter::generate_pkce_verifier() { return random_token(32); }

string oidc_filter::authorization_url(const string_view state, const string_view nonce,
                                      const string_view code_verifier) const {
    if (config_.authorization_endpoint.empty()) {
        return {};
    }
    flat_unordered_map<string, string> params;
    params["response_type"] = "code";
    params["client_id"] = config_.client_id;
    params["redirect_uri"] = config_.redirect_uri;
    params["scope"] = config_.scopes;
    params["state"] = state;
    params["nonce"] = nonce;
    if (config_.enable_pkce && !code_verifier.empty()) {
        params["code_challenge"] = pkce_code_challenge(code_verifier);
        params["code_challenge_method"] = "S256";
    }
    const string query = url::build_query(params);
    string url = config_.authorization_endpoint;
    if (url.contains('?')) {
        if (!url.ends_with("?") && !url.ends_with("&")) {
            url += '&';
        }
    } else {
        url += '?';
    }
    url += query;
    return url;
}

void oidc_filter::set_state_cookie(http_request& request, http_response& response, const string& payload) const {
    http_cookie cookie;
    cookie.name = config_.cookie_name;
    cookie.value = state_cookie_value(payload, cookie_key_);
    cookie.path = "/";
    cookie.http_only = true;
    cookie.same_site = http_key::Lax();
    cookie.secure = request_is_https(request);
    cookie.max_age = config_.state_ttl;
    response.cookies.push_back(move(cookie));
}

void oidc_filter::clear_state_cookie(http_request& request, http_response& response) const {
    http_cookie cookie;
    cookie.name = config_.cookie_name;
    cookie.value.clear();
    cookie.path = "/";
    cookie.http_only = true;
    cookie.same_site = http_key::Lax();
    cookie.secure = request_is_https(request);
    cookie.max_age = seconds{0};
    response.cookies.push_back(move(cookie));
}

optional<string> oidc_filter::read_state_cookie(const http_request& request) const {
    const auto value = request.cookie(config_.cookie_name.view());
    if (value.empty()) {
        return none;
    }
    return value;
}

bool oidc_filter::begin_login(http_request& request, http_response& response) {
    // TODO: P2 change require_stable_cookie_secret to fail-closed by default in the next compatibility window;
    // an empty cookie_secret currently generates a per-process random key and only logs a warning.
    if (config_.require_stable_cookie_secret && cookie_key_ephemeral_) {
        set_error(response, http_status::internal_server_error,
                  "OIDC cookie_secret is not configured for a stable multi-instance deployment");
        return false;
    }
    if (config_.authorization_endpoint.empty()) {
        set_error(response, http_status::internal_server_error, "OIDC authorization endpoint is not configured");
        return false;
    }
    const string state = random_token(16);
    const string nonce = random_token(16);
    const string verifier = config_.enable_pkce ? generate_pkce_verifier() : string{};
    state_data data;
    data.expires_at =
            static_cast<uint64_t>(timestamp::now().value()) + static_cast<uint64_t>(config_.state_ttl.count());
    data.state = state;
    data.nonce = nonce;
    data.code_verifier = verifier;
    data.original_uri = request.path;
    if (!request.query.empty()) {
        data.original_uri += "?" + request.query;
    }
    data.original_uri = sanitize_local_uri(data.original_uri);
    set_state_cookie(request, response, build_state_payload(data));
    response.status = http_status::found;
    response.status_message = "Found";
    response.redirect_url = authorization_url(state.view(), nonce.view(), verifier.view());
    return true;
}

optional<oidc_token_result> oidc_filter::exchange(const oidc_token_request& request) const {
    try {
        if (exchanger_) {
            return exchanger_(request);
        }
        return http_token_exchange(config_, request);
    } catch (...) {
        return none;
    }
}

bool oidc_filter::refresh_jwks() const {
    {
        lock<mutex> lk(jwks_mutex_);
        jwks_attempt_at_ = steady_clock::now_milliseconds();
    }
    const auto fetched = fetch_jwks(config_.jwks_uri);
    lock<mutex> lk(jwks_mutex_);
    if (!fetched || fetched->keys.empty()) {
        // Keep serving existing keys; advance the refresh timer for loaded key sets so an
        // unreachable OP is not retried on every single request.
        if (jwks_loaded_) {
            jwks_fetched_at_ = steady_clock::now_milliseconds();
        }
        return !jwks_.keys.empty();
    }
    jwks_ = *fetched;
    jwks_loaded_ = true;
    jwks_fetched_at_ = steady_clock::now_milliseconds();
    return true;
}

bool oidc_filter::ensure_jwks_for(const string_view id_token) const {
    const string kid = token_kid(id_token);
    bool need_refresh = false;
    bool has_keys = false;
    {
        lock<mutex> lk(jwks_mutex_);
        const auto now = steady_clock::now_milliseconds();
        has_keys = !jwks_.keys.empty();
        const seconds interval = config_.jwks_refresh_interval;
        const milliseconds interval_ms = interval.count() > 0 ? time_cast<milliseconds>(interval) : 0U;
        if (!jwks_loaded_) {
            need_refresh = jwks_attempt_at_.count() == 0 || now.count() >= jwks_attempt_at_.count() + 1000U;
        } else if (interval_ms.count() > 0 && now >= jwks_fetched_at_ + interval_ms) {
            need_refresh = true;
        } else if (!kid.empty() && jwks_.find(kid.view()) == nullptr) {
            // Key rotation: refresh on an unknown kid, throttled to avoid hammering the OP.
            need_refresh = jwks_attempt_at_.count() == 0 || now.count() >= jwks_attempt_at_.count() + 5000U;
        }
        if (need_refresh && jwks_attempt_at_.count() != 0 && now.count() < jwks_attempt_at_.count() + 1000U) {
            need_refresh = false;
        }
    }
    if (need_refresh) {
        return refresh_jwks();
    }
    return has_keys;
}

bool oidc_filter::verify_id_token(const string_view id_token, const string_view expected_nonce,
                                  http_jwt_claims& claims) const {
    http_jwt_claims parsed_claims;
    string secret;
    {
        lock<mutex> lk(mutex_);
        secret = id_token_secret_;
    }
    if (!secret.empty()) {
        http_jwt_verifier verifier(secret, config_.issuer, config_.client_id);
        verifier.set_clock_skew(config_.clock_skew);
        if (!verifier.verify(id_token, parsed_claims, 0)) {
            return false;
        }
    } else {
        if (!ensure_jwks_for(id_token)) {
            return false;
        }
        http_jwks keys;
        {
            lock<mutex> lk(jwks_mutex_);
            keys = jwks_;
        }
        http_jwt_verifier verifier(move(keys), config_.issuer, config_.client_id);
        verifier.set_clock_skew(config_.clock_skew);
        if (!verifier.verify(id_token, parsed_claims, 0)) {
            return false;
        }
    }

    const auto parts = [&]() {
        vector<string_view> values;
        size_t start = 0;
        while (start <= id_token.size()) {
            const size_t dot = id_token.find('.', start);
            if (dot == string_view::npos) {
                values.push_back(id_token.view(start, id_token.size() - start));
                break;
            }
            values.push_back(id_token.view(start, dot - start));
            start = dot + 1;
        }
        return values;
    }();

    if (parts.size() != 3) {
        return false;
    }
    try {
        const byte_vector payload = base64url_decode(parts[1]);
        json_parser parser(string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
        const auto document = parser.try_parse();
        if (!document || !document->root().is_object()) {
            return false;
        }
        const auto object = document->root().as_object();
        const string nonce = json_string_value(object.get_member("nonce"));
        if (!expected_nonce.empty() && !constant_time_equal(bytes_of(nonce), bytes_of(expected_nonce))) {
            return false;
        }
        const json_value* audience = object.get_member("aud");
        if (audience != nullptr && audience->is_array() && audience->as_array().size() > 1) {
            const string azp = json_string_value(object.get_member("azp"));
            if (azp.empty() || azp != config_.client_id) {
                return false;
            }
        }
        parsed_claims.values["nonce"] = nonce;
        parsed_claims.values["email"] = json_string_value(object.get_member("email"));
        parsed_claims.values["name"] = json_string_value(object.get_member("name"));
        parsed_claims.values["preferred_username"] = json_string_value(object.get_member("preferred_username"));
        claims = move(parsed_claims);
        return true;
    } catch (...) {
        return false;
    }
}

bool oidc_filter::store_tokens(http_request& request, const oidc_token_result& result, const string_view expected_nonce,
                               const bool require_id_token) {
    http_jwt_claims claims;
    if (!result.id_token.empty()) {
        if (!verify_id_token(result.id_token.view(), expected_nonce, claims)) {
            return false;
        }
    } else if (require_id_token) {
        return false;
    }

    // Fail closed: an authenticated session must always carry a positive expiry.
    const int64_t now = timestamp::now().value();
    uint64_t expires_at = 0;
    if (result.expires_in.count() > 0) {
        expires_at = static_cast<uint64_t>(now) + static_cast<uint64_t>(result.expires_in.count());
    } else if (claims.expires_at.count() > 0) {
        expires_at = static_cast<uint64_t>(claims.expires_at.count());
    }
    if (expires_at == 0) {
        // expires_in is only RECOMMENDED by RFC 6749; never let an unknown expiry become immortal.
        if (config_.default_access_token_ttl.count() <= 0) {
            return false;
        }
        expires_at = static_cast<uint64_t>(now) + static_cast<uint64_t>(config_.default_access_token_ttl.count());
    }

    http_session* session = request.session.get();
    if (session == nullptr) {
        return false;
    }
    if (!result.access_token.empty()) {
        session->set(access_token_key, result.access_token);
    }
    if (!result.id_token.empty()) {
        session->set(id_token_key, result.id_token);
    }
    if (!result.refresh_token.empty()) {
        session->set(refresh_token_key, result.refresh_token);
    }
    if (!result.id_token.empty()) {
        if (!expected_nonce.empty()) {
            session->set(nonce_key, string(expected_nonce.data(), expected_nonce.size()));
        }
        session->set(subject_key, claims.subject);
        session->set(issuer_key, claims.issuer);
        string roles;
        for (const auto& role: claims.roles) {
            if (!roles.empty()) {
                roles += ",";
            }
            roles += role;
        }
        session->set(roles_key, roles);
        const auto email = claims.values.find(string("email"));
        session->set(email_key, email != claims.values.end() ? email->second : string{});
        const auto name = claims.values.find(string("name"));
        session->set(name_key, name != claims.values.end() ? name->second : string{});
    }
    session->set(expires_at_key, to_string(expires_at));

    const string access(session->get(access_token_key));
    const string id_token(session->get(id_token_key));
    return !access.empty() || !id_token.empty();
}

void oidc_filter::clear_session(http_request& request) const {
    http_session* session = request.session.get();
    if (session == nullptr) {
        return;
    }
    session->remove(access_token_key);
    session->remove(id_token_key);
    session->remove(refresh_token_key);
    session->remove(expires_at_key);
    session->remove(subject_key);
    session->remove(email_key);
    session->remove(name_key);
    session->remove(nonce_key);
    session->remove(issuer_key);
    session->remove(roles_key);
}

bool oidc_filter::handle_callback(http_request& request, http_response& response) {
    if (config_.require_stable_cookie_secret && cookie_key_ephemeral_) {
        set_error(response, http_status::internal_server_error,
                  "OIDC cookie_secret is not configured for a stable multi-instance deployment");
        return false;
    }
    const auto query = parse_form(request.query.view());
    if (query.contains("error")) {
        clear_state_cookie(request, response);
        clear_session(request);
        set_error(response, http_status::bad_request, "OIDC authorization failed");
        return false;
    }

    const auto cookie = read_state_cookie(request);
    if (!cookie) {
        set_error(response, http_status::bad_request, "Missing OIDC state cookie");
        return false;
    }
    const auto payload = decode_state_cookie(cookie->view(), cookie_key_);
    if (!payload) {
        set_error(response, http_status::bad_request, "Invalid OIDC state cookie");
        return false;
    }
    const auto data = parse_state_payload(payload->view());
    if (!data) {
        set_error(response, http_status::bad_request, "Malformed OIDC state");
        return false;
    }
    if (static_cast<uint64_t>(timestamp::now().value()) > data->expires_at) {
        set_error(response, http_status::bad_request, "OIDC state expired");
        return false;
    }

    const auto state_it = query.find("state");
    if (state_it == query.end() ||
        !constant_time_equal(bytes_of(state_it->second.view()), bytes_of(data->state.view()))) {
        set_error(response, http_status::bad_request, "OIDC state mismatch");
        return false;
    }
    const auto code_it = query.find("code");
    if (code_it == query.end() || code_it->second.empty()) {
        set_error(response, http_status::bad_request, "Missing OIDC authorization code");
        return false;
    }

    oidc_token_request token_request;
    token_request.code = code_it->second;
    token_request.code_verifier = data->code_verifier;
    const auto result = exchange(token_request);
    if (!result) {
        clear_state_cookie(request, response);
        clear_session(request);
        set_error(response, http_status::bad_gateway, "OIDC token exchange failed");
        return false;
    }
    // Materialize the pre-login session and rotate its identifier before storing authenticated state.
    // A session created during this request has a fresh random id already and is not fixated.
    http_session* pre_login_session = request.session.get();
    function<bool(http_request&)> rotator;
    {
        lock<mutex> lk(mutex_);
        rotator = session_rotator_;
    }
    if (pre_login_session != nullptr && rotator && !pre_login_session->is_new_session() && !rotator(request)) {
        clear_state_cookie(request, response);
        clear_session(request);
        set_error(response, http_status::internal_server_error, "OIDC session rotation failed");
        return false;
    }
    if (!store_tokens(request, *result, data->nonce.view(), true)) {
        clear_state_cookie(request, response);
        clear_session(request);
        set_error(response, http_status::unauthorized, "OIDC id_token validation failed");
        return false;
    }
    // Rotate the CSRF token after authentication so a pre-login token cannot be replayed.
    if (http_session* session = request.session.get()) {
        session->remove("_csrf_token");
        session->remove("_csrf_token_issued");
    }

    clear_state_cookie(request, response);
    response.status = http_status::found;
    response.status_message = "Found";
    response.redirect_url = sanitize_local_uri(data->original_uri);
    return true;
}

bool oidc_filter::is_authenticated(http_request& request) const {
    const http_session* session = request.session.get();
    if (session == nullptr) {
        return false;
    }
    const string access(session->get(access_token_key));
    const string id_token(session->get(id_token_key));
    if (access.empty() && id_token.empty()) {
        return false;
    }
    const string expires(session->get(expires_at_key));
    if (expires.empty()) {
        return false;
    }
    try {
        const uint64_t expires_at = uinteger64::parse(expires.view()).value();
        if (expires_at == 0) {
            return false;
        }
        const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
        const uint64_t skew = config_.clock_skew.count() > 0 ? static_cast<uint64_t>(config_.clock_skew.count()) : 0U;
        if (now > expires_at && now - expires_at >= skew) {
            return false;
        }
    } catch (...) {
        return false;
    }
    return true;
}

bool oidc_filter::refresh(http_request& request) {
    http_session* session = request.session.get();
    if (session == nullptr) {
        return false;
    }
    const string refresh_token(session->get(refresh_token_key));
    if (refresh_token.empty()) {
        return false;
    }
    oidc_token_request token_request;
    token_request.refresh = true;
    token_request.refresh_token = refresh_token;
    const auto result = exchange(token_request);
    if (!result || !store_tokens(request, *result, {}, false)) {
        clear_session(request);
        return false;
    }
    function<bool(http_request&)> rotator;
    {
        lock<mutex> lk(mutex_);
        rotator = session_rotator_;
    }
    http_session* rotated_session = request.session.get();
    if (rotator && rotated_session != nullptr && !rotated_session->is_new_session() && !rotator(request)) {
        clear_session(request);
        return false;
    }
    return true;
}

bool oidc_filter::logout(http_request& request) {
    http_session* session = request.session.get();
    if (session == nullptr) {
        return false;
    }
    const bool authenticated = !session->get(access_token_key).empty() || !session->get(id_token_key).empty();
    clear_session(request);
    return authenticated;
}

void oidc_filter::logout(http_request& request, http_response& response) {
    static_cast<void>(logout(request));
    clear_state_cookie(request, response);
    response.status = http_status::found;
    response.status_message = "Found";
    response.redirect_url = config_.end_session_endpoint.empty() ? "/" : config_.end_session_endpoint;
}

bool oidc_filter::pre_filter(http_request& request, http_response& response) {
    if (!config_.enabled) {
        return true;
    }
    if (request.path == config_.callback_path) {
        static_cast<void>(handle_callback(request, response));
        return false;
    }
    if (is_authenticated(request)) {
        return true;
    }
    if (refresh(request)) {
        return true;
    }
    if (!begin_login(request, response)) {
        return false;
    }
    return false;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
