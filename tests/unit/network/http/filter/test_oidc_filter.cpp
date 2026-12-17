#include <NeForce/network/http/filter/oidc_filter.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/network/util/url.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    string b64url(const string_view value) { return base64::encode_url(bytes_of(value), false); }

    string make_hs256(const string& secret, const string& payload) {
        const string header = R"({"alg":"HS256","typ":"JWT"})";
        const string signing = b64url(header.view()) + "." + b64url(payload.view());
        const byte_vector mac = HMAC::hash(hmac_algorithm::sha256, bytes_of(secret.view()), bytes_of(signing.view()));
        return signing + "." + b64url(string_view(reinterpret_cast<const char*>(mac.data()), mac.size()));
    }

    flat_unordered_map<string, string> query_params(const string& url_text) {
        flat_unordered_map<string, string> params;
        const size_t query = url_text.find('?');
        if (query != string::npos) {
            url::parse_query(url_text.view(query + 1), params);
        }
        return params;
    }

    string cookie_value(const http_response& response, const string& name) {
        for (const auto& cookie: response.cookies) {
            if (cookie.name.cookie_name() == name) {
                return cookie.value;
            }
        }
        return {};
    }

    oidc_config base_config() {
        oidc_config config;
        config.issuer = "https://issuer.example";
        config.client_id = "client-id";
        config.client_secret = "client-secret";
        config.redirect_uri = "https://app.example/oidc/callback";
        config.authorization_endpoint = "https://issuer.example/authorize";
        config.token_endpoint = "https://issuer.example/token";
        config.jwks_uri = "https://issuer.example/jwks";
        config.callback_path = "/oidc/callback";
        return config;
    }

    bool perform_callback(oidc_filter& filter, const oidc_config& config, const string& state, const string& code,
                          const string& cookie, http_session& session, http_response& response) {
        http_request request;
        request.method = http_method::GET();
        request.path = config.callback_path;
        request.query = "state=" + url::encode_form(state.view()) + "&code=" + url::encode_form(code.view());
        request.set_cookie(config.cookie_name, cookie);
        request.session = &session;
        return filter.handle_callback(request, response);
    }

    string state_payload(const uint64_t expires_at, const string& state, const string& nonce,
                         const string& code_verifier, const string& original_uri) {
        string payload;
        payload.push_back(1);
        payload.push_back(static_cast<char>((expires_at >> 56) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 48) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 40) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 32) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 24) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 16) & 0xFFU));
        payload.push_back(static_cast<char>((expires_at >> 8) & 0xFFU));
        payload.push_back(static_cast<char>(expires_at & 0xFFU));
        const string_view fields[] = {state.view(), nonce.view(), code_verifier.view(), original_uri.view()};
        for (const string_view field: fields) {
            const uint32_t size = static_cast<uint32_t>(field.size());
            payload.push_back(static_cast<char>((size >> 24) & 0xFFU));
            payload.push_back(static_cast<char>((size >> 16) & 0xFFU));
            payload.push_back(static_cast<char>((size >> 8) & 0xFFU));
            payload.push_back(static_cast<char>(size & 0xFFU));
            payload += string(field.data(), field.size());
        }
        return payload;
    }

    string state_cookie(const string& payload, const string& key) {
        const byte_vector mac = HMAC::hash(hmac_algorithm::sha256, bytes_of(key.view()), bytes_of(payload.view()));
        const string_view mac_view(reinterpret_cast<const char*>(mac.data()), mac.size());
        return b64url(payload.view()) + "." + b64url(mac_view);
    }

    http_request callback_request(const oidc_config& config, const string& query, const string& cookie) {
        http_request request;
        request.method = http_method::GET();
        request.path = config.callback_path;
        request.query = query;
        if (!cookie.empty()) {
            request.set_cookie(config.cookie_name, cookie);
        }
        return request;
    }

    string oidc_id_token(const string& secret, const string& issuer, const string& audience, const string& subject,
                         const string& nonce, const int64_t expires_at, const string& extra_claims = {}) {
        string payload = R"({"iss":")" + issuer + R"(","aud":")" + audience + R"(","sub":")" + subject +
                         R"(","nonce":")" + nonce + R"(","exp":)" + to_string(expires_at);
        if (!extra_claims.empty()) {
            payload += "," + extra_claims;
        }
        payload += "}";
        return make_hs256(secret, payload);
    }
} // namespace


