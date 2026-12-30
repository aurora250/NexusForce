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

TEST(HttpStatusTableTest, AllRegisteredCodesMapToMessages) {
    struct status_row {
        uint16_t code;
        const char* message;
    };
    const status_row rows[] = {
            {100, "Continue"},
            {101, "Switching Protocols"},
            {102, "Processing"},
            {103, "Early Hints"},
            {200, "OK"},
            {201, "Created"},
            {202, "Accepted"},
            {203, "Non-Authoritative Information"},
            {204, "No Content"},
            {205, "Reset Content"},
            {206, "Partial Content"},
            {207, "Multi-Status"},
            {208, "Already Reported"},
            {300, "Multiple Choices"},
            {301, "Moved Permanently"},
            {302, "Found"},
            {303, "See Other"},
            {304, "Not Modified"},
            {307, "Temporary Redirect"},
            {308, "Permanent Redirect"},
            {400, "Bad Request"},
            {401, "Unauthorized"},
            {402, "Payment Required"},
            {403, "Forbidden"},
            {404, "Not Found"},
            {405, "Method Not Allowed"},
            {406, "Not Acceptable"},
            {407, "Proxy Authentication Required"},
            {408, "Request Timeout"},
            {409, "Conflict"},
            {410, "Gone"},
            {411, "Length Required"},
            {412, "Precondition Failed"},
            {413, "Payload Too Large"},
            {414, "URI Too Long"},
            {415, "Unsupported Media Type"},
            {416, "Range Not Satisfiable"},
            {417, "Expectation Failed"},
            {418, "I'm a teapot"},
            {421, "Misdirected Request"},
            {422, "Unprocessable Content"},
            {424, "Failed Dependency"},
            {425, "Too Early"},
            {426, "Upgrade Required"},
            {428, "Precondition Required"},
            {429, "Too Many Requests"},
            {431, "Request Header Fields Too Large"},
            {451, "Unavailable For Legal Reasons"},
            {500, "Internal Server Error"},
            {501, "Not Implemented"},
            {502, "Bad Gateway"},
            {503, "Service Unavailable"},
            {504, "Gateway Timeout"},
            {505, "HTTP Version Not Supported"},
            {506, "Variant Also Negotiates"},
            {507, "Insufficient Storage"},
            {508, "Loop Detected"},
            {510, "Not Extended"},
            {511, "Network Authentication Required"},
    };
    for (const auto& row: rows) {
        const http_status parsed = http_status_from_code(row.code);
        EXPECT_EQ(static_cast<uint16_t>(parsed), row.code);
        EXPECT_EQ(http_status_message(parsed), row.message);
    }
    EXPECT_EQ(http_status_message(http_status::none), "None");
    EXPECT_EQ(http_status_message(static_cast<http_status>(299)), "");
}

TEST(HttpStatusTableTest, UnregisteredCodeRangeFallsBackToServerError) {
    EXPECT_EQ(http_status_from_code(0), http_status::internal_server_error);
    EXPECT_EQ(http_status_from_code(99), http_status::internal_server_error);
    EXPECT_EQ(http_status_from_code(600), http_status::internal_server_error);
    EXPECT_EQ(http_status_from_code(1000), http_status::internal_server_error);
}

TEST(HttpErrorCategoryTest, ReportsNameAndMessages) {
    EXPECT_STREQ(http_category().name(), "http");
    EXPECT_EQ(http_category().message(404), "Not Found");
    EXPECT_EQ(http_category().message(200), "OK");
    EXPECT_EQ(http_category().message(999), "");
}

TEST(HttpErrorCategoryTest, ExceptionPreservesCodeAndType) {
    http_exception err("failed", http_status::bad_gateway);
    EXPECT_STREQ(err.type(), "http_exception");
    EXPECT_EQ(static_cast<uint16_t>(err.code().value()), 502u);
    exception* cloned = err.clone();
    ASSERT_NE(cloned, nullptr);
    EXPECT_STREQ(cloned->type(), "http_exception");
    EXPECT_EQ(static_cast<uint16_t>(err.code().value()), 502u);
    EXPECT_EQ(string(cloned->what()), "failed");
    delete cloned;
}

