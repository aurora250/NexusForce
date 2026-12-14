#include <NeForce/core/simd/scalar/lane.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SimdScalarLaneTest, ByteViewReflectsFirstAndLastLaneWritesAtEveryWidth) {
    simd::vec128_t narrow{};
    simd::vec256_t medium{};
    simd::vec512_t wide{};
    const auto exercise = [](auto& vector) {
        constexpr size_t last = sizeof(vector) - 1;
        auto* bytes = simd::scalar::lane_bytes(vector);
        EXPECT_EQ(simd::scalar::lane_view<byte_t>(vector), bytes);
        bytes[0] = 0x12;
        simd::scalar::lane_set<byte_t>(vector, last, 0x98);
        const auto& read_only = vector;
        EXPECT_EQ(simd::scalar::lane_view<byte_t>(read_only), bytes);
        EXPECT_EQ(simd::scalar::lane_get<byte_t>(read_only, 0), 0x12);
        EXPECT_EQ(simd::scalar::lane_get<byte_t>(read_only, last), 0x98);
        for (size_t i = 1; i < last; ++i) {
            EXPECT_EQ(bytes[i], 0) << i;
        }
    };
    exercise(narrow);
    exercise(medium);
    exercise(wide);
}
