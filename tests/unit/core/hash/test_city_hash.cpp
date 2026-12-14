#include <NeForce/core/hash/city_hash.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CityHash64Test, EmptyInputUsesFixedValue) {
    constexpr char bytes[] = "hello";
    EXPECT_EQ(city_hash64(nullptr, 0), static_cast<size_t>(0x9AE16A3B2F90404FULL));
    EXPECT_EQ(city_hash64(bytes, 0), city_hash64(nullptr, 0));
}

TEST(CityHash64Test, ReadsExactLengthsAcrossBlockThresholds) {
    alignas(8) byte_t input[131]{};
    alignas(8) byte_t copy[132]{};
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = copy[i + 1] = static_cast<byte_t>(i);
    }
    for (const size_t n: {0u, 1u, 3u, 4u, 8u, 16u, 17u, 32u, 33u, 64u, 65u, 129u}) {
        SCOPED_TRACE(n);
        copy[n + 1] ^= 0xFF;
        EXPECT_EQ(city_hash64(input, n), city_hash64(copy + 1, n));
        copy[n + 1] ^= 0xFF;
    }
    EXPECT_NE(city_hash64(input, 64), city_hash64(input, 65));
}