TEST(HttpContentExtraTest, AllStaticContentTypes) {
    EXPECT_EQ(http_content::XML_TEXT().to_string(), "text/xml");
    EXPECT_EQ(http_content::CSS_TEXT().to_string(), "text/css");
    EXPECT_EQ(http_content::BMP_IMG().to_string(), "image/bmp");
    EXPECT_EQ(http_content::WEBP_IMG().to_string(), "image/webp");
    EXPECT_EQ(http_content::HTML_MSG().to_string(), "message/http");
}

TEST(HttpContentExtraTest, StaticContentTypesAreStableSingletons) {
    struct content_row {
        const http_content& (*getter)();
        const char* value;
    };
    const content_row rows[] = {
            {&http_content::HTML_TEXT, "text/html"},
            {&http_content::XML_TEXT, "text/xml"},
            {&http_content::CSS_TEXT, "text/css"},
            {&http_content::PLAIN_TEXT, "text/plain"},
            {&http_content::JSON_APP, "application/json"},
            {&http_content::FORM_APP, "application/x-www-form-urlencoded"},
            {&http_content::JPEG_IMG, "image/jpeg"},
            {&http_content::PNG_IMG, "image/png"},
            {&http_content::BMP_IMG, "image/bmp"},
            {&http_content::WEBP_IMG, "image/webp"},
            {&http_content::HTML_MSG, "message/http"},
            {&http_content::PROBLEM_JSON, "application/problem+json"},
            {&http_content::OCTET_STREAM, "application/octet-stream"},
            {&http_content::MULTIPART_FORM_DATA, "multipart/form-data"},
    };
    for (const auto& row: rows) {
        const http_content* first = &row.getter();
        EXPECT_EQ(first->to_string(), row.value);
        EXPECT_EQ(first, &row.getter());
    }
}

TEST(HttpContentExtraTest, InstancePredicatesMatchConstants) {
    EXPECT_TRUE(http_content::HTML_TEXT().is_html_text());
    EXPECT_TRUE(http_content::XML_TEXT().is_xml_text());
    EXPECT_TRUE(http_content::CSS_TEXT().is_css_text());
    EXPECT_TRUE(http_content::PLAIN_TEXT().is_plain_text());
    EXPECT_TRUE(http_content::JSON_APP().is_json_app());
    EXPECT_TRUE(http_content::FORM_APP().is_form_app());
    EXPECT_TRUE(http_content::JPEG_IMG().is_jpeg_img());
    EXPECT_TRUE(http_content::PNG_IMG().is_png_img());
    EXPECT_TRUE(http_content::BMP_IMG().is_bmp_img());
    EXPECT_TRUE(http_content::WEBP_IMG().is_webp_img());
    EXPECT_TRUE(http_content::HTML_MSG().is_html_msg());

    EXPECT_FALSE(http_content::PLAIN_TEXT().is_html_text());
    EXPECT_FALSE(http_content::HTML_TEXT().is_xml_text());
    EXPECT_FALSE(http_content::XML_TEXT().is_css_text());
    EXPECT_FALSE(http_content::CSS_TEXT().is_plain_text());
    EXPECT_FALSE(http_content::HTML_TEXT().is_json_app());
    EXPECT_FALSE(http_content::JSON_APP().is_form_app());
    EXPECT_FALSE(http_content::PNG_IMG().is_jpeg_img());
    EXPECT_FALSE(http_content::JPEG_IMG().is_png_img());
    EXPECT_FALSE(http_content::PNG_IMG().is_bmp_img());
    EXPECT_FALSE(http_content::BMP_IMG().is_webp_img());
    EXPECT_FALSE(http_content::PLAIN_TEXT().is_html_msg());
}

TEST(HttpContentExtraTest, StaticPredicatesIgnoreCaseAndParameters) {
    EXPECT_TRUE(http_content::is_xml_text("text/xml"));
    EXPECT_TRUE(http_content::is_css_text("text/css"));
    EXPECT_TRUE(http_content::is_plain_text("text/plain"));
    EXPECT_FALSE(http_content::is_form_app("text/html"));
    EXPECT_TRUE(http_content::is_form_app("application/x-www-form-urlencoded"));

    EXPECT_TRUE(http_content::is_json_app("APPLICATION/JSON"));
    EXPECT_TRUE(http_content::is_jpeg_img("image/jpeg"));
    EXPECT_TRUE(http_content::is_png_img("image/png"));
    EXPECT_TRUE(http_content::is_bmp_img("image/bmp"));
    EXPECT_TRUE(http_content::is_webp_img("image/webp"));
    EXPECT_TRUE(http_content::is_html_msg("message/http"));
    EXPECT_FALSE(http_content::is_png_img("image/jpeg"));
    EXPECT_FALSE(http_content::is_webp_img("image/png"));
    EXPECT_FALSE(http_content::is_html_msg("text/html"));
    EXPECT_FALSE(http_content::is_html_text("text/html; charset=utf-8"));
    EXPECT_TRUE(http_content::is_form_app(" application/x-www-form-urlencoded ; charset=UTF-8"));
}

