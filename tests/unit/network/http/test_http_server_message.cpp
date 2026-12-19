#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_range.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::concat;
using neforce::test::decoded_frame;
using neforce::test::handshake;
using neforce::test::make_headers_frame;
using neforce::test::make_settings;
using neforce::test::make_window_update;
using neforce::test::request_headers;
using neforce::test::split_frames;

namespace {
    constexpr size_t sv_npos = string_view::npos;

    struct connection_harness {
        reactor ctx;
        byte_vector output;
        shared_ptr<http2_connection> conn;

        connection_harness() {
            conn = make_shared<http2_connection>(ctx);
            conn->set_output_sink([this](const byte_t* data, const size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() { conn->start(); }

        void feed(const byte_vector& bytes) { conn->process_input(bytes.data(), bytes.size()); }

        vector<decoded_frame> take_frames() {
            auto frames = split_frames(output);
            output.clear();
            return frames;
        }
    };

    string decode_chunked(const string_view encoded) {
        string decoded;
        size_t pos = 0;
        while (true) {
            const size_t eol = encoded.find("\r\n", pos);
            if (eol == sv_npos) {
                break;
            }
            uint64_t chunk_size = 0;
            bool valid = false;
            for (size_t i = pos; i < eol; ++i) {
                const char c = encoded[i];
                int digit = -1;
                if (c >= '0' && c <= '9') {
                    digit = c - '0';
                } else if (c >= 'a' && c <= 'f') {
                    digit = c - 'a' + 10;
                } else if (c >= 'A' && c <= 'F') {
                    digit = c - 'A' + 10;
                }
                if (digit < 0) {
                    break;
                }
                chunk_size = chunk_size * 16 + static_cast<uint64_t>(digit);
                valid = true;
            }
            if (!valid) {
                break;
            }
            pos = eol + 2;
            if (chunk_size == 0) {
                break;
            }
            if (pos + static_cast<size_t>(chunk_size) + 2 > encoded.size()) {
                break;
            }
            decoded.append(encoded.data() + pos, static_cast<size_t>(chunk_size));
            pos += static_cast<size_t>(chunk_size) + 2;
        }
        return decoded;
    }

    string receive_until(tcp_client& client, const string_view marker, const milliseconds timeout) {
        string data;
        char buffer[4096];
        const auto deadline = steady_clock::now() + milliseconds(timeout.count());
        while (steady_clock::now() < deadline) {
            const ssize_t received = client.receive(buffer, sizeof(buffer));
            if (received <= 0) {
                break;
            }
            data.append(buffer, static_cast<size_t>(received));
            if (data.find(marker) != string_view::npos) {
                break;
            }
        }
        return data;
    }
} // namespace


class HttpRequestParseTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpRequestParseTest, ParseSimpleGetRequest) {
    auto req = http_request::parse("GET /index.html HTTP/1.1\r\n"
                                   "Host: localhost\r\n"
                                   "\r\n");
    EXPECT_EQ(req.method.method(), "GET");
    EXPECT_EQ(req.path, "/index.html");
    EXPECT_EQ(req.version, "HTTP/1.1");
}

TEST_F(HttpRequestParseTest, ParseRequestWithQueryString) {
    auto req = http_request::parse("GET /search?q=hello&page=1 HTTP/1.1\r\n"
                                   "Host: example.com\r\n"
                                   "\r\n");
    EXPECT_EQ(req.path, "/search");
    EXPECT_EQ(req.query, "q=hello&page=1");
}

TEST_F(HttpRequestParseTest, ParseHeaders) {
    auto req = http_request::parse("POST /api HTTP/1.1\r\n"
                                   "Host: test\r\n"
                                   "Content-Type: application/json\r\n"
                                   "Content-Length: 13\r\n"
                                   "\r\n"
                                   "{\"key\":\"val\"}");
    EXPECT_EQ(req.header("Content-Type"), "application/json");
    EXPECT_EQ(req.content_type(), "application/json");
}

TEST_F(HttpRequestParseTest, ParseCookiesFromCookieHeader) {
    auto req = http_request::parse("GET / HTTP/1.1\r\n"
                                   "Host: example.com\r\n"
                                   "Cookie: session=abc123; theme=dark\r\n"
                                   "\r\n");
    EXPECT_EQ(req.cookie("session"), "abc123");
    EXPECT_EQ(req.cookie("theme"), "dark");
    EXPECT_EQ(req.cookie("nonexistent"), "");
}

TEST_F(HttpRequestParseTest, ParseBodyAfterHeaders) {
    auto req = http_request::parse("POST /submit HTTP/1.1\r\n"
                                   "Host: test\r\n"
                                   "Content-Length: 11\r\n"
                                   "\r\n"
                                   "Hello World");
    EXPECT_EQ(req.body, "Hello World");
}

TEST_F(HttpRequestParseTest, ParsePostRequest) {
    auto req = http_request::parse("POST /api/users HTTP/1.1\r\n"
                                   "Host: api.example.com\r\n"
                                   "Content-Type: application/json\r\n"
                                   "Content-Length: 2\r\n"
                                   "\r\n"
                                   "{}");
    EXPECT_TRUE(req.method.is_post());
    EXPECT_EQ(req.path, "/api/users");
}

TEST_F(HttpRequestParseTest, ParseInvalidRequestLineThrows) {
    EXPECT_THROW(ignore = http_request::parse("INVALID\r\n\r\n"), http_exception);
}

TEST_F(HttpRequestParseTest, IsKeepAliveDetectsKeepAliveConnection) {
    auto req = http_request::parse("GET / HTTP/1.1\r\n"
                                   "Host: test\r\n"
                                   "Connection: keep-alive\r\n"
                                   "\r\n");
    EXPECT_TRUE(req.is_keep_alive());
}

TEST_F(HttpRequestParseTest, IsKeepAliveDetectsCloseConnection) {
    auto req = http_request::parse("GET / HTTP/1.1\r\n"
                                   "Host: test\r\n"
                                   "Connection: close\r\n"
                                   "\r\n");
    EXPECT_FALSE(req.is_keep_alive());
}

TEST_F(HttpRequestParseTest, IsAjaxDetectsXmlHttpRequest) {
    auto req = http_request::parse("GET /api HTTP/1.1\r\n"
                                   "Host: test\r\n"
                                   "X-Requested-With: XMLHttpRequest\r\n"
                                   "\r\n");
    EXPECT_TRUE(req.is_ajax());
}

TEST_F(HttpRequestParseTest, UserAgentAndReferer) {
    auto req = http_request::parse("GET / HTTP/1.1\r\n"
                                   "Host: example.com\r\n"
                                   "User-Agent: Mozilla/5.0\r\n"
                                   "Referer: https://google.com\r\n"
                                   "\r\n");
    EXPECT_EQ(req.user_agent(), "Mozilla/5.0");
    EXPECT_EQ(req.referer(), "https://google.com");
}

TEST_F(HttpRequestParseTest, MissingHostHeaderInHttp11Throws) {
    EXPECT_THROW(ignore = http_request::parse("GET / HTTP/1.1\r\n\r\n"), http_exception);
}

TEST_F(HttpRequestParseTest, HostHeaderPresentAccepted) {
    auto req = http_request::parse("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n");
    EXPECT_EQ(req.header("Host"), "example.com");
}

TEST_F(HttpRequestParseTest, EncodedPathSeparatorIsRejected) {
    // RFC 3986 §2.2: %2F is data inside a segment, never a path delimiter.
    // Rejecting it prevents routing/authorization bypass.
    EXPECT_THROW(static_cast<void>(http_request::parse("GET /users%2F123 HTTP/1.1\r\nHost: test\r\n\r\n")),
                 http_exception);
}

TEST_F(HttpRequestParseTest, PercentDecodedUnreservedPathIsAccepted) {
    auto req = http_request::parse("GET /caf%C3%A9 HTTP/1.1\r\nHost: test\r\n\r\n");
    EXPECT_EQ(req.path, "/café");
}

TEST_F(HttpRequestParseTest, PathPlusSignIsPreserved) {
    auto req = http_request::parse("GET /files/a+b?q=x+y HTTP/1.1\r\nHost: test\r\n\r\n");
    EXPECT_EQ(req.path, "/files/a+b");
    EXPECT_EQ(req.query, "q=x+y");
}

TEST_F(HttpRequestParseTest, EncodedNewlinesInPathBecomeSpaces) {
    auto req = http_request::parse("GET /files/a%0d%0ab HTTP/1.1\r\nHost: test\r\n\r\n");
    EXPECT_EQ(req.path, "/files/a  b");
}

TEST_F(HttpRequestParseTest, PercentDecodedQueryString) {
    auto req = http_request::parse("GET /search?q=hello%20world HTTP/1.1\r\nHost: test\r\n\r\n");
    EXPECT_EQ(req.path, "/search");
    EXPECT_EQ(req.query, "q=hello%20world");
}

TEST_F(HttpRequestParseTest, IsKeepAliveDefaultForHttp11) {
    auto req = http_request::parse("GET / HTTP/1.1\r\nHost: test\r\n\r\n");
    EXPECT_TRUE(req.is_keep_alive());
}

TEST_F(HttpRequestParseTest, CloseForHttp11WithConnectionClose) {
    auto req = http_request::parse("GET / HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n");
    EXPECT_FALSE(req.is_keep_alive());
}

TEST_F(HttpRequestParseTest, IsKeepAliveConsidersRepeatedConnectionFields) {
    auto req = http_request::parse("GET / HTTP/1.1\r\nHost: test\r\nConnection: upgrade\r\nConnection: close\r\n\r\n");
    EXPECT_FALSE(req.is_keep_alive());
}

class HttpResponseTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpResponseTest, DefaultResponseIsPersistentConnection) {
    http_response resp;
    EXPECT_TRUE(resp.header("Connection").empty());
    EXPECT_EQ(resp.status, http_status::not_found);
}

TEST_F(HttpResponseTest, NormalResponseIncludesStatusLine) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.body = "Hello";
    auto result = resp.to_string();
    EXPECT_TRUE(result.starts_with("HTTP/1.1 200 OK\r\n"));
}

