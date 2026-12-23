#include <NeForce/network/http/filter/http_security.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;

class SecurityHeadersFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SecurityHeadersFilterTest, AllHeadersInjectedByDefault) {
    security_headers_filter filter;
    http_request req;
    req.secure_transport = true;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_EQ(resp.header("Strict-Transport-Security"), "max-age=31536000; includeSubDomains");
    EXPECT_EQ(resp.header("X-Frame-Options"), "DENY");
    EXPECT_EQ(resp.header("X-Content-Type-Options"), "nosniff");
    EXPECT_EQ(resp.header("Content-Security-Policy"), "default-src 'self'");
    EXPECT_TRUE(resp.header("X-XSS-Protection").empty());
    EXPECT_EQ(resp.header("Referrer-Policy"), "strict-origin-when-cross-origin");
    EXPECT_EQ(resp.header("Permissions-Policy"), "geolocation=(), microphone=(), camera=()");
}

TEST_F(SecurityHeadersFilterTest, DisabledHeaderNotInjected) {
    security_headers_filter filter;
    filter.enable_hsts = false;
    filter.enable_frame_options = false;
    filter.enable_csp = false;

    http_request req;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_TRUE(resp.header("Strict-Transport-Security").empty());
    EXPECT_TRUE(resp.header("X-Frame-Options").empty());
    EXPECT_TRUE(resp.header("Content-Security-Policy").empty());
    EXPECT_EQ(resp.header("X-Content-Type-Options"), "nosniff");
}

TEST_F(SecurityHeadersFilterTest, HstsPreloadEnabled) {
    security_headers_filter filter;
    filter.hsts_preload = true;
    filter.hsts_max_age = seconds{63072000};

    http_request req;
    req.secure_transport = true;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_TRUE(resp.header("Strict-Transport-Security").contains("preload"));
    EXPECT_TRUE(resp.header("Strict-Transport-Security").contains("63072000"));
}

TEST_F(SecurityHeadersFilterTest, CustomCspValue) {
    security_headers_filter filter;
    filter.csp_value = "default-src 'self'; script-src 'self' cdn.example.com";

    http_request req;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_EQ(resp.header("Content-Security-Policy"), "default-src 'self'; script-src 'self' cdn.example.com");
}

TEST_F(SecurityHeadersFilterTest, XssProtectionDisabledByDefault) {
    security_headers_filter filter;
    http_request req;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_TRUE(resp.header(http_key::X_XSS_Protection()).empty());
    EXPECT_TRUE(resp.header("X-XSS-Protection").empty());
}

TEST_F(SecurityHeadersFilterTest, HeaderKeysMatchHttpKeyConstants) {
    security_headers_filter filter;
    filter.enable_xss_protection = true;
    http_request req;
    req.secure_transport = true;
    http_response resp;

    filter.post_filter(req, resp);

    EXPECT_FALSE(resp.header(http_key::Strict_Transport_Security()).empty());
    EXPECT_FALSE(resp.header(http_key::X_Frame_Options()).empty());
    EXPECT_FALSE(resp.header(http_key::X_Content_Type_Options()).empty());
    EXPECT_FALSE(resp.header(http_key::Content_Security_Policy()).empty());
    EXPECT_FALSE(resp.header(http_key::X_XSS_Protection()).empty());
    EXPECT_FALSE(resp.header(http_key::Referrer_Policy()).empty());
    EXPECT_FALSE(resp.header(http_key::Permissions_Policy()).empty());
}

TEST(HstsStandards, NotEmittedOverPlainHttp) {
    security_headers_filter filter;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = false;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").empty());
}

TEST(HstsStandards, EmittedOverHttpsWithValidMaxAge) {
    security_headers_filter filter;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").contains("max-age=31536000"));
}

TEST(HstsStandards, PreloadRequiresLongMaxAgeAndSubdomains) {
    security_headers_filter filter;
    filter.hsts_preload = true;
    filter.hsts_max_age = seconds{31536000};
    filter.hsts_include_subdomains = true;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").contains("preload"));

    security_headers_filter short_lived;
    short_lived.hsts_preload = true;
    short_lived.hsts_max_age = seconds{600};
    http_response short_response;
    short_lived.post_filter(request, short_response);
    EXPECT_FALSE(short_response.header("Strict-Transport-Security").contains("preload"));

    security_headers_filter no_subdomains;
    no_subdomains.hsts_preload = true;
    no_subdomains.hsts_include_subdomains = false;
    no_subdomains.hsts_max_age = seconds{31536000};
    http_response no_subdomain_response;
    no_subdomains.post_filter(request, no_subdomain_response);
    EXPECT_FALSE(no_subdomain_response.header("Strict-Transport-Security").contains("preload"));
}