TEST(OidcFilterTest, PkceS256KnownVector) {
    EXPECT_EQ(oidc_filter::pkce_code_challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"),
              "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
    const string verifier = oidc_filter::generate_pkce_verifier();
    EXPECT_GE(verifier.size(), 43u);
    EXPECT_LE(verifier.size(), 128u);
}

TEST(OidcFilterTest, UnauthenticatedRequestRedirectsWithStateNonceAndPkce) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    http_request request;
    request.method = http_method::GET();
    request.path = "/protected";
    request.query = "x=1";
    http_response response;

    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 302u);
    auto params = query_params(response.redirect_url);
    ASSERT_FALSE(params.empty());
    EXPECT_EQ(params["response_type"], "code");
    EXPECT_EQ(params["client_id"], "client-id");
    EXPECT_EQ(params["redirect_uri"], "https://app.example/oidc/callback");
    EXPECT_FALSE(params["state"].empty());
    EXPECT_FALSE(params["nonce"].empty());
    EXPECT_EQ(params["code_challenge_method"], "S256");
    EXPECT_EQ(params["code_challenge"].size(), 43u);

    const string cookie = cookie_value(response, config.cookie_name);
    EXPECT_FALSE(cookie.empty());
    for (const auto& item: response.cookies) {
        if (item.name.cookie_name() == config.cookie_name) {
            EXPECT_TRUE(item.http_only);
            EXPECT_EQ(item.same_site, "Lax");
            EXPECT_EQ(item.max_age.count(), 300);
        }
    }
}

TEST(OidcFilterTest, CallbackRejectsStateMismatch) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    http_request login;
    login.method = http_method::GET();
    login.path = "/protected";
    http_response login_response;
    ASSERT_TRUE(filter.begin_login(login, login_response));
    const string cookie = cookie_value(login_response, config.cookie_name);
    ASSERT_FALSE(cookie.empty());

    http_session session;
    http_response callback_response;
    EXPECT_FALSE(perform_callback(filter, config, "wrong-state", "code", cookie, session, callback_response));
    EXPECT_EQ(static_cast<uint16_t>(callback_response.status), 400u);
}

TEST(OidcFilterTest, CallbackExchangesCodeAndValidatesHs256IdToken) {
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    string expected_nonce;
    filter.set_token_exchanger([&](const oidc_token_request& request) -> optional<oidc_token_result> {
        EXPECT_EQ(request.code, "auth-code");
        EXPECT_FALSE(request.code_verifier.empty());
        const string payload =
                R"({"iss":"https://issuer.example","aud":"client-id","sub":"alice","email":"alice@example.com","exp":)" +
                to_string(timestamp::now().value() + 3600) + R"(,"nonce":")" + expected_nonce + R"("})";
        oidc_token_result result;
        result.access_token = "access-token";
        result.refresh_token = "refresh-token";
        result.id_token = make_hs256("hs-secret", payload);
        result.expires_in = 3600;
        return result;
    });

    http_request login;
    login.method = http_method::GET();
    login.path = "/protected";
    login.query = "a=1";
    http_response login_response;
    ASSERT_TRUE(filter.begin_login(login, login_response));
    auto params = query_params(login_response.redirect_url);
    ASSERT_FALSE(params["state"].empty());
    ASSERT_FALSE(params["nonce"].empty());
    expected_nonce = params["nonce"];
    const string cookie = cookie_value(login_response, config.cookie_name);
    ASSERT_FALSE(cookie.empty());

    http_session session;
    http_response callback_response;
    ASSERT_TRUE(perform_callback(filter, config, params["state"], "auth-code", cookie, session, callback_response));
    EXPECT_EQ(static_cast<uint16_t>(callback_response.status), 302u);
    EXPECT_EQ(callback_response.redirect_url, "/protected?a=1");
    EXPECT_EQ(session.get("oidc.access_token"), "access-token");
    EXPECT_EQ(session.get("oidc.refresh_token"), "refresh-token");
    EXPECT_EQ(session.get("oidc.subject"), "alice");
    EXPECT_EQ(session.get("oidc.email"), "alice@example.com");
    EXPECT_FALSE(session.get("oidc.id_token").empty());
}

