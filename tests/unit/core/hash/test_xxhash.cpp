#include <NeForce/core/hash/xxhash.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(XxHashTest, CanonicalEmptyAndShortVectors) {
    constexpr char data[] = "abc";
    EXPECT_EQ(XXH32(data, 0), 0x02CC5D05u);
    EXPECT_EQ(XXH32(data, 3), 0x32D153FFu);
    EXPECT_EQ(XXH64(data, 0), 0xEF46DB3751D8E999ULL);
    EXPECT_EQ(XXH64(data, 3), 0x44BC2CF5AD770999ULL);
}

TEST(XxHashTest, BlockBoundariesIgnoreAlignmentAndRespectSeed) {
    alignas(8) char aligned[257]{};
    alignas(8) char storage[258]{};
    for (size_t i = 0; i < sizeof(aligned); ++i) {
        aligned[i] = static_cast<char>(i % 127);
        storage[i + 1] = aligned[i];
    }
    for (const size_t n: {15u, 16u, 17u, 31u, 32u, 33u, 239u, 240u, 241u, 257u}) {
        EXPECT_EQ(XXH32(aligned, n, 27), XXH32(storage + 1, n, 27)) << n;
        EXPECT_EQ(XXH64(aligned, n, 27), XXH64(storage + 1, n, 27)) << n;
    }
    EXPECT_NE(XXH32(aligned, sizeof(aligned), 1), XXH32(aligned, sizeof(aligned), 0));
    EXPECT_NE(XXH64(aligned, sizeof(aligned), 1), XXH64(aligned, sizeof(aligned), 0));
}

TEST(XxHashTest, Xxh3ShortAndMediumInputsRespectAlignmentAndLength) {
    alignas(8) byte_t aligned[128]{};
    alignas(8) byte_t unaligned[129]{};
    for (size_t i = 0; i < sizeof(aligned); ++i) {
        aligned[i] = unaligned[i + 1] = static_cast<byte_t>(i + 1);
    }
    for (const size_t n: {0u, 1u, 3u, 4u, 8u, 9u, 16u, 17u, 32u, 33u, 64u, 65u, 96u, 97u, 112u, 113u, 127u, 128u}) {
        EXPECT_EQ(XXH3_64(aligned, n), XXH3_64(unaligned + 1, n)) << n;
    }
    EXPECT_NE(XXH3_64(aligned, 127), XXH3_64(aligned, 128));
}

TEST(XxHashTest, Xxh3CanonicalEmptyVector) { EXPECT_EQ(XXH3_64(nullptr, 0), 0x2D06800538D394C2ULL); }

TEST(XxHashTest, Xxh3LongInputsAreDeterministicAndSeedFree) {
    alignas(64) byte_t aligned[4098]{};
    alignas(64) byte_t unaligned[4099]{};
    for (size_t i = 0; i < sizeof(aligned); ++i) {
        aligned[i] = static_cast<byte_t>((i * 131U + 17U) & 0xFFU);
        unaligned[i + 1] = aligned[i];
    }
    for (const size_t n:
         {129u, 130u, 191u, 192u, 193u, 239u, 240u, 255u, 256u, 511u, 512u, 1023u, 1024u, 1025u, 2047u, 2048u, 4096u}) {
        const uint64_t hash = XXH3_64(aligned, n);
        EXPECT_EQ(hash, XXH3_64(unaligned + 1, n)) << n;
        aligned[n - 1] = static_cast<byte_t>(aligned[n - 1] ^ 0xFFU);
        EXPECT_NE(hash, XXH3_64(aligned, n)) << n;
        aligned[n - 1] = static_cast<byte_t>(aligned[n - 1] ^ 0xFFU);
    }
}

TEST(XxHashTest, ReferenceVectorsCoverBoundaryLengths) {
    byte_t input[4096];
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = static_cast<byte_t>(i * 37 + 11);
    }

    struct xxh32_case {
        size_t len;
        uint32_t expected;
    };
    constexpr xxh32_case cases32[] = {
            {4, 0x1EB8F11Au},  {8, 0x9D02A89Cu},  {12, 0xD40FA400u}, {16, 0x96AC9FA6u},
            {20, 0x428F0501u}, {32, 0xDA8072DCu}, {64, 0x043913C6u}, {128, 0x387AE0C9u},
    };
    for (const xxh32_case& test_case: cases32) {
        EXPECT_EQ(XXH32(input, test_case.len, 0), test_case.expected) << test_case.len;
    }

    struct xxh64_case {
        size_t len;
        uint64_t expected;
    };
    constexpr xxh64_case cases64[] = {
            {4, 0xFB1E5CF2F1AE4D95ULL},  {8, 0x57CB2B7521F3E21AULL},  {12, 0x2F53B00266039E64ULL},
            {16, 0xC6843CEF99721174ULL}, {20, 0xA62C18328D2D838DULL}, {32, 0xCC6B8AAADA790B2DULL},
            {40, 0x3B21ED23EEA85C2DULL}, {64, 0x155CCCE4BF32BEFCULL}, {128, 0x01166E04DA0EA4A8ULL},
    };
    for (const xxh64_case& test_case: cases64) {
        EXPECT_EQ(XXH64(input, test_case.len, 0), test_case.expected) << test_case.len;
    }

    struct xxh3_case {
        size_t len;
        uint64_t expected;
    };
    constexpr xxh3_case cases3[] = {
            {4, 0x3F6889EF166B4AD1ULL},   {8, 0x93F1200F9BE82671ULL},    {16, 0xE4AAC501D5BC20C3ULL},
            {32, 0x38BDCB1B5D34F99AULL},  {64, 0xA9FEA9F7E4C3D05FULL},   {96, 0x13D313F1AD6CD505ULL},
            {128, 0xF2BB447621CD0C69ULL}, {240, 0x98AFDF7DBE2675E2ULL},  {256, 0x47002462B51F7E7EULL},
            {512, 0xA874876031069418ULL}, {1024, 0x1E8C81516A8718A3ULL}, {4096, 0x6E83BBFC37228098ULL},
    };
    for (const xxh3_case& test_case: cases3) {
        EXPECT_EQ(XXH3_64(input, test_case.len), test_case.expected) << test_case.len;
    }
}
