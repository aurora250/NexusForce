#include <NeForce/core/hash/murmur.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MurmurHash32Test, KnownVectorsForEmptyTailAndBlocks) {
    constexpr char input[] = "hello";
    EXPECT_EQ(murmur_hash32(input, 0, 0), 0u);
    EXPECT_EQ(murmur_hash32(input, 0, 1), 0x514E28B7u);
    EXPECT_EQ(murmur_hash32(input, 3, 0), 4121571398u);
    EXPECT_EQ(murmur_hash32(input, 5, 0), 0x248BFA47u);
}

TEST(MurmurHash32Test, UnalignedEquivalentInputAndSeed) {
    alignas(8) const byte_t prefix[] = {8, 0, 0x80, 0xFF, 12, 37, 42, 18};
    alignas(8) const byte_t data[] = {0, 0x80, 0xFF, 12, 37, 42, 18};
    for (size_t size = 1; size <= sizeof(data); ++size) {
        EXPECT_EQ(murmur_hash32(prefix + 1, size, 9), murmur_hash32(data, size, 9));
    }
    EXPECT_NE(murmur_hash32(data, sizeof(data), 9), murmur_hash32(data, sizeof(data), 0));
}

TEST(MurmurHash64Test, KnownVectorsEmptyAndShortInputs) {
    const murmur_hash empty = murmur_hash64("", 0, 0);
    EXPECT_EQ(empty.low, static_cast<size_t>(0));
    EXPECT_EQ(empty.high, static_cast<size_t>(0));

    constexpr char hello[] = "hello";
    const murmur_hash hello0 = murmur_hash64(hello, 5, 0);
    EXPECT_EQ(hello0.low, static_cast<size_t>(14688674573012802306ULL));
    EXPECT_EQ(hello0.high, static_cast<size_t>(6565844092913065241ULL));

    const murmur_hash hello42 = murmur_hash64(hello, 5, 42);
    EXPECT_EQ(hello42.low, static_cast<size_t>(14175277504640544520ULL));
    EXPECT_EQ(hello42.high, static_cast<size_t>(2536855305735617658ULL));
}

TEST(MurmurHash64Test, KnownVectorsAcrossBlockAndTailLengths) {
    struct vector_case {
        size_t len;
        uint64_t low;
        uint64_t high;
    };
    constexpr vector_case cases[] = {
            {1, 0x8640159bd2cd6f87ULL, 0x71ebc5706e77d5c7ULL},  {3, 0x91b5f6051595ab84ULL, 0x8ed66268f92fd93bULL},
            {4, 0x984387d4c7b701c4ULL, 0xfe5464b8f7d2b159ULL},  {8, 0x90e3abfd63b54aecULL, 0xcb307bac9aaf7062ULL},
            {15, 0x004774278546d622ULL, 0x9312c28fefcbeb46ULL}, {16, 0xf1908eee4b63b0f6ULL, 0xc35a273367f97cd6ULL},
            {17, 0x97c73ef5fdd7c5c9ULL, 0x35d8b2d112554ddfULL}, {31, 0x61cb70c5c2483d7aULL, 0x3222205e924bd7a5ULL},
            {32, 0x0a5d8e62f74dc2d9ULL, 0xc7450831ceab4145ULL}, {33, 0xe7647ed49680d210ULL, 0xf1bcaa4271403dcaULL},
    };
    byte_t data[33];
    for (size_t i = 0; i < sizeof(data); ++i) {
        data[i] = static_cast<byte_t>((i * 29 + 7) & 0xFF);
    }
    for (const vector_case& test_case: cases) {
        SCOPED_TRACE(test_case.len);
        const murmur_hash result = murmur_hash64(data, test_case.len, 1234);
        EXPECT_EQ(result.low, static_cast<size_t>(test_case.low));
        EXPECT_EQ(result.high, static_cast<size_t>(test_case.high));
    }
}

TEST(MurmurHash64Test, CoversEveryTailRemainder) {
    byte_t data[64];
    for (size_t i = 0; i < sizeof(data); ++i) {
        data[i] = static_cast<byte_t>(i * 17 + 3);
    }
    size_t previous_low = 0;
    size_t previous_high = 0;
    for (size_t len = 0; len <= sizeof(data); ++len) {
        const murmur_hash result = murmur_hash64(data, len, 7);
        if (len == 1) {
            previous_low = result.low;
            previous_high = result.high;
        }
        if (len > 1) {
            EXPECT_TRUE(result.low != previous_low || result.high != previous_high) << len;
            previous_low = result.low;
            previous_high = result.high;
        }
    }
}
