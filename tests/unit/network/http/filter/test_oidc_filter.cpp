#include <NeForce/network/http/filter/oidc_filter.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include <NeForce/network/util/ports.hpp>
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

    constexpr string_view rsa_private_pkcs8_b64 =
            "MIIEvgIBADANBgkqhkiG9w0BAQEFAASCBKgwggSkAgEAAoIBAQDmHFdquObjMup0O7UtVqONq3bP8/tfAScfK/cN8Jen22stX2+"
            "dAeDTz1VazaUwx1WGKLOdQ7RZOY47sKxEhKWx2OPeoRVTyHyQPt2BPYUEp1sPtEC+zwhOC3nYVY00r/IGqq0iILsN2B7Moa/fz9Fz"
            "y4GxUUVXKRtgILBypK8IshKUC80B9D5j0L0PL8l56+0h0hKbTAndT55hKqBlQHsFes9Y0qr/6VMaUeJhn70+S7Mql2I/qeE7HEB0g"
            "JYhy3PMtGeTeBRT9nO9iz85JtM4WLZ5Jxbd4mHDgYkKC0Ju/4iCSvW+P1RQLUMruhb2uIFwLn1HePWJei0Ju5RpxnEfAgMBAAECgg"
            "EAOzB4FeYI0dEjeJFxKX/bIxJDRftaodXgk8aRzl6gC9fHSkz9nzO/+ouex3QVNSZY6+DlTqL/LWI+IUFxFlDOdCA3gOkLXNk5nTrm"
            "bBuAbzGDHVd+vfXwC28tQMXExBQr26YkUZ58rvNz/KvsWtQQasoiipM+lExpE8Fk0aBlu4Thdn5IV40PksVoGilFqPrwyFLdFC9hXH"
            "EfO/BWqbP5b90Io93xB6a8rM32K0UjPCWqj61S8g8aC0FQ2CY3z3j0wd+8pMHsTi79gnLOfmbdBErjtnZb7OZnNWQ03VFNoPzTpenA"
            "FNd3eouB971CRWWox6ezPxHlZeiSaHATRUIbIQKBgQD/gtnMIG/NYZSg1t7XYcmWzxFChXRbeqrytpDUzDpvXS5EsGi6j84hLqF2qS"
            "1Njx6cA7NM2N58wXkr0ePYTLN8ObB6WF29wmoddXJXHqqKVX2aXlc2O7+Obc0Vn4toh0374GBRi+5lnYNLeBtaDloieUjdRmyajDXq"
            "A3EYdpvsvwKBgQDmjQyxku4/s7M5d6jOxHzKEV37qUE5WT5IeEH2/8Fwq5wpkxN6hh1NCOub7OFJij635jzf/mWVSwhwWD6xy2SrLt"
            "7dXIi7kd7Fnp2LCDvjo0+eG5XeQqfqPwSjI1WwEBjOKC2388lcbsB3M1boTLZD+VO50vDoMVzzG4OJBxOzoQKBgCXaT8PS5l1J4If3"
            "bSoBXakO4iK1vKg0wxCUBV7RJrMK3ejlLY698S6vRtJae9CqrEE2tyBiXIuk6fuY66VGr6xuq3tkjfanz6qvlJHdhCxcP/BXm5n4Pg"
            "euspxKd4+zw9TVx88s6NN7A1Fx6LNtvuKujyHg5gP7U51ohx+1qqHnAoGBAMz1W/GJY9Cx2oUeQa3/s8iYA+s0ns1y7xHSByKkX73g"
            "ciXroIduLyJK6dpmjimogvVN85RWPsyoNcpaSPIalVYxhuNX3h6SIW+iAQCWw1ct2hv+/g7nRwvSFjdJtGWfCc5MnchJLBvGQcg2le"
            "5SND7dqncqdgyVxcJCFX9+ER/BAoGBALrv8daOB/14o/vyN2zYVklFk26gz8G8zcgNlaIeGyxFiIheJ9Pp6Nr96ceUEirGtpBsb7bd"
            "x+hUAbF+a6qeHOHe6g9fqweo1GDow1rObeUadcTZbotDfe0ShoyBioVwrVw7MPgVFxklbKfK4zqPmq5hpuNukYjhlCG/mlTU56Ie";

    constexpr string_view rsa_modulus_b64 =
            "5hxXarjm4zLqdDu1LVajjat2z_P7XwEnHyv3DfCXp9trLV9vnQHg089VWs2lMMdVhiiznUO0WTmOO7CsRISlsdjj3qEVU8h8kD7d"
            "gT2FBKdbD7RAvs8ITgt52FWNNK_yBqqtIiC7DdgezKGv38_Rc8uBsVFFVykbYCCwcqSvCLISlAvNAfQ-Y9C9Dy_JeevtIdISm0wJ"
            "3U-eYSqgZUB7BXrPWNKq_-lTGlHiYZ-9PkuzKpdiP6nhOxxAdICWIctzzLRnk3gUU_ZzvYs_OSbTOFi2eScW3eJhw4GJCgtCbv-I"
            "gkr1vj9UUC1DK7oW9riBcC59R3j1iXotCbuUacZxHw";

    constexpr string_view rsa_exponent_b64 = "AQAB";

    optional<rsa_private_key> load_rsa_private_key() {
        const byte_vector der = base64::decode(rsa_private_pkcs8_b64);
        return rsa_private_key::parse(der.view());
    }

    string make_rs256(const rsa_private_key& key, const string& payload, const string& kid) {
        const string header = R"({"alg":"RS256","kid":")" + kid + R"("})";
        const string signing = b64url(header.view()) + "." + b64url(payload.view());
        const byte_vector digest = SHA256::hash(bytes_of(signing.view()));
        const byte_vector signature = key.sign_pkcs1(digest_algorithm::sha256, digest.view());
        const string_view signature_view(reinterpret_cast<const char*>(signature.data()), signature.size());
        return signing + "." + b64url(signature_view);
    }

    string rsa_jwks_json() {
        return R"({"keys":[{"kty":"RSA","kid":"rsa-1","alg":"RS256","use":"sig","n":")" + string(rsa_modulus_b64) +
               R"(","e":")" + string(rsa_exponent_b64) + R"("}]})";
    }

    string rsa_id_token(const rsa_private_key& key, const string& nonce, const string& subject,
                        const int64_t expires_at, const string& extra_claims = {}) {
        string payload = R"({"iss":"https://issuer.example","aud":"client-id","sub":")" + subject + R"(","nonce":")" +
                         nonce + R"(","exp":)" + to_string(expires_at);
        if (!extra_claims.empty()) {
            payload += "," + extra_claims;
        }
        payload += "}";
        return make_rs256(key, payload, "rsa-1");
    }

    string http_response_text(const string& status, const string& body) {
        return "HTTP/1.1 " + status +
               "\r\nContent-Type: application/json\r\nContent-Length: " + to_string(body.size()) +
               "\r\nConnection: close\r\n\r\n" + body;
    }

    class loopback_http_server {
    public:
        loopback_http_server() {
            acceptor_.open(ip_address::loopback());
            acceptor_.set_nonblocking(true);
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~loopback_http_server() {
            stop();
            acceptor_.close();
        }

        loopback_http_server(const loopback_http_server&) = delete;
        loopback_http_server& operator=(const loopback_http_server&) = delete;

        NEFORCE_NODISCARD string base_url() const { return "http://127.0.0.1:" + to_string(port_.value()) + "/"; }

        void respond(const string& response) {
            stop();
            request_.clear();
            worker_ = thread([this, response] { serve(response); });
        }

        NEFORCE_NODISCARD string request() {
            stop();
            return request_;
        }

        void stop() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

    private:
        static string read_request(tcp_socket& socket) {
            string request;
            char buffer[512];
            while (request.find("\r\n\r\n") == string::npos) {
                const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (received <= 0) {
                    return request;
                }
                request.append(buffer, static_cast<size_t>(received));
            }
            const size_t head_end = request.find("\r\n\r\n");
            size_t content_length = 0;
            const size_t length_pos = request.find("Content-Length: ");
            if (length_pos != string::npos && length_pos < head_end) {
                for (size_t i = length_pos + 16; i < head_end; ++i) {
                    const char chr = request[i];
                    if (chr < '0' || chr > '9') {
                        break;
                    }
                    content_length = content_length * 10 + static_cast<size_t>(chr - '0');
                }
            }
            const size_t expected = head_end + 4 + content_length;
            while (request.size() < expected) {
                const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (received <= 0) {
                    break;
                }
                request.append(buffer, static_cast<size_t>(received));
            }
            return request;
        }

        void serve(const string& response) {
            try {
                for (int attempt = 0; attempt < 3000; ++attempt) {
                    auto accepted = acceptor_.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for(milliseconds(1));
                        continue;
                    }
                    tcp_socket socket = move(*accepted);
                    request_ = read_request(socket);
                    socket.send_all(memory_view<const char>(response.data(), response.size()));
                    socket.close();
                    return;
                }
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
        }

        tcp_acceptor acceptor_;
        ports port_{0u};
        thread worker_;
        string request_;
    };

    struct oidc_login_result {
        string state;
        string nonce;
        string cookie;
    };

    oidc_login_result login_via_filter(oidc_filter& filter, const oidc_config& config) {
        oidc_login_result result;
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        http_response response;
        if (!filter.begin_login(request, response)) {
            return result;
        }
        const auto params = query_params(response.redirect_url);
        const auto state = params.find("state");
        if (state != params.end()) {
            result.state = state->second;
        }
        const auto nonce = params.find("nonce");
        if (nonce != params.end()) {
            result.nonce = nonce->second;
        }
        result.cookie = cookie_value(response, config.cookie_name);
        return result;
    }

    http_request callback_for_login(const oidc_config& config, const oidc_login_result& login, const string& code) {
        http_request request;
        request.method = http_method::GET();
        request.path = config.callback_path;
        request.query = "state=" + url::encode_form(login.state.view()) + "&code=" + url::encode_form(code.view());
        if (!login.cookie.empty()) {
            request.set_cookie(config.cookie_name, login.cookie);
        }
        return request;
    }

    struct refresh_exchange_result {
        bool ok{false};
        string request;
        string access_token;
    };

    refresh_exchange_result run_refresh_exchange(const oidc_config& base, const string& status, const string& body) {
        refresh_exchange_result result;
        loopback_http_server server;
        oidc_config config = base;
        config.token_endpoint = server.base_url() + "token";
        oidc_filter filter(config);
        http_session session;
        session.set("oidc.refresh_token", "refresh-1");
        http_request request;
        request.method = http_method::GET();
        request.path = "/protected";
        request.session = &session;
        server.respond(http_response_text(status, body));
        result.ok = filter.refresh(request);
        result.request = server.request();
        result.access_token = string(session.get("oidc.access_token"));
        return result;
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
                to_string(timestamp::now().to_int64() + 3600) + R"(,"nonce":")" + expected_nonce + R"("})";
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
                                   R"(","sub":"alice","exp":)" + to_string(timestamp::now().to_int64() + 3600) +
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
    session.set("oidc.expires_at", to_string(timestamp::now().to_int64() - 120));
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
    session.set("oidc.expires_at", to_string(timestamp::now().to_int64() + 3600));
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
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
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
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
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
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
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
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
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
        EXPECT_FALSE(filter.is_authenticated(request));
        session.set("oidc.expires_at", "0");
        EXPECT_FALSE(filter.is_authenticated(request));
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
        session.set("oidc.expires_at", to_string(timestamp::now().to_int64() + 3600));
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
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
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

TEST(OidcAdditional, StateCookieDecodeFailuresAndTruncatedPayload) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    {
        http_request request = callback_request(config, "state=s&code=c", "!!!.!!!");
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Invalid OIDC state cookie");
    }
    {
        string payload;
        payload.push_back(1);
        for (int i = 0; i < 8; ++i) {
            payload.push_back('\0');
        }
        for (int i = 0; i < 4; ++i) {
            payload.push_back(static_cast<char>(0xFF));
        }
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, "client-secret"));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response));
        EXPECT_EQ(response.body, "Malformed OIDC state");
    }
}

