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