TEST(HttpContentExtraTest, ConstructAssignAndMove) {
    http_content custom(string("application/custom"));
    EXPECT_EQ(custom.to_string(), "application/custom");
    custom = string("text/custom");
    EXPECT_EQ(custom.content(), "text/custom");

    http_content moved(move(custom));
    EXPECT_EQ(moved.to_string(), "text/custom");

    http_content target;
    EXPECT_EQ(target.to_string(), "UNKNOWN");
    target = move(moved);
    EXPECT_EQ(target.to_string(), "text/custom");

    http_content other(string("application/json"));
    other = http_content::PLAIN_TEXT();
    EXPECT_EQ(other.to_string(), "text/plain");

    http_content with_charset = http_content::HTML_TEXT().with_charset("utf-8");
    EXPECT_EQ(with_charset.to_string(), "text/html; charset=utf-8");

    http_content movable(string("text/plain"));
    string extracted = move(movable).content();
    EXPECT_EQ(extracted, "text/plain");
    EXPECT_EQ(http_content::HTML_TEXT().content(), "text/html");
    EXPECT_EQ(http_content::OCTET_STREAM().content(), "application/octet-stream");
}

TEST(HttpMethodExtraTest, ConstructorAssignmentAndMoves) {
    http_method default_method;
    EXPECT_EQ(default_method.to_string(), "UNKNOWN");
    EXPECT_FALSE(default_method.is_get());

    const string lvalue("CUSTOM");
    http_method from_lvalue(lvalue);
    EXPECT_EQ(from_lvalue.to_string(), "CUSTOM");
    http_method from_rvalue(string("CUSTOM2"));
    EXPECT_EQ(from_rvalue.to_string(), "CUSTOM2");

    http_method assigned;
    assigned = lvalue;
    EXPECT_EQ(assigned.to_string(), "CUSTOM");
    assigned = string("PATCH");
    EXPECT_EQ(assigned.to_string(), "PATCH");

    http_method moved(move(assigned));
    EXPECT_EQ(moved.to_string(), "PATCH");
    http_method moved_target;
    moved_target = move(moved);
    EXPECT_EQ(moved_target.to_string(), "PATCH");
    EXPECT_EQ(moved_target.method(), "PATCH");

    http_method moved_string(string("TRACE"));
    string extracted = move(moved_string).method();
    EXPECT_EQ(extracted, "TRACE");
}

TEST(HttpMethodExtraTest, OperatorAndAllRefQualifiers) {
    http_method get(string("GET"));
    http_method post(string("POST"));
    const http_method get_const(string("GET"));
    const http_method post_const(string("POST"));

    http_method both_lvalue = get & post;
    EXPECT_EQ(both_lvalue.to_string(), "GET, POST");
    http_method lhs_lvalue_rhs_rvalue = get & http_method(string("PUT"));
    EXPECT_EQ(lhs_lvalue_rhs_rvalue.to_string(), "GET, PUT");
    http_method lhs_rvalue_rhs_lvalue = http_method(string("HEAD")) & post;
    EXPECT_EQ(lhs_rvalue_rhs_lvalue.to_string(), "HEAD, POST");
    http_method both_rvalue = http_method(string("DELETE")) & http_method(string("OPTIONS"));
    EXPECT_EQ(both_rvalue.to_string(), "DELETE, OPTIONS");

    http_method const_lvalue_lhs = get_const & post_const;
    EXPECT_EQ(const_lvalue_lhs.to_string(), "GET, POST");
    http_method const_lvalue_with_rvalue = get_const & http_method(string("TRACE"));
    EXPECT_EQ(const_lvalue_with_rvalue.to_string(), "GET, TRACE");

    EXPECT_EQ(http_method::DEFAULT().to_string(), "GET, POST, DELETE, PUT, OPTIONS");
    EXPECT_EQ(http_method::DEFAULT().to_string(), "GET, POST, DELETE, PUT, OPTIONS");
}

