#include <NeForce/network/http/http_client_message.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

TEST(HttpClientRequestTest, DefaultMethodIsGet) {
    http_client_request req;
    EXPECT_TRUE(req.method.is_get());
    EXPECT_EQ(req.path, "/");
    EXPECT_EQ(req.version, "HTTP/1.1");
}

TEST(HttpClientRequestTest, BuildFullPathWithNoParams) {
    http_client_request req;
    req.path = "/api/users";
    auto result = req.build_full_path();
    EXPECT_EQ(result, "/api/users");
}

TEST(HttpClientRequestTest, BuildFullPathWithQueryParams) {
    http_client_request req;
    req.path = "/search";
    req.query_params["q"] = "hello world";
    req.query_params["page"] = "1";
    auto result = req.build_full_path();
    EXPECT_TRUE(result.starts_with("/search?"));
    EXPECT_TRUE(result.contains("q="));
    EXPECT_TRUE(result.contains("page=1"));
}

TEST(HttpClientRequestTest, QueryParamEncodingIsCorrectDirection) {
    http_client_request req;
    req.path = "/search";
    req.query_params["q"] = "hello world";
    auto result = req.build_full_path();
    EXPECT_TRUE(result.contains("%20") || result.contains("+"));
}

TEST(HttpClientRequestTest, SetAndGetHeaders) {
    http_client_request req;
    req.set_header("Authorization", "Bearer token");
    EXPECT_EQ(req.header("Authorization"), "Bearer token");
    EXPECT_EQ(req.header("X-Nonexistent"), "");
}

TEST(HttpClientResponseTest, DefaultValues) {
    http_client_response resp;
    EXPECT_EQ(resp.http_version_major, 1u);
    EXPECT_EQ(resp.http_version_minor, 1u);
    EXPECT_FALSE(resp.chunked);
    EXPECT_EQ(resp.content_length, 0u);
}

TEST(HttpClientResponseTest, IsSuccessRange) {
    http_client_response resp;
    resp.status = http_status::ok;
    EXPECT_TRUE(resp.is_success());
    resp.status = http_status::created;
    EXPECT_TRUE(resp.is_success());
    resp.status = http_status::not_found;
    EXPECT_FALSE(resp.is_success());
}

TEST(HttpClientResponseTest, IsRedirectRange) {
    http_client_response resp;
    resp.status = http_status::found;
    EXPECT_TRUE(resp.is_redirect());
    resp.status = http_status::moved_permanent;
    EXPECT_TRUE(resp.is_redirect());
    resp.status = http_status::ok;
    EXPECT_FALSE(resp.is_redirect());
}

TEST(HttpClientResponseTest, IsClientErrorRange) {
    http_client_response resp;
    resp.status = http_status::bad_request;
    EXPECT_TRUE(resp.is_client_error());
    resp.status = http_status::ok;
    EXPECT_FALSE(resp.is_client_error());
}

TEST(HttpClientResponseTest, IsServerErrorRange) {
    http_client_response resp;
    resp.status = http_status::internal_server_error;
    EXPECT_TRUE(resp.is_server_error());
    resp.status = http_status::ok;
    EXPECT_FALSE(resp.is_server_error());
}

TEST(HttpClientResponseTest, HeaderHelpersHandleMultipleValuesAndCaseInsensitiveKeys) {
    http_client_response resp;
    EXPECT_TRUE(resp.header("X-Missing").empty());
    EXPECT_TRUE(resp.headers_all("X-Missing").empty());
    EXPECT_FALSE(resp.has_header("X-Missing"));

    resp.headers["X-Multi"] = vector<string>{"first", "second"};
    EXPECT_EQ(resp.header("x-multi"), "first");
    const auto& all = resp.headers_all("X-MULTI");
    ASSERT_EQ(all.size(), 2U);
    EXPECT_EQ(all[0], "first");
    EXPECT_EQ(all[1], "second");
    EXPECT_TRUE(resp.has_header("X-Multi"));

    resp.set_header("x-multi", "replaced");
    ASSERT_EQ(resp.headers_all("X-Multi").size(), 1U);
    EXPECT_EQ(resp.header("X-Multi"), "replaced");

    resp.set_header("Content-Type", "application/json");
    EXPECT_EQ(resp.content_type(), "application/json");
    EXPECT_EQ(resp.header("CONTENT-TYPE"), "application/json");
    EXPECT_TRUE(resp.has_header("content-type"));

    resp.set_header("X-Empty", "");
    EXPECT_TRUE(resp.has_header("X-Empty"));
    EXPECT_TRUE(resp.header("X-Empty").empty());
    EXPECT_EQ(resp.headers_all("X-Empty").size(), 1U);
}

TEST(HttpClientResponseTest, StreamCompletionParticipatesInSuccessClassification) {
    http_client_response resp;
    resp.status = http_status::ok;
    resp.stream_completion = http_stream_completion::not_streaming;
    EXPECT_TRUE(resp.is_success());
    resp.stream_completion = http_stream_completion::complete;
    EXPECT_TRUE(resp.is_success());
    resp.stream_completion = http_stream_completion::cancelled;
    EXPECT_FALSE(resp.is_success());
    resp.stream_completion = http_stream_completion::timed_out;
    EXPECT_FALSE(resp.is_success());
    resp.stream_completion = http_stream_completion::failed;
    EXPECT_FALSE(resp.is_success());

    resp.stream_completion = http_stream_completion::not_streaming;
    resp.status = http_status::no_content;
    EXPECT_TRUE(resp.is_success());
    resp.status = http_status::not_found;
    EXPECT_TRUE(resp.is_client_error());
    EXPECT_FALSE(resp.is_redirect());
    resp.status = http_status::found;
    EXPECT_TRUE(resp.is_redirect());
    EXPECT_FALSE(resp.is_client_error());
    resp.status = http_status::service_unavailable;
    EXPECT_TRUE(resp.is_server_error());
    EXPECT_FALSE(resp.is_success());
}