TEST(OidcAdditional, CallbackErrorWithoutSessionClearsStateCookie) {
    oidc_config config = base_config();
    oidc_filter filter(config);
    http_request request = callback_request(config, "error=access_denied", "");
    http_response response;
    EXPECT_FALSE(filter.handle_callback(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    EXPECT_EQ(response.body, "OIDC authorization failed");
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_EQ(response.cookies.back().name.to_string(), config.cookie_name);
    EXPECT_EQ(response.cookies.back().max_age.count(), 0);
}

TEST(OidcAdditional, SetIdTokenSecretAndCallbackWithoutSession) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
    oidc_config config = base_config();
    config.id_token_hs256_secret.clear();
    oidc_filter filter(config);
    filter.set_id_token_secret("set-secret");
    filter.set_token_exchanger([&](const oidc_token_request& request) -> optional<oidc_token_result> {
        EXPECT_EQ(request.code, "code-1");
        EXPECT_EQ(request.code_verifier, "verifier-1");
        oidc_token_result result;
        result.access_token = "access-1";
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("set-secret", "https://issuer.example", "client-id", "sub-1", "nonce-1",
                                        static_cast<int64_t>(now) + 3600);
        return result;
    });
    const string payload = state_payload(now + 300, "state-1", "nonce-1", "verifier-1", "/after");
    http_request request =
            callback_request(config, "state=state-1&code=code-1", state_cookie(payload, "client-secret"));
    http_response response;
    EXPECT_FALSE(filter.handle_callback(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
    EXPECT_EQ(response.body, "OIDC id_token validation failed");
}

TEST(OidcAdditional, CookieSecretCustomNameAndCallbackPath) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
    oidc_config config = base_config();
    config.cookie_secret = "cookie-secret";
    config.cookie_name = "custom-state";
    config.callback_path = "/auth/cb";
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    string nonce;
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "access";
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("hs-secret", "https://issuer.example", "client-id", "sub", nonce,
                                        static_cast<int64_t>(now) + 3600);
        return result;
    });

    http_request login;
    login.method = http_method::GET();
    login.path = "/protected";
    login.query = "x=1";
    http_response login_response;
    ASSERT_TRUE(filter.begin_login(login, login_response));
    auto params = query_params(login_response.redirect_url);
    ASSERT_FALSE(params["state"].empty());
    ASSERT_FALSE(params["nonce"].empty());
    nonce = params["nonce"];
    const string cookie = cookie_value(login_response, "custom-state");
    ASSERT_FALSE(cookie.empty());

    {
        const string payload = state_payload(now + 300, params["state"], nonce, "", "/protected?x=1");
        http_request wrong = callback_request(config, "state=" + url::encode_form(params["state"].view()) + "&code=c",
                                              state_cookie(payload, "client-secret"));
        http_session session;
        wrong.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(wrong, response));
        EXPECT_EQ(response.body, "Invalid OIDC state cookie");
    }
    {
        http_session session;
        http_request callback =
                callback_request(config, "state=" + url::encode_form(params["state"].view()) + "&code=c", cookie);
        callback.session = &session;
        http_response response;
        ASSERT_TRUE(filter.handle_callback(callback, response));
        EXPECT_EQ(response.redirect_url, "/protected?x=1");
        EXPECT_EQ(session.get("oidc.access_token"), "access");
    }
}

