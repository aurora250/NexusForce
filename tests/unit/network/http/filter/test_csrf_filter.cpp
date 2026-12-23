#include <NeForce/network/http/filter/csrf_filter.hpp>
#include <gtest/gtest.h>
#include "../../../../helper/http_helpers.hpp"
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;

class CsrfFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CsrfFilterTest, GetRequestBypassesCsrf) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::GET();
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, HeadRequestBypassesCsrf) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::HEAD();
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, OptionsRequestBypassesCsrf) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::OPTIONS();
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, PostWithoutTokenIsBlocked) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::POST();
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 403u);
}

TEST_F(CsrfFilterTest, PostWithHeaderTokenPasses) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::POST();

    http_request get_req;
    get_req.method = http_method::GET();
    http_response get_resp;
    filter.pre_filter(get_req, get_resp);
    string cookie_token;
    for (auto& c: get_resp.cookies) {
        if (c.name.cookie_name() == "XSRF-TOKEN") {
            cookie_token = c.value;
        }
    }
    EXPECT_FALSE(cookie_token.empty());

    req.cookies["XSRF-TOKEN"] = cookie_token;
    req.set_header("X-CSRF-Token", cookie_token);

    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, TokenMismatchIsBlocked) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::POST();
    req.cookies["XSRF-TOKEN"] = "valid-token";
    req.set_header("X-CSRF-Token", "wrong-token");

    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 403u);
}

TEST_F(CsrfFilterTest, PutMethodIsValidated) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::PUT();
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, DeleteMethodIsValidated) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::DELETE();
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, PatchMethodIsValidated) {
    csrf_filter filter;
    http_request req;
    req.method = http_method::PATCH();
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
}

TEST_F(CsrfFilterTest, DisabledFilterBypasses) {
    csrf_filter filter;
    filter.enabled = false;

    http_request req;
    req.method = http_method::POST();
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST(CsrfStandards, RejectsInvalidTokenAndAcceptsRotatedToken) {
    csrf_filter filter;
    http_session session;
    session.id = "session-1";
    const string first = filter.rotate_token(session);
    ASSERT_FALSE(first.empty());

    auto request = make_request(http_method::POST(), "/account");
    request.session = &session;
    request.set_header("X-CSRF-Token", "not-the-token");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);

    request.set_header("X-CSRF-Token", first);
    http_response valid_response;
    EXPECT_TRUE(filter.pre_filter(request, valid_response));
}

TEST(CsrfStandards, ValidatesAllStateChangingMethods) {
    csrf_filter filter;
    http_session session;
    session.id = "session-methods";
    const string token = filter.rotate_token(session);

    for (const auto& method: {http_method::POST(), http_method::PUT(), http_method::PATCH(), http_method::DELETE()}) {
        auto request = make_request(method, "/resource");
        request.session = &session;
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }

    auto get_request = make_request(http_method::GET(), "/resource");
    http_response get_response;
    EXPECT_TRUE(filter.pre_filter(get_request, get_response));
}

TEST(CsrfStandards, RotateTokenInvalidatesPreviousToken) {
    csrf_filter filter;
    http_session session;
    session.id = "session-rotate";
    const string first = filter.rotate_token(session);
    const string second = filter.rotate_token(session);
    EXPECT_NE(first, second);

    auto request = make_request(http_method::POST(), "/rotate");
    request.session = &session;
    request.set_header("X-CSRF-Token", first);
    http_response stale_response;
    EXPECT_FALSE(filter.pre_filter(request, stale_response));

    request.set_header("X-CSRF-Token", second);
    http_response fresh_response;
    EXPECT_TRUE(filter.pre_filter(request, fresh_response));
}

TEST(CsrfStandards, ReadsUrlEncodedBodyTokenOnPut) {
    csrf_filter filter;
    http_session session;
    session.id = "session-body";
    const string token = filter.rotate_token(session);

    auto request = make_request(http_method::PUT(), "/profile");
    request.session = &session;
    request.set_header("Content-Type", "application/x-www-form-urlencoded");
    request.body = "_csrf=" + token;
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
}

TEST(CsrfStandards, CookieIsSecureOnlyOverHttps) {
    csrf_filter filter;
    http_request plain = make_request(http_method::GET(), "/");
    http_response plain_response;
    filter.pre_filter(plain, plain_response);
    ASSERT_EQ(plain_response.cookies.size(), 1u);
    EXPECT_FALSE(plain_response.cookies.back().secure);

    http_request secure = make_request(http_method::GET(), "/");
    secure.secure_transport = true;
    http_response secure_response;
    filter.pre_filter(secure, secure_response);
    ASSERT_EQ(secure_response.cookies.size(), 1u);
    EXPECT_TRUE(secure_response.cookies.back().secure);
}

TEST(CsrfStandards, HostPrefixForcesSecureCookie) {
    csrf_filter filter;
    filter.use_host_prefix = true;
    http_request request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.pre_filter(request, response);
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_TRUE(response.cookies.back().name.to_string().starts_with("__Host-"));
    EXPECT_TRUE(response.cookies.back().secure);
}