TEST(OidcFilterTest, CallbackRejectsInvalidNonceAndAudience) {
    for (const bool use_wrong_nonce: {true, false}) {
        oidc_config config = base_config();
        config.id_token_hs256_secret = "hs-secret";
        oidc_filter filter(config);
        string expected_nonce;
        string audience = use_wrong_nonce ? "client-id" : "other-client";
        filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
            const string nonce = use_wrong_nonce ? "wrong-nonce" : expected_nonce;
            const string payload = R"({"iss":"https://issuer.example","aud":")" + audience +
                                   R"(","sub":"alice","exp":)" + to_string(timestamp::now().value() + 3600) +
                                   R"(,"nonce":")" + nonce + R"("})";
            oidc_token_result result;
            result.access_token = "access-token";
            result.id_token = make_hs256("hs-secret", payload);
            result.expires_in = 3600;
            return result;
        });

        http_request login;
        login.method = http_method::GET();
        login.path = "/protected";
        http_response login_response;
        ASSERT_TRUE(filter.begin_login(login, login_response));
        auto params = query_params(login_response.redirect_url);
        expected_nonce = params["nonce"];
        const string cookie = cookie_value(login_response, config.cookie_name);
        ASSERT_FALSE(cookie.empty());

        http_session session;
        http_response callback_response;
        EXPECT_FALSE(perform_callback(filter, config, params["state"], "code", cookie, session, callback_response));
        EXPECT_EQ(static_cast<uint16_t>(callback_response.status), 401u);
    }
}

TEST(OidcFilterTest, RefreshUpdatesTokensAndPreservesClaims) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    bool refresh_called = false;
    filter.set_token_exchanger([&](const oidc_token_request& request) -> optional<oidc_token_result> {
        refresh_called = request.refresh;
        EXPECT_EQ(request.refresh_token, "refresh-1");
        oidc_token_result result;
        result.access_token = "access-2";
        result.refresh_token = "refresh-2";
        result.expires_in = 3600;
        return result;
    });

    http_session session;
    session.set("oidc.access_token", "access-1");
    session.set("oidc.refresh_token", "refresh-1");
    session.set("oidc.subject", "alice");
    session.set("oidc.expires_at", to_string(timestamp::now().value() - 120));
    http_request request;
    request.method = http_method::GET();
    request.path = "/protected";
    request.session = &session;

    EXPECT_FALSE(filter.is_authenticated(request));
    EXPECT_TRUE(filter.refresh(request));
    EXPECT_TRUE(refresh_called);
    EXPECT_EQ(session.get("oidc.access_token"), "access-2");
    EXPECT_EQ(session.get("oidc.refresh_token"), "refresh-2");
    EXPECT_EQ(session.get("oidc.subject"), "alice");
    EXPECT_TRUE(filter.is_authenticated(request));
}

TEST(OidcFilterTest, LogoutClearsAuthenticationState) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    http_session session;
    session.set("oidc.access_token", "access");
    session.set("oidc.id_token", "id");
    http_request request;
    request.method = http_method::GET();
    request.path = "/protected";
    request.session = &session;

    EXPECT_TRUE(filter.is_authenticated(request));
    EXPECT_TRUE(filter.logout(request));
    EXPECT_FALSE(filter.is_authenticated(request));
    EXPECT_TRUE(session.get("oidc.access_token").empty());
    EXPECT_TRUE(session.get("oidc.id_token").empty());
}