TEST(OidcAdditional, RandomCookieKeyRoundTrip) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
    oidc_config config = base_config();
    config.client_secret.clear();
    config.cookie_secret.clear();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    string nonce;
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "access-random";
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("hs-secret", "https://issuer.example", "client-id", "sub-random", nonce,
                                        static_cast<int64_t>(now) + 3600);
        return result;
    });

    http_request login;
    login.method = http_method::GET();
    login.path = "/protected";
    http_response login_response;
    ASSERT_TRUE(filter.begin_login(login, login_response));
    auto params = query_params(login_response.redirect_url);
    ASSERT_FALSE(params["nonce"].empty());
    nonce = params["nonce"];
    const string cookie = cookie_value(login_response, config.cookie_name);
    ASSERT_FALSE(cookie.empty());

    http_session session;
    http_request callback =
            callback_request(config, "state=" + url::encode_form(params["state"].view()) + "&code=c", cookie);
    callback.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(callback, response));
    EXPECT_EQ(response.redirect_url, "/protected");
    EXPECT_EQ(session.get("oidc.access_token"), "access-random");
}

TEST(OidcHttp, CallbackTokenExchangeOverLoopback) {
    const int64_t now = timestamp::now().to_int64();
    loopback_http_server server;
    oidc_config config = base_config();
    config.token_endpoint = server.base_url() + "token";
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    ASSERT_FALSE(login.nonce.empty());
    ASSERT_FALSE(login.cookie.empty());
    const string id_token =
            oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-http", login.nonce, now + 3600,
                          R"("email":"http@example.com","name":"Http User","roles":["admin","user"])");
    const string body =
            R"({"access_token":"access-http","token_type":"Bearer","expires_in":3600,"refresh_token":"refresh-http","id_token":")" +
            id_token + R"("})";
    server.respond(http_response_text("200 OK", body));
    http_session session;
    http_request callback = callback_for_login(config, login, "code-http");
    callback.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(callback, response));
    const string request_text = server.request();
    EXPECT_TRUE(request_text.starts_with("POST /token HTTP/1.1\r\n"));
    EXPECT_NE(request_text.find("grant_type=authorization_code"), string::npos);
    EXPECT_NE(request_text.find("code=code-http"), string::npos);
    EXPECT_NE(request_text.find("code_verifier="), string::npos);
    EXPECT_NE(request_text.find("Authorization: Basic "), string::npos);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 302u);
    EXPECT_EQ(response.redirect_url, "/protected");
    EXPECT_EQ(session.get("oidc.access_token"), "access-http");
    EXPECT_EQ(session.get("oidc.id_token"), id_token);
    EXPECT_EQ(session.get("oidc.refresh_token"), "refresh-http");
    EXPECT_EQ(session.get("oidc.subject"), "sub-http");
    EXPECT_EQ(session.get("oidc.email"), "http@example.com");
    EXPECT_EQ(session.get("oidc.name"), "Http User");
    EXPECT_EQ(session.get("oidc.roles"), "admin,user");
    EXPECT_FALSE(session.get("oidc.expires_at").empty());
}