TEST(CsrfStandards, OptionalSameOriginEnforcement) {
    csrf_filter filter;
    filter.enforce_same_origin = true;
    http_session session;
    session.id = "session-origin";
    const string token = filter.rotate_token(session);

    auto cross_origin = make_request(http_method::POST(), "/account");
    cross_origin.secure_transport = true;
    cross_origin.session = &session;
    cross_origin.set_header("Host", "example.com");
    cross_origin.set_header("Origin", "https://evil.example");
    cross_origin.set_header("X-CSRF-Token", token);
    http_response rejected;
    EXPECT_FALSE(filter.pre_filter(cross_origin, rejected));
    EXPECT_EQ(static_cast<uint16_t>(rejected.status), 403u);

    auto same_origin = make_request(http_method::POST(), "/account");
    same_origin.secure_transport = true;
    same_origin.session = &session;
    same_origin.set_header("Host", "example.com");
    same_origin.set_header("Origin", "https://example.com");
    same_origin.set_header("X-CSRF-Token", token);
    http_response accepted;
    EXPECT_TRUE(filter.pre_filter(same_origin, accepted));
}

TEST(CsrfExtra, ReadsFormDataAndUrlEncodedBodyFields) {
    csrf_filter filter;
    http_session session;
    session.id = "session-form";
    const string token = filter.rotate_token(session);

    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.form_data["_csrf"] = token;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = "a=1&_csrf=" + token;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded; charset=utf-8");
        request.body = "_csrf=" + token + "&b=2";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = "a=1&_c%73rf=" + token;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = "a=1&b=2";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = "_csrf";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = "plain body";
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
    }
}

TEST(CsrfExtra, CustomFieldNamesAndHostPrefixAlreadyPresent) {
    csrf_filter filter;
    filter.use_host_prefix = true;
    filter.cookie_name = "__Host-CUSTOM";
    filter.form_field_name = "token";
    http_session session;
    session.id = "session-custom";
    const string token = filter.rotate_token(session);

    auto request = make_request(http_method::POST(), "/submit");
    request.session = &session;
    request.set_header("Content-Type", "application/x-www-form-urlencoded");
    request.body = "token=" + token;
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_EQ(response.cookies.back().name.to_string(), "__Host-CUSTOM");
    EXPECT_TRUE(response.cookies.back().secure);
    EXPECT_EQ(filter.name(), "csrf_filter");
}

TEST(CsrfExtra, SessionTokenLifecycleAndExpiry) {
    csrf_filter filter;
    http_session session;
    session.id = "session-life";

    {
        auto request = make_request(http_method::GET(), "/");
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        ASSERT_EQ(response.cookies.size(), 1u);
        const string token = session.get("_csrf_token");
        EXPECT_FALSE(token.empty());
        EXPECT_EQ(response.cookies.back().value, token);
        EXPECT_FALSE(session.get("_csrf_token_issued").empty());
    }
    {
        filter.token_max_age = seconds{0};
        auto request = make_request(http_method::GET(), "/");
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.cookies.back().value, session.get("_csrf_token"));
    }
    {
        filter.token_max_age = seconds{3600};
        session.set("_csrf_token", "stale-token");
        session.set("_csrf_token_issued", "not-a-timestamp");
        auto request = make_request(http_method::GET(), "/");
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_NE(response.cookies.back().value, "stale-token");
        EXPECT_EQ(response.cookies.back().value, session.get("_csrf_token"));
    }
    {
        filter.token_max_age = seconds{1};
        session.set("_csrf_token", "expired-token");
        session.set("_csrf_token_issued", "0");
        auto request = make_request(http_method::GET(), "/");
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_NE(response.cookies.back().value, "expired-token");
        filter.token_max_age = seconds{3600};
    }
    {
        session.set("_csrf_token", "kept-token");
        session.set("_csrf_token_issued", "");
        auto request = make_request(http_method::GET(), "/");
        request.session = &session;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.cookies.back().value, "kept-token");
    }
}

TEST(CsrfExtra, DoubleSubmitCookieReuseAndMismatchedLengths) {
    {
        csrf_filter filter;
        auto request = make_request(http_method::GET(), "/");
        request.cookies["XSRF-TOKEN"] = "existing-token";
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        ASSERT_EQ(response.cookies.size(), 1u);
        EXPECT_EQ(response.cookies.back().value, "existing-token");
        EXPECT_EQ(response.cookies.back().path, "/");
    }
    {
        csrf_filter filter;
        http_session session;
        session.id = "s";
        const string valid = filter.rotate_token(session);
        auto request = make_request(http_method::POST(), "/x");
        request.session = &session;
        request.set_header("X-CSRF-Token", valid + "x");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        request.set_header("X-CSRF-Token", valid.substr(0, valid.size() - 1));
        http_response short_response;
        EXPECT_FALSE(filter.pre_filter(request, short_response));
    }
}

