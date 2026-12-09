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
