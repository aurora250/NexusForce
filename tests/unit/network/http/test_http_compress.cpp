#ifdef NEFORCE_SUPPORT_ZLIB
#    include <NeForce/network/http/http_compress.hpp>
#    include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class HttpCompressFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpCompressFilterTest, CompressibleContentTypes) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip, deflate");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::HTML_TEXT());
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_FALSE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, SmallBodyBelowMinSizeNotCompressed) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 4_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::HTML_TEXT());
    resp.body = "small";

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, NoAcceptEncodingSkipsCompression) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type(http_content::HTML_TEXT());
    resp.body = string(2048, 'B');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, AlreadyCompressedContentTypeSkipped) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type("image/png");
    resp.body = string(2048, 'C');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, QZeroRejectsEncoding) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip;q=0");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'C');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, QZeroWithFallback) {
    compress_filter filter;
    filter.enabled = true;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip;q=0, deflate");

    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'C');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "deflate");
}

#endif