TEST(HttpMethodExtraTest, PredicatesOnlyMatchTheirOwnMethod) {
    EXPECT_FALSE(http_method::POST().is_get());
    EXPECT_FALSE(http_method::GET().is_post());
    EXPECT_TRUE(http_method::HEAD().is_head());
    EXPECT_FALSE(http_method::GET().is_head());
    EXPECT_TRUE(http_method::PUT().is_put());
    EXPECT_FALSE(http_method::GET().is_put());
    EXPECT_TRUE(http_method::DELETE().is_delete());
    EXPECT_FALSE(http_method::PUT().is_delete());
    EXPECT_TRUE(http_method::OPTIONS().is_options());
    EXPECT_FALSE(http_method::GET().is_options());
    EXPECT_TRUE(http_method::TRACE().is_trace());
    EXPECT_FALSE(http_method::OPTIONS().is_trace());
    EXPECT_TRUE(http_method::CONNECT().is_connect());
    EXPECT_FALSE(http_method::TRACE().is_connect());
    EXPECT_TRUE(http_method::PATCH().is_patch());
    EXPECT_FALSE(http_method::PUT().is_patch());
    http_method custom(string("get"));
    EXPECT_FALSE(custom.is_get());
}

TEST(HttpCookieNameTest, StaticCookieNamesAreStableSingletons) {
    struct cookie_row {
        const http_cookie_name& (*getter)();
        const char* value;
    };
    const cookie_row rows[] = {
            {&http_cookie_name::JSESSIONID, "JSESSIONID"},
            {&http_cookie_name::SESSIONID, "SESSIONID"},
            {&http_cookie_name::PHPSESSID, "PHPSESSID"},
            {&http_cookie_name::ASPSESSIONID, "ASP.NET_SessionId"},
    };
    for (const auto& row: rows) {
        const http_cookie_name* first = &row.getter();
        EXPECT_EQ(first->to_string(), row.value);
        EXPECT_EQ(first, &row.getter());
    }
}

TEST(HttpCookieNameTest, ConstantsAndLifecycle) {
    EXPECT_EQ(http_cookie_name::JSESSIONID().to_string(), "JSESSIONID");
    EXPECT_EQ(http_cookie_name::SESSIONID().to_string(), "SESSIONID");
    EXPECT_EQ(http_cookie_name::PHPSESSID().to_string(), "PHPSESSID");
    EXPECT_EQ(http_cookie_name::ASPSESSIONID().to_string(), "ASP.NET_SessionId");
    EXPECT_EQ(http_cookie_name::JSESSIONID().cookie_name(), "JSESSIONID");

    http_cookie_name default_name;
    EXPECT_EQ(default_name.to_string(), "UNKNOWN");

    http_cookie_name named(string("CUSTOM"));
    EXPECT_EQ(named.cookie_name(), "CUSTOM");
    named = string("ASSIGNED");
    EXPECT_EQ(named.to_string(), "ASSIGNED");

    http_cookie_name moved(move(named));
    EXPECT_EQ(moved.to_string(), "ASSIGNED");
    http_cookie_name target;
    target = move(moved);
    EXPECT_EQ(target.to_string(), "ASSIGNED");

    http_cookie_name movable(string("EXTRACT"));
    string extracted = move(movable).cookie_name();
    EXPECT_EQ(extracted, "EXTRACT");

    http_cookie_name copy_source(string("COPY"));
    http_cookie_name copied(copy_source);
    EXPECT_EQ(copied.to_string(), "COPY");
    http_cookie_name copy_target;
    copy_target = copy_source;
    EXPECT_EQ(copy_target.to_string(), "COPY");
}

