#include <NeForce/network/http/filter/csrf_filter.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

#ifdef DELETE
#    undef DELETE
#endif

namespace {
    http_request make_request(const http_method& method, const string& path, const string& query = {}) {
        http_request request;
        request.method = method;
        request.path = path;
        request.query = query;
        request.remote_address = "127.0.0.1";
        return request;
    }
} // namespace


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