TEST(OidcHttp, CallbackWithoutPkceOmitsCodeVerifier) {
    const int64_t now = timestamp::now().to_int64();
    loopback_http_server server;
    oidc_config config = base_config();
    config.token_endpoint = server.base_url() + "token";
    config.id_token_hs256_secret = "hs-secret";
    config.enable_pkce = false;
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    const string id_token =
            oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-pkce-off", login.nonce, now + 3600);
    const string body = R"({"access_token":"access-pkce-off","expires_in":3600,"id_token":")" + id_token + R"("})";
    server.respond(http_response_text("200 OK", body));
    http_session session;
    http_request callback = callback_for_login(config, login, "code-pkce-off");
    callback.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(callback, response));
    const string request_text = server.request();
    EXPECT_EQ(request_text.find("code_verifier="), string::npos);
    EXPECT_EQ(session.get("oidc.access_token"), "access-pkce-off");
}

TEST(OidcHttp, RefreshTokenExchangeResponseShapes) {
    const int64_t now = timestamp::now().to_int64();
    oidc_config base = base_config();
    {
        const auto run = run_refresh_exchange(base, "200 OK", R"({"access_token":"refreshed","expires_in":"3600"})");
        EXPECT_TRUE(run.ok);
        EXPECT_EQ(run.access_token, "refreshed");
        EXPECT_NE(run.request.find("grant_type=refresh_token"), string::npos);
        EXPECT_NE(run.request.find("refresh_token=refresh-1"), string::npos);
        EXPECT_NE(run.request.find("Authorization: Basic "), string::npos);
    }
    {
        oidc_config config = base;
        config.id_token_hs256_secret = "hs-secret";
        const string id_token =
                oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-refresh-id", "", now + 3600);
        const auto run = run_refresh_exchange(config, "200 OK", R"({"id_token":")" + id_token + R"("})");
        EXPECT_TRUE(run.ok);
        EXPECT_TRUE(run.access_token.empty());
    }
    {
        oidc_config config = base;
        config.client_id.clear();
        config.client_secret.clear();
        const auto run = run_refresh_exchange(config, "200 OK", R"({"access_token":"refreshed-noclient"})");
        EXPECT_TRUE(run.ok);
        EXPECT_EQ(run.access_token, "refreshed-noclient");
        EXPECT_EQ(run.request.find("Authorization"), string::npos);
    }
    {
        oidc_config config = base;
        config.client_id.clear();
        config.client_secret = "only-secret";
        const auto run = run_refresh_exchange(config, "200 OK", R"({"access_token":"refreshed-secret"})");
        EXPECT_TRUE(run.ok);
        EXPECT_NE(run.request.find("Authorization: Basic "), string::npos);
    }
    {
        oidc_config config = base;
        config.client_secret.clear();
        const auto run = run_refresh_exchange(config, "200 OK", R"({"access_token":"refreshed-id-only"})");
        EXPECT_TRUE(run.ok);
        EXPECT_NE(run.request.find("Authorization: Basic "), string::npos);
    }
    {
        const auto run = run_refresh_exchange(base, "500 Internal Server Error", "{}");
        EXPECT_FALSE(run.ok);
        EXPECT_TRUE(run.access_token.empty());
    }
    {
        const auto run = run_refresh_exchange(base, "200 OK", "not-json");
        EXPECT_FALSE(run.ok);
    }
    {
        const auto run = run_refresh_exchange(base, "200 OK", "[]");
        EXPECT_FALSE(run.ok);
    }
    {
        const auto run = run_refresh_exchange(base, "200 OK", "{}");
        EXPECT_FALSE(run.ok);
    }
    {
        const auto run = run_refresh_exchange(
                base, "200 OK",
                R"({"access_token":"typed","id_token":5,"refresh_token":[],"token_type":"Bearer","expires_in":"bad"})");
        EXPECT_TRUE(run.ok);
        EXPECT_EQ(run.access_token, "typed");
    }
    {
        const auto run = run_refresh_exchange(base, "200 OK", R"({"access_token":1,"id_token":2})");
        EXPECT_FALSE(run.ok);
        EXPECT_TRUE(run.access_token.empty());
    }
}

