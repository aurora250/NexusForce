#ifndef NEFORCE_TEST_SIMD_CASES_HPP__
#define NEFORCE_TEST_SIMD_CASES_HPP__
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/simd/scalar/lane.hpp>
#include <gtest/gtest.h>
namespace simd_test {
    using namespace neforce;

    template <typename Lane, typename Vec, size_t Size>
    void expect_lanes(const Vec& value, const Lane (&expected)[Size]) {
        static_assert(sizeof(Vec) == Size * sizeof(Lane), "The expectation must cover every lane.");
        for (size_t lane = 0; lane < Size; ++lane) {
            EXPECT_EQ(simd::scalar::lane_get<Lane>(value, lane), expected[lane]) << "lane " << lane;
        }
    }

    template <typename Vec, typename Lane, size_t Size>
    Vec from_lanes(const Lane (&values)[Size]) {
        static_assert(sizeof(Vec) == Size * sizeof(Lane), "The input must cover every lane.");
        Vec result{};
        for (size_t lane = 0; lane < Size; ++lane) {
            simd::scalar::lane_set(result, lane, values[lane]);
        }
        return result;
    }

    template <typename Add, typename Sub, typename SatAdd, typename SatSub, typename Average>
    void arithmetic_boundaries(Add add, Sub sub, SatAdd sat_add, SatSub sat_sub, Average average) {
        const int8_t lhs[] = {127, -128, 126, -127, 0, 1, -1, 90, -90, 127, -128, 0, 50, -50, 4, -4};
        const int8_t rhs[] = {1, -1, 1, -1, 0, -1, 1, 90, -90, -1, 1, -128, -50, 50, -2, 2};
        const auto a = from_lanes<simd::vec128_t>(lhs);
        const auto b = from_lanes<simd::vec128_t>(rhs);
        const int8_t wrapped_sum[] = {-128, 127, 127, -128, 0, 0, 0, -76, 76, 126, -127, -128, 0, 0, 2, -2};
        const int8_t wrapped_diff[] = {126, -127, 125, -126, 0, 2, -2, 0, 0, -128, 127, -128, 100, -100, 6, -6};
        const int8_t saturated_sum[] = {127, -128, 127, -128, 0, 0, 0, 127, -128, 126, -127, -128, 0, 0, 2, -2};
        const int8_t saturated_diff[] = {126, -127, 125, -126, 0, 2, -2, 0, 0, 127, -128, 127, 100, -100, 6, -6};
        expect_lanes(add(a, b), wrapped_sum);
        expect_lanes(sub(a, b), wrapped_diff);
        expect_lanes(sat_add(a, b), saturated_sum);
        expect_lanes(sat_sub(a, b), saturated_diff);

        const uint16_t x[] = {0, 1, 65535, 65534, 0, 65535, 32767, 32768};
        const uint16_t y[] = {1, 2, 65535, 65535, 65535, 0, 32768, 32767};
        const uint16_t rounded_up[] = {1, 2, 65535, 65535, 32768, 32768, 32768, 32768};
        expect_lanes(average(from_lanes<simd::vec128_t>(x), from_lanes<simd::vec128_t>(y)), rounded_up);
    }