TEST(OidcExtra, ConfigDisabledEndpointAndUrlConstruction) {
    {
        oidc_config config = base_config();
        config.enabled = false;
        oidc_filter filter(config);
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(filter.name(), "oidc_filter");
    }
    {
        oidc_config config = base_config();
        config.authorization_endpoint.clear();
        oidc_filter filter(config);
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        http_response response;
        EXPECT_FALSE(filter.begin_login(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
        EXPECT_EQ(response.body, "OIDC authorization endpoint is not configured");
        EXPECT_TRUE(filter.authorization_url("s", "n", "v").empty());
    }
    {
        oidc_config config = base_config();
        config.authorization_endpoint.clear();
        oidc_filter filter(config);
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    }
    {
        oidc_config config = base_config();
        config.authorization_endpoint = "https://issuer.example/authorize?tenant=1";
        oidc_filter filter(config);
        const string url = filter.authorization_url("state-1", "nonce-1", "verifier-1");
        EXPECT_TRUE(url.starts_with("https://issuer.example/authorize?tenant=1&"));
        auto params = query_params(url);
        EXPECT_EQ(params["tenant"], "1");
        EXPECT_EQ(params["state"], "state-1");
        EXPECT_EQ(params["nonce"], "nonce-1");
        EXPECT_EQ(params["code_challenge_method"], "S256");
        EXPECT_TRUE(params.contains("code_challenge"));
    }
    {
        oidc_config config = base_config();
        config.authorization_endpoint = "https://issuer.example/authorize?";
        oidc_filter filter(config);
        const string url = filter.authorization_url("s", "n", "");
        EXPECT_TRUE(url.starts_with("https://issuer.example/authorize?"));
        EXPECT_FALSE(url.starts_with("https://issuer.example/authorize??"));
        auto params = query_params(url);
        EXPECT_EQ(params["response_type"], "code");
        EXPECT_FALSE(params.contains("code_challenge"));
    }
    {
        oidc_config config = base_config();
        config.authorization_endpoint = "https://issuer.example/authorize?tenant=1&";
        oidc_filter filter(config);
        const string url = filter.authorization_url("s", "n", "");
        EXPECT_TRUE(url.starts_with("https://issuer.example/authorize?tenant=1&"));
        EXPECT_FALSE(url.contains("&&"));
        auto params = query_params(url);
        EXPECT_EQ(params["tenant"], "1");
        EXPECT_EQ(params["response_type"], "code");
    }
    {
        oidc_config config = base_config();
        config.enable_pkce = false;
        oidc_filter filter(config);
        const string url = filter.authorization_url("s", "n", "verifier-should-be-ignored");
        EXPECT_FALSE(query_params(url).contains("code_challenge"));
        EXPECT_FALSE(query_params(url).contains("code_challenge_method"));
    }
}

TEST(OidcExtra, CallbackValidationErrorBranches) {
    const string key = "client-secret";
    const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
    oidc_config config = base_config();
    oidc_filter filter(config);

    {
        http_request request = callback_request(config, "error=access_denied", "");
        http_session session;
        session.set("oidc.access_token", "old-access");
        request.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
        EXPECT_EQ(response.body, "OIDC authorization failed");
        EXPECT_TRUE(session.get("oidc.access_token").empty());
        ASSERT_EQ(response.cookies.size(), 1u);
        EXPECT_EQ(response.cookies.back().name.to_string(), config.cookie_name);
        EXPECT_EQ(response.cookies.back().max_age.count(), 0);
    }
    {
        http_request request = callback_request(config, "state=s&code=c", "");
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Missing OIDC state cookie");
    }
    {
        http_request request = callback_request(config, "state=s&code=c", "nodot");
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Invalid OIDC state cookie");
    }
    {
        const string payload = state_payload(now + 300, "s", "n", "", "/");
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, "wrong-key"));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Invalid OIDC state cookie");
    }
    {
        http_request request = callback_request(config, "state=s&code=c", state_cookie("bad", key));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Malformed OIDC state");
    }
    {
        const string truncated("\x01\x00", 2);
        http_request request = callback_request(config, "state=s&code=c", state_cookie(truncated, key));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Malformed OIDC state");
    }
    {
        const string payload = state_payload(now - 10, "s", "n", "", "/");
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, key));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "OIDC state expired");
    }
    {
        const string payload = state_payload(now + 300, "expected-state", "n", "", "/");
        const string cookie = state_cookie(payload, key);
        http_request mismatch = callback_request(config, "state=wrong&code=c", cookie);
        http_response response;
        EXPECT_FALSE(filter.handle_callback(mismatch, response));
        EXPECT_EQ(response.body, "OIDC state mismatch");

        http_request missing_state = callback_request(config, "code=c", cookie);
        http_response missing_response;
        EXPECT_FALSE(filter.handle_callback(missing_state, missing_response));
        EXPECT_EQ(missing_response.body, "OIDC state mismatch");
    }
    {
        const string payload = state_payload(now + 300, "state-ok", "n", "", "/");
        const string cookie = state_cookie(payload, key);
        http_request no_code = callback_request(config, "state=state-ok", cookie);
        http_response response;
        EXPECT_FALSE(filter.handle_callback(no_code, response));
        EXPECT_EQ(response.body, "Missing OIDC authorization code");

        http_request empty_code = callback_request(config, "state=state-ok&code=", cookie);
        http_response empty_response;
        EXPECT_FALSE(filter.handle_callback(empty_code, empty_response));
        EXPECT_EQ(empty_response.body, "Missing OIDC authorization code");
    }
    {
        http_request secure_login;
        secure_login.method = http_method::GET();
        secure_login.path = "/protected";
        secure_login.secure_transport = true;
        http_response response;
        ASSERT_TRUE(filter.begin_login(secure_login, response));
        ASSERT_EQ(response.cookies.size(), 1u);
        EXPECT_TRUE(response.cookies.back().secure);
    }
}