TEST(OidcHttp, MissingTokenEndpointFailsCallback) {
    oidc_config config = base_config();
    config.token_endpoint.clear();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    http_session session;
    session.set("oidc.access_token", "old-access");
    http_request callback = callback_for_login(config, login, "code-missing");
    callback.session = &session;
    http_response response;
    EXPECT_FALSE(filter.handle_callback(callback, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 502u);
    EXPECT_EQ(response.body, "OIDC token exchange failed");
    EXPECT_TRUE(session.get("oidc.access_token").empty());
}

TEST(OidcHttp, FetchJwksOverLoopbackAndVerifyRs256IdToken) {
    const int64_t now = timestamp::now().to_int64();
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    loopback_http_server server;
    oidc_config config = base_config();
    config.id_token_hs256_secret.clear();
    config.jwks_uri = server.base_url() + "jwks";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "access-jwks";
        result.expires_in = seconds{3600};
        result.id_token = rsa_id_token(*key, login.nonce, "sub-jwks", now + 3600,
                                       R"("email":"jwks@example.com","name":"Jwks User")");
        return result;
    });
    server.respond(http_response_text("200 OK", rsa_jwks_json()));
    http_session session;
    http_request callback = callback_for_login(config, login, "code-jwks");
    callback.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(callback, response));
    const string request_text = server.request();
    EXPECT_TRUE(request_text.starts_with("GET /jwks HTTP/1.1\r\n"));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 302u);
    EXPECT_EQ(session.get("oidc.access_token"), "access-jwks");
    EXPECT_EQ(session.get("oidc.subject"), "sub-jwks");
    EXPECT_EQ(session.get("oidc.email"), "jwks@example.com");
    EXPECT_EQ(session.get("oidc.name"), "Jwks User");
}

