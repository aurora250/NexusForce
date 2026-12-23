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

TEST_F(HttpCompressFilterTest, BrotliSmallBodyBelowMinSizeNotCompressed) {
    compress_filter filter;
    filter.min_size = 4_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br, gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = "small";

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body, "small");
}

TEST_F(HttpCompressFilterTest, BrotliEqualQualityPreferred) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip, br");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
#    ifdef NEFORCE_SUPPORT_BROTLI
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
    EXPECT_TRUE(resp.header("Vary").contains("Accept-Encoding"));
    EXPECT_FALSE(resp.body.empty());
    EXPECT_LT(resp.body.size(), string(2048, 'A').size());
#    else
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
#    endif
}

TEST_F(HttpCompressFilterTest, HigherGzipQualityBeatsBrotli) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br;q=0.5, gzip;q=1");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'B');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, BrotliZeroQualityFallsBackToGzip) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br;q=0, gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'C');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, StarQualityEnablesBestSupportedEncoding) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "*");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'D');

    filter.post_filter(req, resp);
#    ifdef NEFORCE_SUPPORT_BROTLI
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
#    else
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
#    endif
}

TEST_F(HttpCompressFilterTest, UnavailableBrotliFallsBackToGzip) {
#    ifdef NEFORCE_SUPPORT_BROTLI
    GTEST_SKIP() << "brotli is enabled; fallback path is not applicable";
#    else
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br, gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'E');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
#    endif
}

TEST_F(HttpCompressFilterTest, BrotliOnlyRequestFallsBackToIdentity) {
#    ifdef NEFORCE_SUPPORT_BROTLI
    GTEST_SKIP() << "brotli is enabled; identity fallback is not applicable";
#    else
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'F');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body, string(2048, 'F'));
#    endif
}

TEST_F(HttpCompressFilterTest, BrotliOnlyWithIdentityRejectedIsNotAcceptable) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "br, identity;q=0");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'G');

    filter.post_filter(req, resp);
#    ifdef NEFORCE_SUPPORT_BROTLI
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
#    else
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 406u);
    EXPECT_TRUE(resp.body.empty());
    EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");
#    endif
}

TEST_F(HttpCompressFilterTest, DisabledFilterDoesNothing) {
    compress_filter filter;
    filter.enabled = false;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body.size(), 2048u);
}

TEST_F(HttpCompressFilterTest, HeadRequestIsNotCompressed) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.method = http_method::HEAD();
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body.size(), 2048u);
}

TEST_F(HttpCompressFilterTest, NonOkStatusIsNotCompressed) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::partial_content;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.status, http_status::partial_content);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, ExistingContentEncodingIsPreserved) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.set_header("Content-Encoding", "br");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
    EXPECT_EQ(resp.body.size(), 2048u);
}

TEST_F(HttpCompressFilterTest, EmptyBodyWithZeroMinSizeIsNotCompressed) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body.clear();

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_TRUE(resp.body.empty());
}

TEST_F(HttpCompressFilterTest, EmptyContentTypeIsCompressible) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.headers.clear();
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, AdditionalBinaryContentTypesAreSkipped) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.body = string(2048, 'A');
    const char* skipped[] = {"video/mp4",        "audio/mpeg",        "application/zip",
                             "application/gzip", "application/x-tar", "application/octet-stream",
                             "font/woff2"};
    for (const char* type: skipped) {
        resp.set_content_type(string(type));
        resp.set_header("Content-Encoding", "");
        resp.body = string(2048, 'A');
        filter.post_filter(req, resp);
        EXPECT_TRUE(resp.header("Content-Encoding").empty()) << type;
    }
}

TEST_F(HttpCompressFilterTest, InvalidQualityFallsBackToUncompressed) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    req.set_header("Accept-Encoding", "gzip;q=abc");
    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());

    req.set_header("Accept-Encoding", "gzip;q=2");
    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());

    req.set_header("Accept-Encoding", "gzip;q=-1");
    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
}

TEST_F(HttpCompressFilterTest, ExtraQualityParametersAreIgnored) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip;level=9");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");

    req.set_header("Accept-Encoding", "gzip;foo=bar;q=0.5");
    resp.set_header("Content-Encoding", "");
    resp.body = string(2048, 'A');
    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, DeflateSelectedWhenHighestQuality) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "deflate;q=0.9, gzip;q=0.8");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "deflate");
    EXPECT_EQ(resp.header("Content-Length"), to_string(resp.body.size()));
}

TEST_F(HttpCompressFilterTest, IdentityOnlyLeavesBodyUnchanged) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "identity");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body.size(), 2048u);
    EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");
}