TEST_F(HttpResponseTest, ResponseIncludesContentLength) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.body = "ABCDEFG";
    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Content-Length: 7\r\n"));
}

TEST_F(HttpResponseTest, BodyViewUsesExternalStorageAndLength) {
    const string payload(65536, 'x');
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_body_view(payload.view());

    const auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Content-Length: 65536\r\n"));
    EXPECT_EQ(resp.body_view().size(), payload.size());
    EXPECT_TRUE(resp.body.empty());
}

TEST_F(HttpResponseTest, RedirectResponseUsesCorrectStatus) {
    http_response resp;
    resp.status = http_status::moved_permanent;
    resp.status_message = "Moved Permanently";
    resp.redirect_url = "https://example.com/new";
    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("301 Moved Permanently"));
    EXPECT_TRUE(result.contains("Location: https://example.com/new"));
    EXPECT_FALSE(result.contains("Hello"));
}

TEST_F(HttpResponseTest, RedirectResponseExcludesBody) {
    http_response resp;
    resp.redirect_url = "https://example.com";
    resp.body = "should not appear";
    auto result = resp.to_string();
    EXPECT_FALSE(result.contains("should not appear"));
}

TEST_F(HttpResponseTest, RedirectWithNonRedirectStatusUsesFoundReason) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.redirect_url = "https://example.com/new";
    auto result = resp.to_string();
    EXPECT_TRUE(result.starts_with("HTTP/1.1 302 Found\r\n"));
}

