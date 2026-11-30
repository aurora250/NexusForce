#include <gtest/gtest.h>
#include <NeForce/network/http/http_compress.hpp>
#include <NeForce/network/http/http_range.hpp>
#include <NeForce/network/http/http_server_message.hpp>

using namespace neforce;
using namespace neforce::http;

TEST(HttpCoreStandards, HeaderLookupIsCaseInsensitive) {
    http_request request;
    request.set_header("Content-Type", "application/json; charset=utf-8");
    EXPECT_EQ(request.header("content-type"), "application/json; charset=utf-8");
    EXPECT_TRUE(request.has_header("CONTENT-TYPE"));
    EXPECT_TRUE(http_content::is_json_app(request.content_type()));
}

TEST(HttpCoreStandards, SetHeaderOverwritesSameNameIgnoringCase) {
    http_request request;
    request.set_header("X-Test", "one");
    request.set_header("x-test", "two");
    EXPECT_EQ(request.headers.size(), 1u);
    EXPECT_EQ(request.header("X-TEST"), "two");
}

TEST(HttpCoreStandards, DuplicateHostIsRejected) {
    EXPECT_THROW(static_cast<void>(http_request::parse("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n")),
                 http_exception);
}

TEST(HttpCoreStandards, ObsoleteLineFoldingIsRejected) {
    EXPECT_THROW(static_cast<void>(http_request::parse("GET / HTTP/1.1\r\nHost: a\r\nX-Test: one\r\n two\r\n\r\n")),
                 http_exception);
}

TEST(HttpCoreStandards, WhitespaceBeforeColonIsRejected) {
    EXPECT_THROW(static_cast<void>(http_request::parse("GET / HTTP/1.1\r\nHost : a\r\n\r\n")), http_exception);
}

TEST(HttpCoreStandards, LowercaseHostIsAccepted) {
    auto request = http_request::parse("GET / HTTP/1.1\r\nhost: example.com\r\n\r\n");
    EXPECT_EQ(request.header("Host"), "example.com");
}

TEST(HttpCoreStandards, AbsoluteFormIsConvertedToOriginForm) {
    auto request = http_request::parse("GET http://example.com/a?b=1 HTTP/1.1\r\nHost: example.com\r\n\r\n");
    EXPECT_EQ(request.path, "/a");
    EXPECT_EQ(request.query, "b=1");
}

TEST(HttpCoreStandards, ResponseGeneratesDateAndContentLength) {
    http_response response;
    response.status = http_status::ok;
    response.status_message = "OK";
    response.body = "hi";
    const string text = response.to_string();
    EXPECT_TRUE(text.contains("Date: "));
    EXPECT_TRUE(text.contains("Content-Length: 2"));
}

TEST(HttpCoreStandards, NoContentResponseHasNoContentLength) {
    http_response response;
    response.status = http_status::no_content;
    response.status_message = "No Content";
    EXPECT_FALSE(response.to_string().contains("Content-Length"));
}

TEST(HttpCoreStandards, ChunkedResponseIsFramed) {
    http_response response;
    response.status = http_status::ok;
    response.status_message = "OK";
    response.chunked_encoding = true;
    response.body = "abc";
    response.trailers["X-Trace"] = "1";
    const string text = response.to_string();
    EXPECT_TRUE(text.contains("Transfer-Encoding: chunked"));
    EXPECT_TRUE(text.contains("3\r\nabc\r\n"));
    EXPECT_TRUE(text.contains("0\r\nX-Trace: 1\r\n\r\n"));
}

TEST(HttpCoreStandards, MaxAgeTakesPrecedenceOverPastExpires) {
    http_cookie cookie;
    cookie.name = http_cookie_name{"s"};
    cookie.value = "v";
    cookie.max_age = seconds{3600};
    cookie.expires = datetime::epoch();
    EXPECT_TRUE(cookie.is_valid());
    EXPECT_FALSE(cookie.is_expired());
}

TEST(HttpCoreStandards, NonPositiveMaxAgeExpiresImmediately) {
    http_cookie cookie;
    cookie.name = http_cookie_name{"s"};
    cookie.value = "v";
    cookie.max_age = seconds{0};
    EXPECT_TRUE(cookie.is_expired());
}

TEST(HttpCoreStandards, PartialSatisfiableRangeKeepsSatisfiablePart) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=0-1,1000-", 500, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
}

TEST(HttpCoreStandards, UnknownRangeUnitIsIgnored) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("items=0-1", 500, ranges), range_parse_result::ignore);
}

TEST(HttpCoreStandards, EndBeyondFileIsClamped) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=0-999", 500, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].end, 499u);
}

TEST(HttpCoreStandards, RangeBeyondFileIsUnsatisfiable) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=600-700", 500, ranges), range_parse_result::unsatisfiable);
}
