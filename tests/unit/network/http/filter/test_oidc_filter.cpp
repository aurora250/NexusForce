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