TEST_F(HttpResponseTest, NoContentResponseOmitsBody) {
    http_response resp;
    resp.status = http_status::no_content;
    resp.status_message = "No Content";
    resp.body = "must not be sent";
    auto result = resp.to_string();
    EXPECT_TRUE(result.ends_with("\r\n\r\n"));
    EXPECT_FALSE(result.contains("must not be sent"));
    EXPECT_FALSE(resp.allows_body());
}

TEST_F(HttpResponseTest, NotModifiedResponseOmitsBody) {
    http_response resp;
    resp.status = http_status::not_modified;
    resp.status_message = "Not Modified";
    resp.body = "must not be sent";
    auto result = resp.to_string();
    EXPECT_TRUE(result.ends_with("\r\n\r\n"));
    EXPECT_FALSE(result.contains("must not be sent"));
}

TEST_F(HttpResponseTest, ContinueResponseHasNoContentLength) {
    http_response resp;
    resp.status = http_status::continue_;
    auto result = resp.to_string();
    EXPECT_TRUE(result.starts_with("HTTP/1.1 100 Continue\r\n"));
    EXPECT_FALSE(result.contains("Content-Length"));
}

TEST_F(HttpResponseTest, TunnelResponseSuppressesContentLength) {
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "Connection Established";
    resp.suppress_content_length = true;
    auto result = resp.to_string();
    EXPECT_TRUE(result.starts_with("HTTP/1.1 200 Connection Established\r\n"));
    EXPECT_FALSE(result.contains("Content-Length"));
}

