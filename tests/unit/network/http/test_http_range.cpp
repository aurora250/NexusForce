#include <NeForce/network/http/http_range.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class HttpRangeTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpRangeTest, ParseSingleRange) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-1023", 4096, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1023u);
}

TEST_F(HttpRangeTest, ParseMultiRange) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-1023,2048-4095", 8192, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1023u);
    EXPECT_EQ(ranges[1].start, 2048u);
    EXPECT_EQ(ranges[1].end, 4095u);
}

TEST_F(HttpRangeTest, ParseSuffixRange) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=-500", 4096, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 3596u);
    EXPECT_EQ(ranges[0].end, 4095u);
}

TEST_F(HttpRangeTest, ParseOpenEndedRange) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=1024-", 4096, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 1024u);
    EXPECT_EQ(ranges[0].end, 4095u);
}

TEST_F(HttpRangeTest, ParseInvalidRangeIsIgnored) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=invalid", 4096, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, ParseEmptyHeaderIsIgnored) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("", 4096, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, BuildContentRangeHeader) {
    byte_range r{0, 1023};
    auto hdr = build_content_range(r, 4096);
    EXPECT_EQ(hdr, "bytes 0-1023/4096");
}

TEST_F(HttpRangeTest, BuildMultipartRanges) {
    vector<byte_range> ranges = {{0, 99}, {200, 299}};
    auto body = build_multipart_ranges(ranges, "text/plain", "BOUNDARY", [](const byte_range& r) -> string {
        return "chunk_" + to_string(r.start) + "_" + to_string(r.end);
    });
    EXPECT_TRUE(body.contains("--BOUNDARY\r\n"));
    EXPECT_TRUE(body.contains("Content-Type: text/plain\r\n"));
    EXPECT_TRUE(body.contains("Content-Range: bytes 0-99/"));
    EXPECT_TRUE(body.contains("chunk_0_99"));
    EXPECT_TRUE(body.contains("Content-Range: bytes 200-299/"));
    EXPECT_TRUE(body.contains("chunk_200_299"));
    EXPECT_TRUE(body.ends_with("--BOUNDARY--\r\n"));
}