TEST(HttpKeyTest, AllHeaderKeysHaveCanonicalNames) {
    struct key_row {
        string_view (*getter)();
        const char* value;
    };
    const key_row rows[] = {
            {&http_key::Access_Control_Allow_Credentials, "Access-Control-Allow-Credentials"},
            {&http_key::Access_Control_Allow_Headers, "Access-Control-Allow-Headers"},
            {&http_key::Access_Control_Allow_Methods, "Access-Control-Allow-Methods"},
            {&http_key::Access_Control_Allow_Origin, "Access-Control-Allow-Origin"},
            {&http_key::Access_Control_Expose_Headers, "Access-Control-Expose-Headers"},
            {&http_key::Access_Control_Max_Age, "Access-Control-Max-Age"},
            {&http_key::Access_Control_Request_Headers, "Access-Control-Request-Headers"},
            {&http_key::Access_Control_Request_Method, "Access-Control-Request-Method"},
            {&http_key::Age, "Age"},
            {&http_key::Allow, "Allow"},
            {&http_key::Authorization, "Authorization"},
            {&http_key::Cache_Control, "Cache-Control"},
            {&http_key::Connection, "Connection"},
            {&http_key::Content_Encoding, "Content-Encoding"},
            {&http_key::Content_Length, "Content-Length"},
            {&http_key::Content_Range, "Content-Range"},
            {&http_key::Content_Type, "Content-Type"},
            {&http_key::Cookie, "Cookie"},
            {&http_key::Date, "Date"},
            {&http_key::ETag, "ETag"},
            {&http_key::Expect, "Expect"},
            {&http_key::Expires, "Expires"},
            {&http_key::Forwarded, "Forwarded"},
            {&http_key::Host, "Host"},
            {&http_key::If_Modified_Since, "If-Modified-Since"},
            {&http_key::If_None_Match, "If-None-Match"},
            {&http_key::If_Range, "If-Range"},
            {&http_key::Last_Modified, "Last-Modified"},
            {&http_key::Lax, "Lax"},
            {&http_key::Location, "Location"},
            {&http_key::Origin, "Origin"},
            {&http_key::Proxy_Authenticate, "Proxy-Authenticate"},
            {&http_key::Proxy_Authorization, "Proxy-Authorization"},
            {&http_key::Range, "Range"},
            {&http_key::Retry_After, "Retry-After"},
            {&http_key::Sec_WebSocket_Accept, "Sec-WebSocket-Accept"},
            {&http_key::Sec_WebSocket_Extensions, "Sec-WebSocket-Extensions"},
            {&http_key::Sec_WebSocket_Key, "Sec-WebSocket-Key"},
            {&http_key::Sec_WebSocket_Protocol, "Sec-WebSocket-Protocol"},
            {&http_key::Sec_WebSocket_Version, "Sec-WebSocket-Version"},
            {&http_key::Server, "Server"},
            {&http_key::Set_Cookie, "Set-Cookie"},
            {&http_key::Strict, "Strict"},
            {&http_key::TE, "TE"},
            {&http_key::Trailer, "Trailer"},
            {&http_key::Transfer_Encoding, "Transfer-Encoding"},
            {&http_key::Upgrade, "Upgrade"},
            {&http_key::User_Agent, "User-Agent"},
            {&http_key::Vary, "Vary"},
            {&http_key::Via, "Via"},
            {&http_key::WWW_Authenticate, "WWW-Authenticate"},
            {&http_key::X_Forwarded_For, "X-Forwarded-For"},
            {&http_key::X_Forwarded_Host, "X-Forwarded-Host"},
            {&http_key::X_Forwarded_Proto, "X-Forwarded-Proto"},
            {&http_key::X_Real_IP, "X-Real-IP"},
            {&http_key::Strict_Transport_Security, "Strict-Transport-Security"},
            {&http_key::X_Frame_Options, "X-Frame-Options"},
            {&http_key::X_Content_Type_Options, "X-Content-Type-Options"},
            {&http_key::Content_Security_Policy, "Content-Security-Policy"},
            {&http_key::X_XSS_Protection, "X-XSS-Protection"},
            {&http_key::Referrer_Policy, "Referrer-Policy"},
            {&http_key::Permissions_Policy, "Permissions-Policy"},
    };
    for (const auto& row: rows) {
        const string_view first = row.getter();
        EXPECT_EQ(first, row.value);
    }
}

TEST(HttpParsingHelpersTest, CaseInsensitiveEquals) {
    EXPECT_TRUE(http_iequals("", ""));
    EXPECT_TRUE(http_iequals("GET", "get"));
    EXPECT_TRUE(http_iequals("Content-Length", "content-length"));
    EXPECT_TRUE(http_iequals("aBc123!", "AbC123!"));
    EXPECT_FALSE(http_iequals("abc", "ab"));
    EXPECT_FALSE(http_iequals("abc", "abd"));
    EXPECT_FALSE(http_iequals("abc", "abD"));
    EXPECT_FALSE(http_iequals("GET", ""));
}

