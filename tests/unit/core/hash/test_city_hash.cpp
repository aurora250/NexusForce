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

TEST(CityHash64Test, ReferenceVectorsCoverLengthDispatchBoundaries) {
    byte_t input[129];
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = static_cast<byte_t>(i * 29 + 7);
    }
    struct vector_case {
        size_t len;
        uint64_t expected;
    };
    constexpr vector_case cases[] = {
            {0, 0x9AE16A3B2F90404FULL},  {4, 0x0B55E56715FC8C62ULL},   {8, 0x5345601A0AF8320CULL},
            {9, 0x97EB608CE03D8EAAULL},  {16, 0x78D93A96E201A4C0ULL},  {17, 0x10103453D73EC1D6ULL},
            {32, 0x042DFF8904A14F9DULL}, {33, 0x87BD41A1E62454B8ULL},  {64, 0x6ED884D48E736A25ULL},
            {65, 0x08421F57A19AFB62ULL}, {129, 0x86CC32982804A83EULL},
    };
    for (const vector_case& test_case: cases) {
        EXPECT_EQ(city_hash64(input, test_case.len), static_cast<size_t>(test_case.expected)) << test_case.len;
    }
}
