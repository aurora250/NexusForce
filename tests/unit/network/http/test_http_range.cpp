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

TEST_F(HttpRangeTest, ParseWhitespaceAndUnknownFormsAreIgnored) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes 0-1", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("items=0-1", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("   ", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=-", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=0-1,,2-3", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=01", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=0-1-2", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=a-b", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=abc-5", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=5-xyz", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=-xyz", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=184467440737095516159-", 100, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, ParseTrailingCommaKeepsSatisfiableRanges) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-1,", 100, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
}

TEST_F(HttpRangeTest, ParseUnsatisfiableCases) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=-10", 0, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=0-10", 0, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=0-0", 0, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=-0", 100, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=100-200", 100, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=10-5", 100, ranges), range_parse_result::unsatisfiable);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, ParseClampsRangesToFileSize) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=5-100", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 5u);
    EXPECT_EQ(ranges[0].end, 9u);

    ASSERT_EQ(parse_ranges_ex("bytes=-100", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 9u);

    ASSERT_EQ(parse_ranges_ex("bytes=-10", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 9u);
}

TEST_F(HttpRangeTest, ParseAcceptsWhitespaceAndCaseInsensitiveUnit) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex(" bytes = 0 - 3 ", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 3u);

    ASSERT_EQ(parse_ranges_ex("BYTES=7-", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 7u);
    EXPECT_EQ(ranges[0].end, 9u);
}

TEST_F(HttpRangeTest, ParseRejectsTooManyRanges) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=0-1,3-4", 100, ranges, 1), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
    EXPECT_EQ(parse_ranges_ex("bytes=0-1", 100, ranges, 0), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, BuildEmptyMultipartRanges) {
    const string body = build_multipart_ranges({}, "text/plain", "B", [](const byte_range&) -> string { return ""; });
    EXPECT_EQ(body, "--B--\r\n");
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=2-4", 10, ranges), range_parse_result::ok);
    const string with_total = build_multipart_ranges(
            ranges, "text/plain", "BOUND",
            [](const byte_range& r) -> string { return to_string(r.start) + "-" + to_string(r.end); }, 10);
    EXPECT_TRUE(with_total.contains("Content-Range: bytes 2-4/10\r\n"));
    EXPECT_TRUE(with_total.contains("\r\n\r\n2-4\r\n--BOUND--\r\n"));
    EXPECT_EQ(build_content_range(byte_range{0, 0}, 0), "bytes 0-0/0");
}

TEST_F(HttpRangeTest, ParseNumberRejectsCharactersBelowDigits) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=/0-1", 100, ranges), range_parse_result::ignore);
    EXPECT_EQ(parse_ranges_ex("bytes=0-/1", 100, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, ParseNumberAcceptsUint64Boundaries) {
    const uint64_t max_value = ~uint64_t{0};
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=18446744073709551615-", max_value, ranges), range_parse_result::unsatisfiable);
    EXPECT_EQ(parse_ranges_ex("bytes=18446744073709551616-", max_value, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());

    ASSERT_EQ(parse_ranges_ex("bytes=18446744073709551614-", max_value, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 18446744073709551614ULL);
    EXPECT_EQ(ranges[0].end, 18446744073709551614ULL);
}

TEST_F(HttpRangeTest, ParseMaxRangesBoundaryAllowsExactCount) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("bytes=0-1,3-4", 100, ranges, 2), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 2u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[1].start, 3u);
    EXPECT_EQ(parse_ranges_ex("bytes=0-1,3-4,6-7", 100, ranges, 2), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
}

TEST_F(HttpRangeTest, ParseMixedInvalidSpecsAreIgnoredOrSkipped) {
    vector<byte_range> ranges;
    EXPECT_EQ(parse_ranges_ex("bytes=5-x,0-1", 100, ranges), range_parse_result::ignore);
    EXPECT_TRUE(ranges.empty());
    ASSERT_EQ(parse_ranges_ex("bytes=10-5,0-1", 100, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
}

TEST_F(HttpRangeTest, ParseTabWhitespaceInsideSpec) {
    vector<byte_range> ranges;
    ASSERT_EQ(parse_ranges_ex("\tbytes\t=\t0\t-\t3\t", 10, ranges), range_parse_result::ok);
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 3u);
}