TEST(HttpClientRequestTest, QueryParamsAndHeadersEdgeCases) {
    http_client_request req;
    req.path = "/api/search";
    EXPECT_EQ(req.scheme, "http");
    EXPECT_EQ(req.build_full_path(), "/api/search");

    req.add_query_param("q", "hello world");
    req.add_query_param("page", "2");
    const string full = req.build_full_path();
    EXPECT_TRUE(full.starts_with("/api/search?"));
    EXPECT_TRUE(full.contains("page=2"));
    EXPECT_TRUE(full.contains("q="));
    EXPECT_TRUE(full.contains("%20") || full.contains("+"));
    EXPECT_FALSE(full.contains("hello world"));

    req.set_header("X-Test", "one");
    EXPECT_EQ(req.header("x-test"), "one");
    req.set_header("x-test", "two");
    EXPECT_EQ(req.header("X-TEST"), "two");
    EXPECT_TRUE(req.header("X-Missing").empty());
    req.add_query_param("q", "replaced");
    EXPECT_TRUE(req.build_full_path().contains("q=replaced"));
}

TEST(HttpClientResponseTest, StatusCategoryBoundaries) {
    http_client_response resp;
    resp.status = static_cast<http_status>(199);
    EXPECT_FALSE(resp.is_success());
    EXPECT_FALSE(resp.is_redirect());
    EXPECT_FALSE(resp.is_client_error());
    EXPECT_FALSE(resp.is_server_error());

    resp.status = static_cast<http_status>(200);
    EXPECT_TRUE(resp.is_success());
    resp.status = static_cast<http_status>(299);
    EXPECT_TRUE(resp.is_success());
    EXPECT_FALSE(resp.is_redirect());

    resp.status = static_cast<http_status>(300);
    EXPECT_FALSE(resp.is_success());
    EXPECT_TRUE(resp.is_redirect());
    resp.status = static_cast<http_status>(399);
    EXPECT_TRUE(resp.is_redirect());
    EXPECT_FALSE(resp.is_client_error());

    resp.status = static_cast<http_status>(400);
    EXPECT_FALSE(resp.is_redirect());
    EXPECT_TRUE(resp.is_client_error());
    resp.status = static_cast<http_status>(499);
    EXPECT_TRUE(resp.is_client_error());
    EXPECT_FALSE(resp.is_server_error());

    resp.status = static_cast<http_status>(500);
    EXPECT_FALSE(resp.is_client_error());
    EXPECT_TRUE(resp.is_server_error());
    resp.status = static_cast<http_status>(599);
    EXPECT_TRUE(resp.is_server_error());

    resp.status = static_cast<http_status>(600);
    EXPECT_FALSE(resp.is_server_error());
    EXPECT_FALSE(resp.is_success());
    EXPECT_FALSE(resp.is_redirect());
}

TEST(HttpClientResponseTest, EmptyHeaderListStillCountsAsPresentHeader) {
    http_client_response resp;
    resp.headers["X-Empty"] = vector<string>{};
    EXPECT_TRUE(resp.has_header("x-empty"));
    EXPECT_TRUE(resp.header("X-Empty").empty());
    EXPECT_TRUE(resp.headers_all("x-empty").empty());
    EXPECT_FALSE(resp.has_header("X-Other"));
    EXPECT_TRUE(resp.header("X-Other").empty());
    EXPECT_TRUE(resp.headers_all("X-Other").empty());

    resp.set_header("X-Empty", "filled");
    ASSERT_EQ(resp.headers_all("x-empty").size(), 1u);
    EXPECT_EQ(resp.header("X-Empty"), "filled");
    resp.set_header("x-empty", "again");
    ASSERT_EQ(resp.headers_all("X-Empty").size(), 1u);
    EXPECT_EQ(resp.header("X-Empty"), "again");
}

TEST(HttpClientResponseTest, ContentTypeHelperHandlesMissingAndPresentHeader) {
    http_client_response resp;
    EXPECT_TRUE(resp.content_type().empty());
    resp.set_header("content-type", "text/plain; charset=utf-8");
    EXPECT_EQ(resp.content_type(), "text/plain; charset=utf-8");
    resp.set_header("CONTENT-TYPE", "application/json");
    EXPECT_EQ(resp.content_type(), "application/json");
}

TEST(HttpClientRequestTest, QueryParamEncodingAndSeparators) {
    http_client_request req;
    req.path = "/search";
    req.add_query_param("a b", "c&d");
    req.add_query_param("empty", "");
    const string full = req.build_full_path();
    EXPECT_TRUE(full.starts_with("/search?"));
    EXPECT_TRUE(full.contains("a%20b=c%26d"));
    EXPECT_TRUE(full.contains("empty="));

    size_t separators = 0;
    size_t pos = 0;
    while ((pos = full.find('&', pos)) != string::npos) {
        ++separators;
        ++pos;
    }
    EXPECT_EQ(separators, 1u);
}

TEST(HttpClientRequestTest, HeaderReplacementKeepsSingleCaseInsensitiveEntry) {
    http_client_request req;
    req.set_header("X-Test", "one");
    req.set_header("x-test", "two");
    req.set_header("X-TEST", "three");
    EXPECT_EQ(req.headers.size(), 1u);
    EXPECT_EQ(req.header("x-test"), "three");
    EXPECT_EQ(req.header("X-Test"), "three");
}