TEST(OidcExtra, TokenExchangeFailuresAndClaimStorage) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
    const string key = "client-secret";
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);

    auto make_request = [&](http_session& session) {
        const string payload = state_payload(now + 300, "state-1", "nonce-1", "verifier-1", "");
        http_request request = callback_request(config, "state=state-1&code=code-1", state_cookie(payload, key));
        request.session = &session;
        return request;
    };

    {
        http_session session;
        session.set("oidc.access_token", "old");
        http_request request = make_request(session);
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> {
            NEFORCE_THROW_EXCEPTION(value_exception("exchanger boom"));
        });
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 502u);
        EXPECT_EQ(response.body, "OIDC token exchange failed");
        EXPECT_TRUE(session.get("oidc.access_token").empty());
        ASSERT_FALSE(response.cookies.empty());
        EXPECT_EQ(response.cookies.back().max_age.count(), 0);
    }
    {
        http_session session;
        session.set("oidc.access_token", "old");
        http_request request = make_request(session);
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "only-access";
            return result;
        });
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
        EXPECT_EQ(response.body, "OIDC id_token validation failed");
        EXPECT_TRUE(session.get("oidc.access_token").empty());
    }
    {
        http_session session;
        http_request request = make_request(session);
        const int64_t expires_at = static_cast<int64_t>(now) + 3600;
        filter.set_token_exchanger([&](const oidc_token_request& token_request) -> optional<oidc_token_result> {
            EXPECT_EQ(token_request.code, "code-1");
            EXPECT_EQ(token_request.code_verifier, "verifier-1");
            EXPECT_FALSE(token_request.refresh);
            oidc_token_result result;
            result.access_token = "access-x";
            result.refresh_token = "refresh-x";
            result.expires_in = seconds{0};
            result.id_token =
                    oidc_id_token("hs-secret", "https://issuer.example", "client-id", "sub-1", "nonce-1", expires_at,
                                  R"("email":"e@example.com","name":"Alice","roles":["admin","user"])");
            return result;
        });
        http_response response;
        ASSERT_TRUE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 302u);
        EXPECT_EQ(response.status_message, "Found");
        EXPECT_EQ(response.redirect_url, "/");
        EXPECT_EQ(session.get("oidc.access_token"), "access-x");
        EXPECT_EQ(session.get("oidc.refresh_token"), "refresh-x");
        EXPECT_EQ(session.get("oidc.subject"), "sub-1");
        EXPECT_EQ(session.get("oidc.email"), "e@example.com");
        EXPECT_EQ(session.get("oidc.name"), "Alice");
        EXPECT_EQ(session.get("oidc.issuer"), "https://issuer.example");
        EXPECT_EQ(session.get("oidc.roles"), "admin,user");
        EXPECT_EQ(session.get("oidc.nonce"), "nonce-1");
        EXPECT_EQ(session.get("oidc.expires_at"), to_string(expires_at));
    }
    {
        http_session session;
        http_request request = make_request(session);
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "access-y";
            result.id_token = "a.b.c";
            return result;
        });
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
    }
}