TEST_F(HttpResponseTest, ChunkedResponseDropsContentLength) {
    http_response resp;
    resp.status = http_status::ok;
    resp.chunked_encoding = true;
    resp.set_header("Content-Length", "11");
    resp.body = "hello-world";
    const auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Transfer-Encoding: chunked"));
    EXPECT_FALSE(result.contains("Content-Length"));
}

TEST_F(HttpResponseTest, StreamingResponseDropsContentLength) {
    http_response resp;
    resp.status = http_status::ok;
    resp.set_header("Content-Length", "11");
    resp.set_sse();
    resp.stream_body = [](const http_response::body_writer& write) { static_cast<void>(write("data: x\n\n")); };
    const auto result = resp.build_header_string();
    EXPECT_TRUE(result.contains("Transfer-Encoding: chunked"));
    EXPECT_FALSE(result.contains("Content-Length"));
}

TEST_F(HttpResponseTest, SetContentTypeWithContentObject) {
    http_response resp;
    resp.set_content_type(http_content::JSON_APP());
    EXPECT_EQ(resp.header("Content-Type"), "application/json");
}

TEST_F(HttpResponseTest, SetContentTypeWithString) {
    http_response resp;
    resp.set_content_type("application/octet-stream");
    EXPECT_EQ(resp.header("Content-Type"), "application/octet-stream");
}

TEST_F(HttpResponseTest, CookieInResponseIsSerialized) {
    http_response resp;
    http_cookie c;
    c.name = http_cookie_name{"session"};
    c.value = "abc";
    c.path = "/";
    resp.cookies.push_back(c);
    auto result = resp.to_string();
    EXPECT_TRUE(result.contains("Set-Cookie: session=abc; Path=/"));
}

TEST_F(HttpResponseTest, NotModifiedNoContentLength) {
    http_response resp;
    resp.status = http_status::not_modified;
    resp.status_message = "Not Modified";
    auto result = resp.to_string();
    EXPECT_FALSE(result.contains("Content-Length"));
}

TEST_F(HttpResponseTest, ResponseVersionMatchesRequest) {
    http_response resp;
    resp.version = "HTTP/1.0";
    resp.status = http_status::ok;
    resp.status_message = "OK";
    auto result = resp.to_string();
    EXPECT_TRUE(result.starts_with("HTTP/1.0 200 OK"));
}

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

TEST(SseEventFormat, BasicDataEvent) { EXPECT_EQ(sse_event("hello"), "data: hello\n\n"); }

TEST(SseEventFormat, MultiLineDataEvent) {
    EXPECT_EQ(sse_event("line one\nline two"), "data: line one\ndata: line two\n\n");
    EXPECT_EQ(sse_event("line one\r\nline two"), "data: line one\ndata: line two\n\n");
}

TEST(SseEventFormat, AllFieldsAndMultiLineData) {
    sse_event_fields fields;
    fields.event = "update";
    fields.id = "42";
    fields.retry = milliseconds{3000};
    fields.data = {"first", "second"};
    EXPECT_EQ(sse_event(fields), "event: update\nid: 42\nretry: 3000\ndata: first\ndata: second\n\n");
}

TEST(SseEventFormat, EmptyDataStillProducesADataField) { EXPECT_EQ(sse_event(""), "data: \n\n"); }

TEST(SseEventFormat, RejectsFieldInjection) {
    sse_event_fields fields;
    fields.event = "bad\nevent";
    EXPECT_THROW(static_cast<void>(sse_event(fields)), http_exception);

    sse_event_fields id_fields;
    id_fields.id = "bad\rvalue";
    EXPECT_THROW(static_cast<void>(sse_event(id_fields)), http_exception);
}

TEST(SseEventFormat, CommentFrameForHeartbeats) {
    EXPECT_EQ(sse_comment("keep-alive"), ": keep-alive\n\n");
    EXPECT_THROW(static_cast<void>(sse_comment("bad\ncomment")), http_exception);
}

