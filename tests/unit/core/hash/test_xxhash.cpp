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
    for (const size_t n: {0u, 1u, 3u, 4u, 8u, 9u, 16u, 17u, 127u, 128u}) {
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