TEST(HstsStandards, NegativeMaxAgeSuppressesHeader) {
    security_headers_filter filter;
    filter.hsts_max_age = seconds{-1};
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").empty());
}

TEST(SecurityExtra, HstsSubdomainsOmittedAndZeroMaxAgeSuppressed) {
    security_headers_filter filter;
    filter.hsts_include_subdomains = false;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_EQ(response.header("Strict-Transport-Security"), "max-age=31536000");
    EXPECT_FALSE(response.header("Strict-Transport-Security").contains("includeSubDomains"));

    security_headers_filter zero_age;
    zero_age.hsts_max_age = seconds{0};
    http_response zero_response;
    zero_age.post_filter(request, zero_response);
    EXPECT_TRUE(zero_response.header("Strict-Transport-Security").empty());
}

TEST(SecurityExtra, IndividualSwitchesAndCustomValues) {
    security_headers_filter filter;
    filter.enable_hsts = false;
    filter.enable_frame_options = false;
    filter.enable_content_type_options = false;
    filter.enable_csp = true;
    filter.csp_value.clear();
    filter.enable_xss_protection = true;
    filter.enable_referrer_policy = false;
    filter.enable_permissions_policy = false;

    http_request request;
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);

    EXPECT_TRUE(response.header("Strict-Transport-Security").empty());
    EXPECT_TRUE(response.header("X-Frame-Options").empty());
    EXPECT_TRUE(response.header("X-Content-Type-Options").empty());
    EXPECT_TRUE(response.header("Content-Security-Policy").empty());
    EXPECT_EQ(response.header("X-XSS-Protection"), "1; mode=block");
    EXPECT_TRUE(response.header("Referrer-Policy").empty());
    EXPECT_TRUE(response.header("Permissions-Policy").empty());
}

TEST(SecurityExtra, CustomHeaderValuesAndPreFilter) {
    security_headers_filter filter;
    filter.frame_option_value = "SAMEORIGIN";
    filter.xss_protection_value = "0";
    filter.referrer_policy_value = "no-referrer";
    filter.permissions_policy_value = "camera=()";
    filter.enable_xss_protection = true;

    http_request request;
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(filter.name(), "security_headers_filter");
    filter.post_filter(request, response);

    EXPECT_EQ(response.header("X-Frame-Options"), "SAMEORIGIN");
    EXPECT_EQ(response.header("X-XSS-Protection"), "0");
    EXPECT_EQ(response.header("Referrer-Policy"), "no-referrer");
    EXPECT_EQ(response.header("Permissions-Policy"), "camera=()");
    filter.do_filter(request, response);
}

TEST(SecurityAdditional, HstsPreloadBoundaryAtExactlyOneYear) {
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;

    security_headers_filter just_below;
    just_below.hsts_preload = true;
    just_below.hsts_max_age = seconds{31535999};
    http_response below_response;
    just_below.post_filter(request, below_response);
    EXPECT_TRUE(below_response.header("Strict-Transport-Security").contains("max-age=31535999"));
    EXPECT_FALSE(below_response.header("Strict-Transport-Security").contains("preload"));

    security_headers_filter exactly_one_year;
    exactly_one_year.hsts_preload = true;
    exactly_one_year.hsts_max_age = seconds{31536000};
    http_response exact_response;
    exactly_one_year.post_filter(request, exact_response);
    EXPECT_TRUE(exact_response.header("Strict-Transport-Security").contains("preload"));
}

TEST(HstsStandards, TrustedProxyForwardedProtoEnablesHsts) {
    security_headers_filter filter;
    http_request request;
    request.secure_transport = false;
    request.trust_forwarded_headers = true;
    request.set_header("X-Forwarded-Proto", "https");
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").starts_with("max-age=31536000"));

    request.set_header("X-Forwarded-Proto", "http");
    http_response http_response_value;
    filter.post_filter(request, http_response_value);
    EXPECT_TRUE(http_response_value.header("Strict-Transport-Security").empty());
}