TEST(SseResponseConfig, StreamingHeadersUseChunkedWithoutContentLength) {
    http_response response;
    response.status = http_status::ok;
    response.set_sse_stream([](function<bool(string_view)> /*write*/) {});
    EXPECT_TRUE(response.is_streaming());

    const string header = response.build_header_string();
    EXPECT_NE(header.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_NE(header.find("Cache-Control: no-cache"), sv_npos);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(header.find("Content-Length"), sv_npos);
}

TEST(SseResponseConfig, StreamingBodyImpliesChunkedFraming) {
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [](function<bool(string_view)> /*write*/) {};

    const string serialized = response.to_string();
    EXPECT_NE(serialized.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(serialized.find("Content-Length"), sv_npos);
    const size_t header_end = serialized.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    EXPECT_EQ(serialized.substr(header_end + 4), "0\r\n\r\n");
}

TEST(SseResponseConfig, HeadRequestKeepsHeadersWithoutRunningProducer) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    atomic<bool> produced{false};
    server.router().head("/events", [&produced](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([&produced](function<bool(string_view)> write) {
            produced = true;
            static_cast<void>(write(sse_event("unexpected").view()));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("HEAD /events HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string response = receive_until(client, "\r\n\r\n", milliseconds(2000));
    EXPECT_NE(response.find("HTTP/1.1 200 OK"), sv_npos);
    EXPECT_NE(response.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_EQ(response.find("\r\n\r\n") + 4, response.size());
    EXPECT_FALSE(produced);
    server.stop();
}

TEST(Http1SseStreaming, ChunkedEventsAreFramedAndTerminated) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    server.router().get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("one").view()));
            static_cast<void>(write(sse_event("two").view()));
            static_cast<void>(write(""));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\n\r\n"));

    const string raw = receive_until(client, "\r\n0\r\n\r\n", milliseconds(3000));
    const size_t header_end = raw.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    const string_view header = string_view(raw.data(), header_end);
    EXPECT_NE(header.find("HTTP/1.1 200 OK"), sv_npos);
    EXPECT_NE(header.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_NE(header.find("Cache-Control: no-cache"), sv_npos);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(header.find("Content-Length"), sv_npos);

    const string body = decode_chunked(string_view(raw.data() + header_end + 4, raw.size() - header_end - 4));
    EXPECT_EQ(body, sse_event("one") + sse_event("two"));
    client.disconnect();
    server.stop();
}

TEST(Http1Dispatch, PreservesAndPersistsSessionAcrossForward) {
    for (bool async: {false, true}) {
        reactor ctx;
        http_server server(ports(0), ctx, 1);
        server.enable_async_http1 = async;
        auto store = make_unique<memory_session_store>();
        auto* store_ptr = store.get();
        server.set_session_store(move(store));
        server.router().get("/start", [](http_request& request, http_response& response) {
            request.session->set("state", "forwarded");
            response.forward_path = "/finish";
        });
        server.router().get("/finish", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            const auto* session = request.session.materialized();
            response.body = session ? string(session->get("state")) : "missing session";
        });
        ASSERT_TRUE(server.start());

        reactor client_ctx;
        tcp_client client(client_ctx);
        client.set_recv_timeout(milliseconds(2000));
        ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.send_all("GET /start HTTP/1.1\r\nHost: test\r\nConnection: close\r\n"
                                    "traceparent: 00-4bf92f3577b34da6a3ce929d0e0e4736-00f067aa0ba902b7-01\r\n\r\n"));
        const string raw = receive_until(client, "\r\n\r\nforwarded", milliseconds(3000));
        const string_view cookie_prefix = "Set-Cookie: JSESSIONID=";
        const size_t cookie = raw.find(cookie_prefix);
        ASSERT_NE(cookie, sv_npos) << raw.data();
        const size_t begin = cookie + cookie_prefix.size();
        const size_t end = raw.find(';', begin);
        ASSERT_NE(end, sv_npos);
        const auto saved = store_ptr->load(raw.substr(begin, end - begin));
        ASSERT_TRUE(saved.has_value());
        EXPECT_EQ(saved->get("state"), "forwarded");
        EXPECT_NE(raw.find("\r\n\r\nforwarded"), sv_npos);
        EXPECT_TRUE(raw.lowercase().contains("traceparent: 00-4bf92f3577b34da6a3ce929d0e0e4736-"));
        client.disconnect();
        server.stop();
    }
}

TEST(Http1SseStreaming, AsyncEventDrivenPathStreamsChunked) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.enable_async_http1 = true;
    server.body_read_timeout = milliseconds(500);
    server.router().get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("alpha").view()));
            static_cast<void>(write(sse_event("beta").view()));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string raw = receive_until(client, "\r\n0\r\n\r\n", milliseconds(3000));
    const size_t header_end = raw.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    const string_view header = string_view(raw.data(), header_end);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    const string body = decode_chunked(string_view(raw.data() + header_end + 4, raw.size() - header_end - 4));
    EXPECT_EQ(body, sse_event("alpha") + sse_event("beta"));
    client.disconnect();
    server.stop();
}

