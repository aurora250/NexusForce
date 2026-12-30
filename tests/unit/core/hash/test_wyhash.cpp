#include <NeForce/core/hash/wyhash.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(WyHashTest, EmptyInputDoesNotReadStorage) {
    const char value = 'x';
    EXPECT_EQ(wyhash(nullptr, 0, 15), wyhash(&value, 0, 15));
    EXPECT_NE(wyhash(&value, 0, 15), wyhash(&value, 1, 15));
}

TEST(WyHashTest, OffsetAndTrailingBytesDoNotAffectHashAcrossBranches) {
    alignas(8) byte_t input[100]{};
    alignas(8) byte_t copy[101]{};
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = copy[i + 1] = static_cast<byte_t>(i * 13);
    }
    for (const size_t n: {1u, 2u, 3u, 4u, 8u, 15u, 16u, 17u, 31u, 32u, 48u, 49u, 63u, 64u, 65u, 99u}) {
        SCOPED_TRACE(n);
        copy[n + 1] ^= 0xFF;
        EXPECT_EQ(wyhash(input, n, 47), wyhash(copy + 1, n, 47));
        copy[n + 1] ^= 0xFF;
    }
    EXPECT_NE(wyhash(input, 99, 0), wyhash(input, 99, 1));
}

TEST(WyHashTest, ReferenceVectorsCoverLengthDispatchBoundaries) {
    byte_t input[70];
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = static_cast<byte_t>(i * 53 + 19);
    }
    struct vector_case {
        size_t len;
        uint64_t expected;
    };
    constexpr vector_case cases[] = {
            {0, 0x84C9B8373E84368AULL},  {4, 0xA29DAA18B1287A29ULL},  {15, 0x509B28188CF810A3ULL},
            {16, 0x1F19AF9B546B265BULL}, {17, 0x4BCC5D3C57A62EFAULL}, {32, 0xCC4FB8AF59ACA6E5ULL},
            {48, 0xF2525B49005B5F96ULL}, {49, 0x1919C5AD791B3CFFULL}, {64, 0x2CB424CFCA08F3EBULL},
    };
    for (const vector_case& test_case: cases) {
        EXPECT_EQ(wyhash(input, test_case.len, 0), test_case.expected) << test_case.len;
    }
}