TEST(HttpParsingHelpersTest, TokenValidation) {
    EXPECT_FALSE(http_is_token(""));
    EXPECT_TRUE(http_is_token("GET"));
    EXPECT_TRUE(http_is_token("x-token_123!#$%&'*+-.^_`|~"));
    EXPECT_TRUE(http_is_token("!#$%&'*+-.^_`|~"));
    EXPECT_FALSE(http_is_token("has space"));
    EXPECT_FALSE(http_is_token("a:b"));
    EXPECT_FALSE(http_is_token("a/b"));
    EXPECT_FALSE(http_is_token("a\"b"));
    EXPECT_FALSE(http_is_token("a(b"));
    EXPECT_FALSE(http_is_token("a,b"));
    EXPECT_FALSE(http_is_token("a\tb"));
}

TEST(HttpParsingHelpersTest, FieldValueValidation) {
    EXPECT_TRUE(http_is_valid_field_value(""));
    EXPECT_TRUE(http_is_valid_field_value("plain text\twith tab"));
    EXPECT_TRUE(http_is_valid_field_value("visible~!@#$%^&*()"));
    EXPECT_TRUE(http_is_valid_field_value("\x80\xFF"));
    EXPECT_FALSE(http_is_valid_field_value("line\r\nbreak"));
    EXPECT_FALSE(http_is_valid_field_value(string_view("nul\0byte", 8)));
    EXPECT_FALSE(http_is_valid_field_value("del\x7F"
                                           "char"));
    EXPECT_FALSE(http_is_valid_field_value("ctrl\x01"
                                           "char"));
}

TEST(HttpParsingHelpersTest, HeaderListContains) {
    EXPECT_FALSE(http_header_list_contains("", "gzip"));
    EXPECT_TRUE(http_header_list_contains("gzip", "gzip"));
    EXPECT_TRUE(http_header_list_contains("GZIP", "gzip"));
    EXPECT_TRUE(http_header_list_contains("gzip, deflate", "deflate"));
    EXPECT_TRUE(http_header_list_contains("gzip;q=0.5, deflate", "gzip"));
    EXPECT_TRUE(http_header_list_contains(" gzip ; q=0.5 ", "gzip"));
    EXPECT_TRUE(http_header_list_contains("gzip, deflate,", "deflate"));
    EXPECT_TRUE(http_header_list_contains(", ,gzip", "gzip"));
    EXPECT_FALSE(http_header_list_contains("gzipx", "gzip"));
    EXPECT_FALSE(http_header_list_contains("gzip, deflate", "br"));
    EXPECT_FALSE(http_header_list_contains("gzip;q=0.5", "q=0.5"));
}

TEST(HttpParsingHelpersTest, TrimOwsAndMediaType) {
    EXPECT_EQ(http_trim_ows(""), "");
    EXPECT_EQ(http_trim_ows("   "), "");
    EXPECT_EQ(http_trim_ows("\t value \t"), "value");
    EXPECT_EQ(http_trim_ows("  a b  "), "a b");

    EXPECT_EQ(http_media_type(""), "");
    EXPECT_EQ(http_media_type("text/html"), "text/html");
    EXPECT_EQ(http_media_type(" text/html "), "text/html");
    EXPECT_EQ(http_media_type("text/html; charset=utf-8"), "text/html");
    EXPECT_EQ(http_media_type("  text/html ; charset=utf-8"), "text/html");
    EXPECT_EQ(http_media_type("; charset=utf-8"), "");

    EXPECT_TRUE(http_content_type_is("text/html", "text/html"));
    EXPECT_TRUE(http_content_type_is("TEXT/HTML; charset=utf-8", "text/html"));
    EXPECT_FALSE(http_content_type_is("text/html", "text/plain"));
    EXPECT_FALSE(http_content_type_is("", "text/html"));
}

TEST(HttpDateHelpersTest, FormatDateUsesRfc1123) {
    const datetime value(2022, 12, 21, 10, 0, 0);
    EXPECT_EQ(http_format_date(value), "Wed, 21 Dec 2022 10:00:00 GMT");
}

TEST(HttpDateHelpersTest, ParseCookieDateRfc1123) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Wed, 21 Dec 2022 10:00:00 GMT", parsed));
    EXPECT_EQ(parsed.year().count(), 2022);
    EXPECT_EQ(parsed.month().count(), 12);
    EXPECT_EQ(parsed.day().count(), 21);
    EXPECT_EQ(parsed.hour().count(), 10);
    EXPECT_EQ(parsed.minute().count(), 0);
    EXPECT_EQ(parsed.second().count(), 0);
}