TEST(Http1SseStreaming, ProducerStopsWhenClientDisconnects) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    atomic<int> produced{0};
    atomic<bool> aborted{false};
    const string large_payload(8192, 'x');
    const string large_event = sse_event(large_payload.view());
    server.router().get("/events", [&produced, &aborted, &large_event](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([&produced, &aborted, &large_event](function<bool(string_view)> write) {
            for (int i = 0; i < 2000; ++i) {
                if (!write(large_event.view())) {
                    aborted = true;
                    return;
                }
                produced.fetch_add(1);
                this_thread::sleep_for(milliseconds(2));
            }
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\n\r\n"));

    const string first = receive_until(client, "data: ", milliseconds(3000));
    ASSERT_NE(first.find("data: "), sv_npos);
    client.socket().shutdown_both();
    client.disconnect();

    for (int i = 0; i < 500 && !aborted; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_TRUE(aborted) << "producer wrote " << produced.load() << " chunks after the client disconnected";
    EXPECT_LT(produced.load(), 2000);
    server.stop();
}

TEST(Http2Streaming, SendsHeadersThenDataThenEndStream) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    router.get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("one").view()));
            static_cast<void>(write(sse_event("two").view()));
        });
    });
    harness.conn->set_router(&router);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("/events"), true));

    const auto frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_EQ(frames[0].stream_id, 1u);

    hpack_decoder decoder;
    hpack_error decode_error = hpack_error::none;
    vector<hpack_header_field> response_headers;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), response_headers, decode_error));
    bool has_status = false;
    bool has_content_type = false;
    for (const auto& header: response_headers) {
        if (header.name == ":status") {
            has_status = header.value == "200";
        } else if (header.name == "content-type") {
            has_content_type = header.value == "text/event-stream";
        }
        EXPECT_NE(header.name, "content-length");
        EXPECT_NE(header.name, "transfer-encoding");
    }
    EXPECT_TRUE(has_status);
    EXPECT_TRUE(has_content_type);

    string body;
    size_t data_frames = 0;
    bool saw_end_stream = false;
    for (size_t i = 1; i < frames.size(); ++i) {
        if (frames[i].type != http2_frame_type::data) {
            continue;
        }
        ++data_frames;
        body.append(frames[i].payload.begin(), frames[i].payload.end());
        saw_end_stream = saw_end_stream || (frames[i].flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_GE(data_frames, 2u);
    EXPECT_EQ(body, sse_event("one") + sse_event("two"));
    EXPECT_TRUE(saw_end_stream);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2Streaming, StopsProducerAtFlowControlBackpressureAndResumesOnWindowUpdate) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    vector<bool> write_results;
    const string chunk(6, 'a');
    router.get("/events", [&write_results, &chunk](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [&write_results, &chunk](function<bool(string_view)> write) {
            for (int i = 0; i < 20; ++i) {
                const bool accepted = write(chunk.view());
                write_results.push_back(accepted);
                if (!accepted) {
                    return;
                }
            }
        };
    });
    harness.conn->set_router(&router);
    harness.conn->set_stream_backpressure_limit(4_B);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());
    harness.feed(make_settings({{http2_settings_id::initial_window_size, 8}}));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("/events"), true));

    auto frames = harness.take_frames();
    size_t data_bytes = 0;
    bool saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type != http2_frame_type::data) {
            continue;
        }
        data_bytes += frame.payload.size();
        saw_end_stream = saw_end_stream || (frame.flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_EQ(data_bytes, 8u);
    EXPECT_FALSE(saw_end_stream);
    ASSERT_EQ(write_results.size(), 3u);
    EXPECT_TRUE(write_results[0]);
    EXPECT_TRUE(write_results[1]);
    EXPECT_FALSE(write_results[2]);
    EXPECT_FALSE(harness.conn->is_closed());

    harness.feed(make_window_update(1, 100_B));
    frames = harness.take_frames();
    size_t remaining_bytes = 0;
    saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type != http2_frame_type::data) {
            continue;
        }
        remaining_bytes += frame.payload.size();
        saw_end_stream = saw_end_stream || (frame.flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_EQ(remaining_bytes, 10u);
    EXPECT_TRUE(saw_end_stream);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2Streaming, ProducerExceptionResetsStream) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    router.get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("partial").view()));
            NEFORCE_THROW_EXCEPTION(value_exception("producer failed"));
        };
    });
    harness.conn->set_router(&router);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("/events"), true));

    const auto frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    bool saw_reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream) {
            saw_reset = true;
            ASSERT_GE(frame.payload.size(), 4u);
            const uint32_t error =
                    (static_cast<uint32_t>(frame.payload[0]) << 24) | (static_cast<uint32_t>(frame.payload[1]) << 16) |
                    (static_cast<uint32_t>(frame.payload[2]) << 8) | static_cast<uint32_t>(frame.payload[3]);
            EXPECT_EQ(error, static_cast<uint32_t>(http2_error::internal_error));
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

class ProblemDetailsTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ProblemDetailsTest, SetsStatusContentTypeAndStandardMembers) {
    http_response response;
    response.set_problem_detail("https://example.com/probs/out-of-credit", "Out of credit", "Your balance is too low",
                                "/accounts/123", http_status::forbidden);

    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    EXPECT_EQ(response.status_message, "Forbidden");
    EXPECT_EQ(response.header("Content-Type"), "application/problem+json");
    EXPECT_TRUE(response.body.contains("\"type\":\"https://example.com/probs/out-of-credit\""));
    EXPECT_TRUE(response.body.contains("\"title\":\"Out of credit\""));
    EXPECT_TRUE(response.body.contains("\"status\":403"));
    EXPECT_TRUE(response.body.contains("\"detail\":\"Your balance is too low\""));
    EXPECT_TRUE(response.body.contains("\"instance\":\"/accounts/123\""));
}