TEST(OidcHttp, SetJwksVerifiesAndRejectsIdTokens) {
    const int64_t now = timestamp::now().to_int64();
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    const auto jwks = http_jwks::parse(rsa_jwks_json().view());
    ASSERT_TRUE(jwks.has_value());
    {
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        config.jwks_uri.clear();
        oidc_filter filter(config);
        filter.set_jwks(*jwks);
        const auto login = login_via_filter(filter, config);
        ASSERT_FALSE(login.state.empty());
        filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "access-set";
            result.expires_in = seconds{3600};
            result.id_token = rsa_id_token(*key, login.nonce, "sub-set", now + 3600);
            return result;
        });
        http_session session;
        http_request callback = callback_for_login(config, login, "code-set");
        callback.session = &session;
        http_response response;
        ASSERT_TRUE(filter.handle_callback(callback, response));
        EXPECT_EQ(session.get("oidc.subject"), "sub-set");
    }
    {
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        config.jwks_uri.clear();
        oidc_filter filter(config);
        filter.set_jwks(*jwks);
        const auto login = login_via_filter(filter, config);
        ASSERT_FALSE(login.state.empty());
        filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "access-bad";
            result.expires_in = seconds{3600};
            result.id_token = make_hs256(
                    "client-secret", R"({"iss":"https://issuer.example","aud":"client-id","sub":"sub-bad","nonce":")" +
                                             login.nonce + R"(","exp":)" + to_string(now + 3600) + "}");
            return result;
        });
        http_session session;
        http_request callback = callback_for_login(config, login, "code-bad");
        callback.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(callback, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
        EXPECT_EQ(response.body, "OIDC id_token validation failed");
        EXPECT_TRUE(session.get("oidc.access_token").empty());
    }
}