TEST(HttpDateHelpersTest, ParseCookieDateAsctime) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Sun Nov  6 08:49:37 1994", parsed));
    EXPECT_EQ(parsed.year().count(), 1994);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 8);
    EXPECT_EQ(parsed.minute().count(), 49);
    EXPECT_EQ(parsed.second().count(), 37);
}

TEST(HttpDateHelpersTest, ParseCookieDateTwoDigitYears) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 08:49:37 94", parsed));
    EXPECT_EQ(parsed.year().count(), 1994);
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 08:49:37 70", parsed));
    EXPECT_EQ(parsed.year().count(), 1970);
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 08:49:37 69", parsed));
    EXPECT_EQ(parsed.year().count(), 2069);
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 08:49:37 05", parsed));
    EXPECT_EQ(parsed.year().count(), 2005);
}

TEST(HttpDateHelpersTest, ParseCookieDateDefaultsMissingClockToMidnight) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 2024", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 0);
    EXPECT_EQ(parsed.minute().count(), 0);
    EXPECT_EQ(parsed.second().count(), 0);

    ASSERT_TRUE(http_parse_cookie_date("Nov 6 12:34:00 2024", parsed));
    EXPECT_EQ(parsed.hour().count(), 12);
    EXPECT_EQ(parsed.minute().count(), 34);
    EXPECT_EQ(parsed.second().count(), 0);
}

TEST(HttpDateHelpersTest, ParseCookieDateRejectsInvalidCalendarDates) {
    datetime parsed;
    EXPECT_FALSE(http_parse_cookie_date("Feb 30 2024 10:00:00", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Apr 31 2024 10:00:00", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Feb 29 2023 10:00:00", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 10:00:00", parsed));
    ASSERT_TRUE(http_parse_cookie_date("Feb 29 2024 10:00:00", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 2);
    EXPECT_EQ(parsed.day().count(), 29);
    EXPECT_EQ(parsed.hour().count(), 10);
}

TEST(HttpDateHelpersTest, ParseCookieDateRejectsMalformedInputs) {
    datetime parsed;
    EXPECT_FALSE(http_parse_cookie_date("", parsed));
    EXPECT_FALSE(http_parse_cookie_date("not a date", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 08:49:37 1899", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 24:00:00 2024", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 23:60:00 2024", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 23:59:61 2024", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 0 00:00:00 2024", parsed));
    EXPECT_FALSE(http_parse_cookie_date("Nov 32 00:00:00 2024", parsed));
}

TEST(HttpDateHelpersTest, ParseCookieDateRejectsWeekdayOnlyAndBadClock) {
    datetime parsed;
    EXPECT_FALSE(http_parse_cookie_date("Sunday, 06-Nov-94 08:49:37 GMT", parsed));
    EXPECT_FALSE(http_parse_cookie_date("08:49:37 2024", parsed));
}

TEST(HttpContentExtraTest, SelfMoveAssignmentKeepsValue) {
    http_content value(string("text/custom"));
    http_content& alias = value;
    value = static_cast<http_content&&>(alias);
    EXPECT_EQ(value.to_string(), "text/custom");
}

TEST(HttpMethodExtraTest, SelfMoveAssignmentKeepsValue) {
    http_method value(string("PATCH"));
    http_method& alias = value;
    value = static_cast<http_method&&>(alias);
    EXPECT_EQ(value.to_string(), "PATCH");
    EXPECT_TRUE(value.is_patch());
}

TEST(HttpCookieNameTest, SelfMoveAssignmentKeepsValue) {
    http_cookie_name value(string("SESSIONID"));
    http_cookie_name& alias = value;
    value = static_cast<http_cookie_name&&>(alias);
    EXPECT_EQ(value.to_string(), "SESSIONID");
    EXPECT_EQ(value.cookie_name(), "SESSIONID");
}

TEST(HttpDateHelpersTest, ParseCookieDateClockVariants) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 12:34 2024", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 0);
    EXPECT_EQ(parsed.minute().count(), 0);

    ASSERT_TRUE(http_parse_cookie_date("Nov 6 :00:00 2024", parsed));
    EXPECT_EQ(parsed.hour().count(), 0);
    EXPECT_EQ(parsed.minute().count(), 0);
    EXPECT_EQ(parsed.second().count(), 0);

    ASSERT_TRUE(http_parse_cookie_date("Nov 6 12:xx:00 2024", parsed));
    EXPECT_EQ(parsed.hour().count(), 0);

    ASSERT_TRUE(http_parse_cookie_date("Nov 6 12:30:xx 2024", parsed));
    EXPECT_EQ(parsed.hour().count(), 0);
    EXPECT_EQ(parsed.second().count(), 0);
}

TEST(HttpDateHelpersTest, ParseCookieDateSkipsOutOfRangeNumericToken) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 123456 2024 10:00:00", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 10);
}

TEST(HttpDateHelpersTest, ParseCookieDateUsesSmallDayFallback) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("01 Jan 2020 10:00:00 15 16", parsed));
    EXPECT_EQ(parsed.year().count(), 2020);
    EXPECT_EQ(parsed.month().count(), 1);
    EXPECT_EQ(parsed.day().count(), 1);
    EXPECT_EQ(parsed.hour().count(), 10);
}

TEST(HttpDateHelpersTest, ParseCookieDateTokenLimitAndSeparators) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("Nov\t6,,2024 10:00:00   ", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 10);
    EXPECT_EQ(parsed.minute().count(), 0);

    const string too_many_tokens = "a a a a a a a a a a a a a a a a Nov 6 2024 10:00:00";
    EXPECT_FALSE(http_parse_cookie_date(too_many_tokens.view(), parsed));
}