TEST_F(ProblemDetailsTest, FillsBlankTypeAndTitleFromStatus) {
    http_response response;
    response.set_problem_detail("", "", "", "", http_status::internal_server_error);

    EXPECT_TRUE(response.body.contains("\"type\":\"about:blank\""));
    EXPECT_TRUE(response.body.contains("\"title\":\"Internal Server Error\""));
    EXPECT_TRUE(response.body.contains("\"status\":500"));
    EXPECT_FALSE(response.body.contains("\"detail\""));
    EXPECT_FALSE(response.body.contains("\"instance\""));
}

TEST_F(ProblemDetailsTest, EscapesStandardMemberValues) {
    const string detail = "line1\nline2\ttabbed \"quoted\" \\backslash";
    http_response response;
    response.set_problem_detail("about:blank", "Quote \"title\"", detail, "/a?x=1&y=2", http_status::bad_request);

    EXPECT_TRUE(response.body.contains("\\\"title\\\""));

    json_parser parser(response.body.view());
    auto document = parser.try_parse();
    ASSERT_TRUE(document.has_value());
    const auto* parsed_detail = document.value().root().as_object().get_member("detail");
    ASSERT_NE(parsed_detail, nullptr);
    EXPECT_EQ(parsed_detail->as_string().get_value(), detail.view());
}

TEST_F(ProblemDetailsTest, EscapesExtensionValues) {
    http_problem_extensions extensions;
    extensions["balance"] = "30";
    extensions["note"] = "say \"hi\" \\ bye";

    http_response response;
    response.set_problem_detail("about:blank", "Forbidden", "insufficient funds", "/accounts/7", http_status::forbidden,
                                extensions);

    EXPECT_TRUE(response.body.contains("\"balance\":\"30\""));

    json_parser parser(response.body.view());
    auto document = parser.try_parse();
    ASSERT_TRUE(document.has_value());
    const auto* note = document.value().root().as_object().get_member("note");
    ASSERT_NE(note, nullptr);
    EXPECT_EQ(note->as_string().get_value(), string_view("say \"hi\" \\ bye"));
}