    template <typename AndNot, typename Popcount, typename Left, typename Right>
    void bitwise_boundaries(AndNot andnot, Popcount popcount, Left left, Right right) {
        const byte_t a[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
        const byte_t b[] = {255, 255, 0, 0, 128, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 255};
        const byte_t expected[] = {0, 0, 2, 3, 4, 4, 4, 4, 8, 8, 8, 8, 4, 4, 4, 0};
        const byte_t shifted[] = {15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const byte_t low_bit[] = {3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        const byte_t shifted_left[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3};
        const auto lhs = from_lanes<simd::vec128_t>(a);
        const auto rhs = from_lanes<simd::vec128_t>(b);
        expect_lanes(andnot(lhs, rhs), expected);
        EXPECT_EQ(popcount(lhs), 32);
        expect_lanes(right(lhs), shifted);
        expect_lanes(left(from_lanes<simd::vec128_t>(low_bit)), shifted_left);
    }

    template <typename Load, typename Store, typename Blend, typename Mask>
    void byte_boundaries(Load load, Store store, Blend blend, Mask mask) {
        alignas(16) byte_t input[18]{};
        for (int i = 0; i < 16; ++i) {
            input[i + 1] = static_cast<byte_t>(0x80 + i);
        }
        for (int count = 0; count <= 16; ++count) {
            SCOPED_TRACE(count);
            byte_t result[18];
            for (auto& byte: result) {
                byte = 0x5a;
            }
            const auto loaded = load(input + 1, count);
            store(result + 1, loaded, count);
            EXPECT_EQ(mask(loaded), (1 << count) - 1);
            EXPECT_EQ(result[0], 0x5a);
            for (int i = 0; i < 16; ++i) {
                EXPECT_EQ(simd::scalar::lane_get<byte_t>(loaded, i), i < count ? input[i + 1] : 0);
                EXPECT_EQ(result[i + 1], i < count ? input[i + 1] : 0x5a);
            }
            EXPECT_EQ(result[17], 0x5a);
        }

        const byte_t selectors[] = {0, 1, 0x7f, 0x80, 0x81, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80};
        const auto selected = blend(simd::vec128_t{}, load(input + 1, 16), from_lanes<simd::vec128_t>(selectors));
        EXPECT_EQ(mask(selected), 0x8038);
        for (int i = 0; i < 16; ++i) {
            EXPECT_EQ(simd::scalar::lane_get<byte_t>(selected, i), (selectors[i] & 0x80) ? input[i + 1] : 0);
        }
    }

    template <typename EqualFloat, typename GreaterEqualFloat, typename GreaterInt>
    void compare_boundaries(EqualFloat eq, GreaterEqualFloat ge, GreaterInt gt) {
        const float nan = numeric_traits<float>::quiet_nan();
        const float infinity = numeric_traits<float>::infinity();
        const float left[] = {nan, -0.0f, infinity, -infinity};
        const float right[] = {nan, +0.0f, infinity, infinity};
        const uint32_t float_mask[] = {0, 0xffffffffu, 0xffffffffu, 0};
        const auto a = from_lanes<simd::vec128f_t>(left);
        const auto b = from_lanes<simd::vec128f_t>(right);
        expect_lanes(eq(a, b), float_mask);
        expect_lanes(ge(a, b), float_mask);

        const int16_t x[] = {-32768, 32767, -1, 0, 1, 256, -256, 17};
        const int16_t y[] = {32767, -32768, 0, -1, 1, 255, -255, 17};
        const uint16_t int_mask[] = {0, 0xffffu, 0, 0xffffu, 0, 0xffffu, 0, 0};
        expect_lanes(gt(from_lanes<simd::vec128_t>(x), from_lanes<simd::vec128_t>(y)), int_mask);
    }

    template <typename Add, typename Compare>
    void block_boundaries(Add add, Compare compare) {
        alignas(16) byte_t lhs[276]{};
        alignas(16) byte_t rhs[276]{};
        alignas(16) byte_t result[276]{};
        for (size_t i = 0; i < 274; ++i) {
            lhs[i + 1] = static_cast<byte_t>(i * 19 + 240);
            rhs[i + 1] = i % 3 == 0 ? lhs[i + 1] : static_cast<byte_t>(lhs[i + 1] + 31);
        }
        const size_t counts[] = {0, 1, 7, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129, 257, 274};
        for (const auto count: counts) {
            SCOPED_TRACE(count);
            for (auto& byte: result) {
                byte = 0x5a;
            }
            add(result + 1, lhs + 1, rhs + 1, count);
            EXPECT_EQ(result[0], 0x5a);
            for (size_t i = 0; i < count; ++i) {
                EXPECT_EQ(result[i + 1], static_cast<byte_t>(lhs[i + 1] + rhs[i + 1])) << i;
            }
            for (size_t i = count + 1; i < sizeof(result); ++i) {
                EXPECT_EQ(result[i], 0x5a) << i;
            }
            compare(result + 1, lhs + 1, rhs + 1, count);
            EXPECT_EQ(result[0], 0x5a);
            for (size_t i = 0; i < count; ++i) {
                EXPECT_EQ(result[i + 1], i % 3 == 0 ? 0xff : 0x00) << i;
            }
            for (size_t i = count + 1; i < sizeof(result); ++i) {
                EXPECT_EQ(result[i], 0x5a) << i;
            }
        }
    }

    template <typename Move, typename Load, typename Store>
    void memory_boundaries(Move move, Load load, Store store) {
        alignas(16) byte_t buffer[132];
        for (size_t i = 0; i < sizeof(buffer); ++i) {
            buffer[i] = static_cast<byte_t>(i + 1);
        }

        byte_t output[10] = {0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a};
        const auto value = load(buffer + 1);
        EXPECT_EQ(simd::scalar::lane_get<uint64_t>(value, 1), uint64_t{0});
        store(output + 1, value);
        EXPECT_EQ(output[0], 0x5a);
        EXPECT_EQ(output[9], 0x5a);
        for (size_t i = 1; i <= 8; ++i) {
            EXPECT_EQ(output[i], buffer[i]);
        }

        constexpr size_t count = 127;
        EXPECT_EQ(move(buffer + 4, buffer + 1, count), static_cast<void*>(buffer + 4));
        for (size_t i = 0; i < count; ++i) {
            EXPECT_EQ(buffer[4 + i], i + 2);
        }
        EXPECT_EQ(buffer[0], 1);
        EXPECT_EQ(buffer[131], 132);
        EXPECT_EQ(move(buffer + 1, buffer + 4, count), static_cast<void*>(buffer + 1));
        for (size_t i = 0; i < count; ++i) {
            EXPECT_EQ(buffer[1 + i], i + 2);
        }
        EXPECT_EQ(buffer[0], 1);
        EXPECT_EQ(buffer[131], 132);
    }
} // namespace simd_test

#endif