TEST_F(HttpCompressFilterTest, AllCodingsRejectedReturnsNotAcceptable) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "identity;q=0");
    http_response resp;
    resp.status = http_status::ok;
    resp.status_message = "OK";
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.status, http_status::not_acceptable);
    EXPECT_EQ(resp.status_message, "Not Acceptable");
    EXPECT_TRUE(resp.body.empty());
    EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");

    req.set_header("Accept-Encoding", "*;q=0");
    resp.status = http_status::ok;
    resp.body = string(2048, 'A');
    filter.post_filter(req, resp);
    EXPECT_EQ(resp.status, http_status::not_acceptable);
}

TEST_F(HttpCompressFilterTest, IdentityRejectedButGzipAllowed) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "identity;q=0, gzip;q=0.4");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, ChunkedResponseDropsContentLength) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.chunked_encoding = true;
    resp.set_content_type("text/plain");
    resp.set_header("Content-Length", "2048");
    resp.set_header("X-Keep", "yes");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
    EXPECT_TRUE(resp.header("Content-Length").empty());
    EXPECT_EQ(resp.header("X-Keep"), "yes");
}

TEST_F(HttpCompressFilterTest, StrongEtagBecomesWeak) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.set_header("ETag", "\"abc\"");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("ETag"), "W/\"abc\"");
}

TEST_F(HttpCompressFilterTest, WeakEtagIsPreserved) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.set_header("ETag", "W/\"abc\"");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("ETag"), "W/\"abc\"");
}

TEST_F(HttpCompressFilterTest, VaryHeaderIsMergedAndDeduplicated) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip");

    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.set_header("Vary", "Origin");
    resp.body = string(2048, 'A');
    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Vary"), "Origin, Accept-Encoding");

    resp.status = http_status::ok;
    resp.set_header("Content-Encoding", "");
    resp.set_header("Vary", "Origin, Accept-Encoding");
    resp.body = string(2048, 'A');
    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Vary"), "Origin, Accept-Encoding");
}

TEST_F(HttpCompressFilterTest, StarQualityWithExplicitOverride) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "*;q=1, gzip;q=0.2");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
#    ifdef NEFORCE_SUPPORT_BROTLI
    EXPECT_EQ(resp.header("Content-Encoding"), "br");
#    else
    EXPECT_EQ(resp.header("Content-Encoding"), "deflate");
#    endif
}

TEST_F(HttpCompressFilterTest, EmptyQualityParameterDefaultsToOne) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "gzip;");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");

    req.set_header("Accept-Encoding", "gzip;q=");
    http_response empty_value;
    empty_value.status = http_status::ok;
    empty_value.set_content_type("text/plain");
    empty_value.body = string(2048, 'A');
    filter.post_filter(req, empty_value);
    EXPECT_EQ(empty_value.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, EmptyCodingItemsAreSkipped) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", ",,gzip,,");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, UnknownCodingsAreIgnored) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "compress;q=1, zstd;q=0.9, gzip;q=0.5");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
}

TEST_F(HttpCompressFilterTest, StarWithAllExplicitCodingsUsesExplicitQualities) {
    compress_filter filter;
    filter.min_size = 0_KB;

    http_request req;
    req.set_header("Accept-Encoding", "*;q=0.1, br;q=0.2, gzip;q=0.3, deflate;q=0.4, identity;q=0.1");
    http_response resp;
    resp.status = http_status::ok;
    resp.set_content_type("text/plain");
    resp.body = string(2048, 'A');

    filter.post_filter(req, resp);
    EXPECT_EQ(resp.header("Content-Encoding"), "deflate");
}

TEST_F(HttpCompressFilterTest, BrotliQualityIsClampedToEncoderRange) {
#    ifdef NEFORCE_SUPPORT_BROTLI
    compress_filter filter;
    filter.min_size = 0_KB;
    http_request req;
    req.set_header("Accept-Encoding", "br");

    filter.brotli_quality = -100;
    http_response low;
    low.status = http_status::ok;
    low.set_content_type("text/plain");
    low.body = string(2048, 'A');
    filter.post_filter(req, low);
    EXPECT_EQ(low.header("Content-Encoding"), "br");
    EXPECT_FALSE(low.body.empty());
    EXPECT_LT(low.body.size(), string(2048, 'A').size());

    filter.brotli_quality = 100;
    http_response high;
    high.status = http_status::ok;
    high.set_content_type("text/plain");
    high.body = string(2048, 'A');
    filter.post_filter(req, high);
    EXPECT_EQ(high.header("Content-Encoding"), "br");
    EXPECT_FALSE(high.body.empty());
    EXPECT_LT(high.body.size(), string(2048, 'A').size());
#    else
    GTEST_SKIP() << "brotli is not enabled";
#    endif
}

#endif
