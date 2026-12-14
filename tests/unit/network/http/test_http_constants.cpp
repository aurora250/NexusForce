#include <NeForce/network/http/http_constants.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

#ifdef DELETE
#    undef DELETE
#endif

class HttpStatusTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpStatusTest, StatusCodesHaveCorrectValues) {
    EXPECT_EQ(static_cast<uint16_t>(http_status::continue_), 100u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::switching_protocols), 101u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), 200u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::created), 201u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::no_content), 204u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::partial_content), 206u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::moved_permanent), 301u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), 302u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::see_other), 303u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::not_modified), 304u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::temporary_redirect), 307u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::permanent_redirect), 308u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::bad_request), 400u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::unauthorized), 401u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::forbidden), 403u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::not_found), 404u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::method_not_allowed), 405u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::request_timeout), 408u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::conflict), 409u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::gone), 410u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::payload_too_large), 413u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::uri_too_long), 414u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::unsupported_media_type), 415u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::range_not_satisfiable), 416u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::too_many_requests), 429u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), 500u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::not_implemented), 501u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::bad_gateway), 502u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), 503u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::gateway_timeout), 504u);
    EXPECT_EQ(static_cast<uint16_t>(http_status::http_version_not_supported), 505u);
}

TEST_F(HttpStatusTest, StatusMessageReturnsCorrectText) {
    EXPECT_EQ(http_status_message(http_status::ok), "OK");
    EXPECT_EQ(http_status_message(http_status::not_found), "Not Found");
    EXPECT_EQ(http_status_message(http_status::internal_server_error), "Internal Server Error");
    EXPECT_EQ(http_status_message(http_status::see_other), "See Other");
    EXPECT_EQ(http_status_message(http_status::conflict), "Conflict");
    EXPECT_EQ(http_status_message(http_status::gone), "Gone");
    EXPECT_EQ(http_status_message(http_status::unsupported_media_type), "Unsupported Media Type");
    EXPECT_EQ(http_status_message(http_status::range_not_satisfiable), "Range Not Satisfiable");
    EXPECT_EQ(http_status_message(http_status::not_implemented), "Not Implemented");
}

TEST_F(HttpStatusTest, FromCodeMapsCorrectly) {
    EXPECT_EQ(http_status_from_code(200), http_status::ok);
    EXPECT_EQ(http_status_from_code(404), http_status::not_found);
    EXPECT_EQ(http_status_from_code(303), http_status::see_other);
    EXPECT_EQ(http_status_from_code(409), http_status::conflict);
    EXPECT_EQ(http_status_from_code(410), http_status::gone);
    EXPECT_EQ(http_status_from_code(415), http_status::unsupported_media_type);
    EXPECT_EQ(http_status_from_code(416), http_status::range_not_satisfiable);
    EXPECT_EQ(http_status_from_code(501), http_status::not_implemented);
}

TEST_F(HttpStatusTest, UnknownCodeKeepsItsNumericValue) {
    // RFC 9110 §15: an unregistered 1xx–5xx code must not be rewritten to a
    // different reason phrase.
    EXPECT_EQ(static_cast<uint16_t>(http_status_from_code(199)), 199u);
    EXPECT_EQ(static_cast<uint16_t>(http_status_from_code(299)), 299u);
    EXPECT_EQ(static_cast<uint16_t>(http_status_from_code(399)), 399u);
    EXPECT_EQ(static_cast<uint16_t>(http_status_from_code(499)), 499u);
    EXPECT_EQ(static_cast<uint16_t>(http_status_from_code(599)), 599u);
    EXPECT_EQ(http_status_from_code(999), http_status::internal_server_error);
}

class HttpMethodTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpMethodTest, StaticMethodsHaveCorrectStrings) {
    EXPECT_EQ(http_method::GET().method(), "GET");
    EXPECT_EQ(http_method::POST().method(), "POST");
    EXPECT_EQ(http_method::HEAD().method(), "HEAD");
    EXPECT_EQ(http_method::PUT().method(), "PUT");
    EXPECT_EQ(http_method::DELETE().method(), "DELETE");
    EXPECT_EQ(http_method::OPTIONS().method(), "OPTIONS");
    EXPECT_EQ(http_method::TRACE().method(), "TRACE");
    EXPECT_EQ(http_method::CONNECT().method(), "CONNECT");
    EXPECT_EQ(http_method::PATCH().method(), "PATCH");
}

TEST_F(HttpMethodTest, IsMethodsReturnTrue) {
    EXPECT_TRUE(http_method::GET().is_get());
    EXPECT_TRUE(http_method::POST().is_post());
    EXPECT_TRUE(http_method::HEAD().is_head());
    EXPECT_TRUE(http_method::PUT().is_put());
    EXPECT_TRUE(http_method::DELETE().is_delete());
    EXPECT_TRUE(http_method::OPTIONS().is_options());
    EXPECT_TRUE(http_method::TRACE().is_trace());
    EXPECT_TRUE(http_method::CONNECT().is_connect());
    EXPECT_TRUE(http_method::PATCH().is_patch());
}

TEST_F(HttpMethodTest, OperatorAndCombinesMethods) {
    auto combined = http_method::GET() & http_method::POST();
    EXPECT_TRUE(combined.method().contains("GET"));
    EXPECT_TRUE(combined.method().contains("POST"));
}

TEST(HttpContentTest, ContentTypesHaveCorrectMimeStrings) {
    EXPECT_EQ(http_content::HTML_TEXT().to_string(), "text/html");
    EXPECT_EQ(http_content::JSON_APP().to_string(), "application/json");
    EXPECT_EQ(http_content::OCTET_STREAM().to_string(), "application/octet-stream");
    EXPECT_EQ(http_content::MULTIPART_FORM_DATA().to_string(), "multipart/form-data");
    EXPECT_EQ(http_content::PROBLEM_JSON().to_string(), "application/problem+json");
    EXPECT_EQ(http_content::FORM_APP().to_string(), "application/x-www-form-urlencoded");
    EXPECT_EQ(http_content::PLAIN_TEXT().to_string(), "text/plain");
    EXPECT_EQ(http_content::JPEG_IMG().to_string(), "image/jpeg");
    EXPECT_EQ(http_content::PNG_IMG().to_string(), "image/png");
}

TEST(HttpContentTest, IsMethodsCheckContentType) {
    EXPECT_TRUE(http_content::JSON_APP().is_json_app());
    EXPECT_TRUE(http_content::is_json_app("application/json"));
    EXPECT_TRUE(http_content::is_html_text("text/html"));
    EXPECT_FALSE(http_content::is_json_app("text/html"));
}