TEST(OidcHttp, FetchJwksFailuresRejectCallback) {
    const int64_t now = timestamp::now().to_int64();
    auto key = load_rsa_private_key();
    ASSERT_TRUE(key.has_value());
    {
        loopback_http_server server;
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        config.jwks_uri = server.base_url() + "jwks";
        oidc_filter filter(config);
        const auto login = login_via_filter(filter, config);
        ASSERT_FALSE(login.state.empty());
        filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "access-http-error";
            result.expires_in = seconds{3600};
            result.id_token = rsa_id_token(*key, login.nonce, "sub-error", now + 3600);
            return result;
        });
        server.respond(http_response_text("500 Internal Server Error", "{}"));
        http_session session;
        http_request callback = callback_for_login(config, login, "code-error");
        callback.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(callback, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
        EXPECT_TRUE(server.request().starts_with("GET /jwks HTTP/1.1\r\n"));
    }
    {
        loopback_http_server server;
        oidc_config config = base_config();
        config.id_token_hs256_secret.clear();
        config.jwks_uri = server.base_url() + "jwks";
        oidc_filter filter(config);
        const auto login = login_via_filter(filter, config);
        ASSERT_FALSE(login.state.empty());
        filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
            oidc_token_result result;
            result.access_token = "access-invalid-jwks";
            result.expires_in = seconds{3600};
            result.id_token = rsa_id_token(*key, login.nonce, "sub-invalid", now + 3600);
            return result;
        });
        server.respond(http_response_text("200 OK", "not-json"));
        http_session session;
        http_request callback = callback_for_login(config, login, "code-invalid");
        callback.session = &session;
        http_response response;
        EXPECT_FALSE(filter.handle_callback(callback, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
        EXPECT_TRUE(server.request().starts_with("GET /jwks HTTP/1.1\r\n"));
    }
}

TEST(OidcAdditional, StatePayloadTruncationBranches) {
    const uint64_t now = static_cast<uint64_t>(timestamp::now().to_int64());
    oidc_config config = base_config();
    oidc_filter filter(config);
    const string key = "client-secret";
    const string full = state_payload(now + 300, "s", "n", "v", "/");
    vector<string> payloads;
    payloads.push_back(string());
    payloads.push_back(string("\x01\x00\x00\x00\x00", 5));
    const size_t lengths[] = {11, 13, 16, 18, 22, 23, 26, 27, 28};
    for (const size_t length: lengths) {
        payloads.push_back(string(full.data(), length));
    }
    for (const auto& payload: payloads) {
        http_request request = callback_request(config, "state=s&code=c", state_cookie(payload, key));
        http_response response;
        EXPECT_FALSE(filter.handle_callback(request, response)) << payload.size();
        EXPECT_EQ(response.body, "Malformed OIDC state") << payload.size();
    }
}

TEST(OidcAdditional, IdTokenOnlyResultAndSessionStates) {
    const int64_t now = timestamp::now().to_int64();
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-id", login.nonce, now + 3600,
                                        R"("email":5,"name":["not-a-string"])");
        return result;
    });
    http_session session;
    http_request callback = callback_for_login(config, login, "code-id");
    callback.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(callback, response));
    EXPECT_TRUE(session.get("oidc.access_token").empty());
    EXPECT_FALSE(session.get("oidc.id_token").empty());
    EXPECT_EQ(session.get("oidc.subject"), "sub-id");
    EXPECT_TRUE(session.get("oidc.email").empty());
    EXPECT_TRUE(session.get("oidc.name").empty());

    http_request protected_request;
    protected_request.method = http_method::GET();
    protected_request.path = "/protected";
    protected_request.session = &session;
    EXPECT_TRUE(filter.is_authenticated(protected_request));
    EXPECT_TRUE(filter.logout(protected_request));
    EXPECT_TRUE(session.get("oidc.id_token").empty());
    EXPECT_FALSE(filter.logout(protected_request));
}