TEST(OidcExtra, JwksUnavailableFailsIdTokenValidation) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
    const string key = "client-secret";
    {
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        config.jwks_uri.clear();
        oidc_filter filter(config);
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "a";
            result.id_token = "a.b.c";
            return result;
        });
        const string payload = state_payload(now + 300, "s", "n", "", "/");
        http_session session;
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, key));
        request.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
    }
    {
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        oidc_filter filter(config);
        filter.set_jwks(http_jwks{});
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "a";
            result.id_token = "a.b.c";
            return result;
        });
        const string payload = state_payload(now + 300, "s", "n", "", "/");
        http_session session;
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, key));
        request.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
    }
}

TEST(OidcExtra, AuthenticationRefreshLogoutAndPreFilterPaths) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);

    {
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        EXPECT_FALSE(filter.is_authenticated(request));
        EXPECT_FALSE(filter.refresh(request));
        EXPECT_FALSE(filter.logout(request));
    }
    {
        http_session session;
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        EXPECT_FALSE(filter.is_authenticated(request));
        EXPECT_FALSE(filter.refresh(request));

        session.set("oidc.access_token", "token");
        session.set("oidc.expires_at", "not-a-number");
        EXPECT_TRUE(filter.is_authenticated(request));
        session.set("oidc.expires_at", "0");
        EXPECT_TRUE(filter.is_authenticated(request));
        session.set("oidc.expires_at", to_string(static_cast<int64_t>(now) - 10));
        EXPECT_TRUE(filter.is_authenticated(request));
        session.set("oidc.expires_at", to_string(static_cast<int64_t>(now) - 120));
        EXPECT_FALSE(filter.is_authenticated(request));
    }
    {
        http_session session;
        session.set("oidc.access_token", "access-1");
        session.set("oidc.refresh_token", "refresh-1");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        filter.set_token_exchanger([](const oidc_token_request&) -> optional<oidc_token_result> { return none; });
        EXPECT_FALSE(filter.refresh(request));
        EXPECT_TRUE(session.get("oidc.access_token").empty());
        EXPECT_TRUE(session.get("oidc.refresh_token").empty());
    }
    {
        http_session session;
        session.set("oidc.refresh_token", "refresh-2");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        const int64_t expires_at = static_cast<int64_t>(now) + 1800;
        filter.set_token_exchanger([&](const oidc_token_request& token_request) -> optional<oidc_token_result> {
            EXPECT_TRUE(token_request.refresh);
            EXPECT_EQ(token_request.refresh_token, "refresh-2");
            oidc_token_result result;
            result.access_token = "access-2";
            result.expires_in = seconds{0};
            result.id_token = oidc_id_token("hs-secret", "https://issuer.example", "client-id", "sub-2", "", expires_at,
                                            R"("email":"b@example.com","name":"Bob","roles":["reader"])");
            return result;
        });
        EXPECT_TRUE(filter.refresh(request));
        EXPECT_EQ(session.get("oidc.access_token"), "access-2");
        EXPECT_EQ(session.get("oidc.subject"), "sub-2");
        EXPECT_EQ(session.get("oidc.email"), "b@example.com");
        EXPECT_EQ(session.get("oidc.name"), "Bob");
        EXPECT_EQ(session.get("oidc.roles"), "reader");
        EXPECT_EQ(session.get("oidc.expires_at"), to_string(expires_at));
    }
    {
        http_session session;
        session.set("oidc.refresh_token", "refresh-empty");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        filter.set_token_exchanger(
                [](const oidc_token_request&) -> optional<oidc_token_result> { return oidc_token_result{}; });
        EXPECT_FALSE(filter.refresh(request));
        EXPECT_TRUE(session.get("oidc.refresh_token").empty());
    }
    {
        http_session session;
        session.set("oidc.access_token", "access");
        session.set("oidc.id_token", "id");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        EXPECT_TRUE(filter.logout(request));
        EXPECT_FALSE(filter.logout(request));
        EXPECT_TRUE(session.get("oidc.access_token").empty());
        http_response response;
        filter.logout(request, response);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 302u);
        EXPECT_EQ(response.redirect_url, "/");
        ASSERT_EQ(response.cookies.size(), 1u);
        EXPECT_EQ(response.cookies.back().max_age.count(), 0);

        config.end_session_endpoint = "https://issuer.example/logout";
        oidc_filter redirecting(config);
        http_request secure_request;
        secure_request.method = http_method::GET();
        secure_request.path = "/protected";
        secure_request.secure_transport = true;
        http_response redirect_response;
        redirecting.logout(secure_request, redirect_response);
        EXPECT_EQ(redirect_response.redirect_url, "https://issuer.example/logout");
        ASSERT_EQ(redirect_response.cookies.size(), 1u);
        EXPECT_TRUE(redirect_response.cookies.back().secure);
    }
    {
        http_session session;
        session.set("oidc.access_token", "valid");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        http_session session;
        session.set("oidc.refresh_token", "refresh-pre");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        filter.set_token_exchanger([](const oidc_token_request& token_request) -> optional<oidc_token_result> {
            EXPECT_TRUE(token_request.refresh);
            oidc_token_result result;
            result.access_token = "pre-access";
            result.expires_in = seconds{3600};
            return result;
        });
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(session.get("oidc.access_token"), "pre-access");
    }
    {
        oidc_config callback_config = base_config();
        oidc_filter callback_filter(callback_config);
        http_request request = callback_request(callback_config, "error=access_denied", "");
        http_response response;
        EXPECT_FALSE(callback_filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    }
}