TEST_F(ProblemDetailsTest, IgnoresReservedExtensionKeys) {
    http_problem_extensions extensions;
    extensions["type"] = "https://evil.example/probs";
    extensions["status"] = "599";
    extensions["errors"] = "not-an-array";

    http_response response;
    response.set_problem_detail("", "", "detail", "", http_status::not_found, extensions);

    EXPECT_TRUE(response.body.contains("\"type\":\"about:blank\""));
    EXPECT_TRUE(response.body.contains("\"status\":404"));
    EXPECT_FALSE(response.body.contains("evil.example"));
    EXPECT_FALSE(response.body.contains("599"));
    EXPECT_FALSE(response.body.contains("not-an-array"));
}

TEST_F(ProblemDetailsTest, ErrorsArraySerializesFieldReasonAndCode) {
    vector<http_problem_field_error> errors;
    errors.push_back({"query.page", "must be an integer", "type"});
    errors.push_back({"body.name", "field is required", ""});

    http_response response;
    response.set_problem_detail("about:blank", "Bad Request", "Request validation failed", "/users",
                                http_status::bad_request, errors);

    EXPECT_TRUE(response.body.contains(
            "\"errors\":[{\"field\":\"query.page\",\"reason\":\"must be an integer\",\"code\":\"type\"},"
            "{\"field\":\"body.name\",\"reason\":\"field is required\"}]"));

    json_parser parser(response.body.view());
    auto document = parser.try_parse();
    ASSERT_TRUE(document.has_value());
    const auto* array = document.value().root().as_object().get_member("errors");
    ASSERT_NE(array, nullptr);
    ASSERT_TRUE(array->is_array());
    ASSERT_EQ(array->as_array().size(), 2u);
    const auto* second = array->as_array().get_element(1);
    ASSERT_NE(second, nullptr);
    const auto* field = second->as_object().get_member("field");
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(field->as_string().get_value(), string_view("body.name"));
}

TEST_F(ProblemDetailsTest, SerializesProblemResponseWithContentLength) {
    http_response response;
    response.set_problem_detail("about:blank", "Bad Request", "detail", "/x", http_status::bad_request);

    const string wire = response.to_string();
    EXPECT_TRUE(wire.starts_with("HTTP/1.1 400 Bad Request\r\n"));
    EXPECT_TRUE(wire.contains("Content-Type: application/problem+json\r\n"));
    EXPECT_TRUE(wire.contains(string("Content-Length: ") + to_string(response.body.size()) + "\r\n"));
    EXPECT_TRUE(wire.ends_with(response.body));
}

TEST_F(ProblemDetailsTest, ClearsPreviousBodyAndStreamingState) {
    http_response response;
    response.body = "old body";
    response.chunked_encoding = true;
    response.suppress_content_length = true;

    response.set_problem_detail("about:blank", "Bad Request", "new detail", "/x", http_status::bad_request);

    EXPECT_FALSE(response.body.contains("old body"));
    const string wire = response.to_string();
    EXPECT_FALSE(wire.contains("Transfer-Encoding: chunked"));
    EXPECT_TRUE(wire.contains("Content-Length: "));
}

TEST_F(HttpResponseTest, RejectsHeaderInjection) {
    http_response response;
    EXPECT_THROW(response.set_header("X-Test", "ok\r\nInjected: yes"), http_exception);

    http_response direct;
    direct.headers["X-Test"] = "ok\r\nInjected: yes";
    EXPECT_THROW(static_cast<void>(direct.build_header_string()), http_exception);

    http_response redirect;
    redirect.redirect_url = "https://example.com/\r\nInjected: yes";
    EXPECT_THROW(static_cast<void>(redirect.build_header_string()), http_exception);

    http_response trailer;
    trailer.chunked_encoding = true;
    trailer.trailers["X-Test"] = "ok\r\nInjected: yes";
    EXPECT_THROW(static_cast<void>(trailer.to_string()), http_exception);
}