TEST(HttpDateHelpersTest, ParseCookieDateAcceptsAllMonthNames) {
    const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    for (int index = 0; index < 12; ++index) {
        string text("15 ");
        text += months[index];
        text += " 2024 10:00:00";
        datetime parsed;
        ASSERT_TRUE(http_parse_cookie_date(text.view(), parsed)) << months[index];
        EXPECT_EQ(parsed.month().count(), index + 1);
        EXPECT_EQ(parsed.day().count(), 15);
        EXPECT_EQ(parsed.year().count(), 2024);
    }
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("15 nov 2024 10:00:00", parsed));
    EXPECT_EQ(parsed.month().count(), 11);
}

TEST(HttpParsingHelpersTest, UppercaseBoundaryCharactersAreRecognized) {
    EXPECT_TRUE(http_iequals("Z", "z"));
    EXPECT_TRUE(http_iequals("AZ", "az"));
    EXPECT_TRUE(http_is_token("Z"));
    EXPECT_TRUE(http_is_token("AZ"));
}

TEST(HttpParsingHelpersTest, TrimOwsAllSpaceViewDoesNotReadPastView) {
    const string buffer("     ");
    EXPECT_EQ(http_trim_ows(buffer.view(0, 3)), "");
    EXPECT_EQ(http_trim_ows(buffer.view(3, 2)), "");
}

TEST(HttpDateHelpersTest, ParseCookieDateNumericTokenLimits) {
    datetime parsed;
    EXPECT_FALSE(http_parse_cookie_date("Nov 6 100000:00:00 2024", parsed));
    ASSERT_TRUE(http_parse_cookie_date("Nov 6 100001:00:00 2024", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 6);
    EXPECT_EQ(parsed.hour().count(), 0);

    ASSERT_TRUE(http_parse_cookie_date("Jan 1 1900 00:00:00", parsed));
    EXPECT_EQ(parsed.year().count(), 1900);
    EXPECT_EQ(parsed.month().count(), 1);
    EXPECT_EQ(parsed.day().count(), 1);

    ASSERT_TRUE(http_parse_cookie_date("Nov 6 23:59:59 2024", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.hour().count(), 23);
    EXPECT_EQ(parsed.minute().count(), 59);
}

TEST(HttpDateHelpersTest, ParseCookieDateKeepsFirstClockToken) {
    datetime parsed;
    ASSERT_TRUE(http_parse_cookie_date("10:00:00 Nov 5 2024 11:00:00", parsed));
    EXPECT_EQ(parsed.year().count(), 2024);
    EXPECT_EQ(parsed.month().count(), 11);
    EXPECT_EQ(parsed.day().count(), 5);
    EXPECT_EQ(parsed.hour().count(), 10);
    EXPECT_EQ(parsed.minute().count(), 0);
    EXPECT_EQ(parsed.second().count(), 0);
}