TEST(CsrfExtra, SameOriginRefererValidation) {
    csrf_filter filter;
    filter.enforce_same_origin = true;
    http_session session;
    session.id = "session-referer";
    const string token = filter.rotate_token(session);

    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "http://example.com/page");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "http://example.com");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "example.com/page");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.set_header("Host", "example.com");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.secure_transport = true;
        request.set_header("Host", "example.com");
        request.set_header("Origin", "https://example.com");
        request.set_header("Referer", "https://evil.example/page");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
}

TEST(CsrfAdditional, MalformedUrlEncodedValuesAreRejected) {
    csrf_filter filter;
    http_session session;
    session.id = "session-malfomed";
    const string token = filter.rotate_token(session);
    const string bodies[] = {"_c%ZZrf=" + token, "_csrf=%ZZ", "_csrf="};
    for (const auto& body: bodies) {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = body;
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    }
}

TEST(CsrfAdditional, EmptyUrlEncodedPairsAreSkipped) {
    csrf_filter filter;
    http_session session;
    session.id = "session-empty-pairs";
    const string token = filter.rotate_token(session);
    const string bodies[] = {"&&_csrf=" + token, "x=1&&_csrf=" + token, "_csrf=" + token + "&broken"};
    for (const auto& body: bodies) {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.set_header("Content-Type", "application/x-www-form-urlencoded");
        request.body = body;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
}

TEST(CsrfAdditional, SecureRefererMustUseHttpsScheme) {
    csrf_filter filter;
    filter.enforce_same_origin = true;
    http_session session;
    session.id = "session-secure-referer";
    const string token = filter.rotate_token(session);

    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.secure_transport = true;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "https://example.com/path");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.secure_transport = true;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "https://EXAMPLE.com");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
    {
        auto request = make_request(http_method::POST(), "/account");
        request.session = &session;
        request.secure_transport = true;
        request.set_header("Host", "example.com");
        request.set_header("Referer", "http://example.com/path");
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
        EXPECT_EQ(response.body, "CSRF origin validation failed");
    }
}

TEST(CsrfAdditional, HeaderTokenTakesPrecedenceOverFormToken) {
    csrf_filter filter;
    http_session session;
    session.id = "session-precedence";
    const string token = filter.rotate_token(session);

    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.form_data["_csrf"] = token;
        request.set_header("X-CSRF-Token", "wrong-token");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    }
    {
        auto request = make_request(http_method::POST(), "/submit");
        request.session = &session;
        request.form_data["_csrf"] = "wrong-token";
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
}

TEST(CsrfAdditional, TraceBypassesValidationButStillSetsCookie) {
    csrf_filter filter;
    auto request = make_request(http_method::TRACE(), "/submit");
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_EQ(response.cookies.back().name.to_string(), "XSRF-TOKEN");
    EXPECT_FALSE(response.cookies.back().value.empty());
}

TEST(CsrfSecurity, SecureProductionDefaults) {
    csrf_filter filter;
    EXPECT_TRUE(filter.use_host_prefix);
    EXPECT_TRUE(filter.enforce_same_origin);
    http_request request = make_request(http_method::GET(), "/");
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_EQ(response.cookies.back().name.to_string(), "XSRF-TOKEN");
    EXPECT_FALSE(response.cookies.back().secure);
    EXPECT_EQ(response.cookies.back().path, "/");
    EXPECT_FALSE(response.cookies.back().domain.size());
    EXPECT_TRUE(response.cookies.back().http_only == false);

    http_request secure = make_request(http_method::GET(), "/");
    secure.secure_transport = true;
    http_response secure_response;
    EXPECT_TRUE(filter.pre_filter(secure, secure_response));
    ASSERT_EQ(secure_response.cookies.size(), 1u);
    EXPECT_EQ(secure_response.cookies.back().name.to_string(), "__Host-XSRF-TOKEN");
    EXPECT_TRUE(secure_response.cookies.back().secure);
}

TEST(CsrfSecurity, TrustedProxySchemeIsUsedForOriginCheckAndCookie) {
    csrf_filter filter;
    filter.use_host_prefix = false;
    http_session session;
    session.id = "session-proxy";
    const string token = filter.rotate_token(session);
    auto request = make_request(http_method::POST(), "/account");
    request.session = &session;
    request.trust_forwarded_headers = true;
    request.set_header("Host", "example.com");
    request.set_header("Origin", "https://example.com");
    request.set_header("X-Forwarded-Proto", "https");
    request.set_header("X-CSRF-Token", token);
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_TRUE(response.cookies.back().secure);
}

TEST(CsrfSecurity, MultipartTokenIsAcceptedForPutAndPatch) {
    csrf_filter filter;
    http_session session;
    session.id = "session-multipart";
    const string token = filter.rotate_token(session);
    const string boundary = "----NexusForceBoundary";
    const string body = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"_csrf\"\r\n\r\n" + token +
                        "\r\n--" + boundary + "--\r\n";
    for (const auto& method: {http_method::PUT(), http_method::PATCH()}) {
        auto request = make_request(method, "/account");
        request.session = &session;
        request.set_header("Content-Type", "multipart/form-data; boundary=" + boundary);
        request.body = body;
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }
}