TEST(OidcSecurity, SuccessfulLoginRotatesSessionAndCsrfToken) {
    const int64_t now = timestamp::now().to_int64();
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    bool rotator_called = false;
    filter.set_session_rotator([&](http_request& request) {
        rotator_called = true;
        http_session* session = request.session.materialized();
        if (session == nullptr || session->session_id().empty()) {
            return false;
        }
        session->regenerate_id();
        return true;
    });
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "access-rotated";
        result.expires_in = seconds{3600};
        result.id_token =
                oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-rotated", login.nonce, now + 3600);
        return result;
    });
    http_session session;
    session.id = "pre-login-session";
    session.set("_csrf_token", "pre-login-csrf");
    session.set("_csrf_token_issued", "1");
    http_request request = callback_for_login(config, login, "code-rotate");
    request.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(request, response));
    EXPECT_TRUE(rotator_called);
    EXPECT_NE(session.session_id(), "pre-login-session");
    EXPECT_TRUE(session.get("_csrf_token").empty());
    EXPECT_EQ(session.get("oidc.access_token"), "access-rotated");
}

TEST(OidcSecurity, FailedSessionRotationAbortsLogin) {
    const int64_t now = timestamp::now().to_int64();
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const auto login = login_via_filter(filter, config);
    ASSERT_FALSE(login.state.empty());
    filter.set_session_rotator([](http_request&) { return false; });
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "must-not-store";
        result.expires_in = seconds{3600};
        result.id_token =
                oidc_id_token("hs-secret", config.issuer, config.client_id, "sub-fail", login.nonce, now + 3600);
        return result;
    });
    http_session session;
    session.touch();
    http_request request = callback_for_login(config, login, "code-fail-rotate");
    request.session = &session;
    http_response response;
    EXPECT_FALSE(filter.handle_callback(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    EXPECT_TRUE(session.get("oidc.access_token").empty());
}

TEST(OidcSecurity, CallbackRejectsSchemeRelativeRedirectTarget) {
    const int64_t now = timestamp::now().to_int64();
    oidc_config config = base_config();
    config.id_token_hs256_secret = "hs-secret";
    oidc_filter filter(config);
    const string payload = state_payload(now + 300, "state-evil", "nonce-evil", "", "//evil.example/phish");
    filter.set_token_exchanger([&](const oidc_token_request&) -> optional<oidc_token_result> {
        oidc_token_result result;
        result.access_token = "access";
        result.expires_in = seconds{3600};
        result.id_token = oidc_id_token("hs-secret", config.issuer, config.client_id, "sub", "nonce-evil", now + 3600);
        return result;
    });
    http_session session;
    http_request request =
            callback_request(config, "state=state-evil&code=code-evil", state_cookie(payload, "client-secret"));
    request.session = &session;
    http_response response;
    ASSERT_TRUE(filter.handle_callback(request, response));
    EXPECT_EQ(response.redirect_url, "/");
}

TEST(OidcSecurity, StableCookieKeyAndBindSessionRotatorHelper) {
    oidc_config ephemeral = base_config();
    ephemeral.cookie_secret.clear();
    ephemeral.client_secret.clear();
    oidc_filter ephemeral_filter(ephemeral);
    EXPECT_FALSE(ephemeral_filter.has_stable_cookie_key());
    http_request login_request;
    login_request.method = http_method::GET();
    login_request.path = "/protected";
    http_response login_response;
    EXPECT_TRUE(ephemeral_filter.begin_login(login_request, login_response));

    oidc_config strict = ephemeral;
    strict.require_stable_cookie_secret = true;
    oidc_filter strict_filter(strict);
    EXPECT_FALSE(strict_filter.has_stable_cookie_key());
    http_request strict_request;
    strict_request.method = http_method::GET();
    strict_request.path = "/protected";
    http_response strict_response;
    EXPECT_FALSE(strict_filter.begin_login(strict_request, strict_response));
    EXPECT_EQ(static_cast<uint16_t>(strict_response.status), 500u);

    oidc_config stable = base_config();
    stable.cookie_secret = "explicit-cookie-secret";
    oidc_filter stable_filter(stable);
    EXPECT_TRUE(stable_filter.has_stable_cookie_key());
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    stable_filter.bind_session_rotator(server);
}