TEST(OidcExtra, PkceDisabledLoginAndCallback) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().value());
    oidc_config config = base_config();
    config.enable_pkce = false;
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    string used_nonce;
    filter.set_token_exchanger([&](const oidc_token_request& token_request) -> optional<oidc_token_result> {
        EXPECT_TRUE(token_request.code_verifier.empty());
        oidc_token_result result;
        result.access_token = "access-p";
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("hs-secret", "https://issuer.example", "client-id", "sub-p", used_nonce,
                                        static_cast<int64_t>(now) + 3600);
        return result;
    });

    http_request login;
    login.method = http_method::GET();
    login.path = "/protected";
    http_response login_response;
    ASSERT_TRUE(filter.begin_login(login, login_response));
    auto params = query_params(login_response.redirect_url);
    EXPECT_FALSE(params.contains("code_challenge"));
    EXPECT_FALSE(params.contains("code_challenge_method"));
    used_nonce = params["nonce"];
    const string cookie = cookie_value(login_response, config.cookie_name);
    ASSERT_FALSE(cookie.empty());

    http_session session;
    http_request callback =
            callback_request(config, "state=" + url::encode_form(params["state"].view()) + "&code=pkce-code", cookie);
    callback.session = &session;
    http_response callback_response;
    ASSERT_TRUE(filter.handle_callback(callback, callback_response));
    EXPECT_EQ(callback_response.redirect_url, "/protected");
    EXPECT_EQ(session.get("oidc.access_token"), "access-p");
    EXPECT_FALSE(session.get("oidc.id_token").empty());
}
