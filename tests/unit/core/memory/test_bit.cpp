#include <NeForce/core/memory/bit.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BitTest, popcount64_zero) { EXPECT_EQ(popcount64(0ULL), 0); }

TEST(BitTest, popcount64_ones) { EXPECT_EQ(popcount64(0xFFFFFFFFFFFFFFFFULL), 64); }

TEST(BitTest, popcount64_alternating) {
    EXPECT_EQ(popcount64(0x5555555555555555ULL), 32);
    EXPECT_EQ(popcount64(0xAAAAAAAAAAAAAAAAULL), 32);
}

TEST(BitTest, popcount64_single_bit) {
    for (int i = 0; i < 64; ++i) {
        EXPECT_EQ(popcount64(1ULL << i), 1);
    }
}

TEST(BitTest, popcount64_few_bits) {
    EXPECT_EQ(popcount64(0x8000000000000001ULL), 2);
    EXPECT_EQ(popcount64(0x1111111111111111ULL), 16);
}

TEST(BitTest, clz64_zero) { EXPECT_EQ(clz64(0ULL), 64); }

TEST(BitTest, clz64_one) { EXPECT_EQ(clz64(1ULL), 63); }

TEST(BitTest, clz64_max) { EXPECT_EQ(clz64(0x8000000000000000ULL), 0); }

TEST(BitTest, clz64_pattern) {
    EXPECT_EQ(clz64(0x0000FFFFFFFFFFFFULL), 16);
    EXPECT_EQ(clz64(0x00FFFFFFFFFFFFFFULL), 8);
    EXPECT_EQ(clz64(0x0FFFFFFFFFFFFFFFULL), 4);
    EXPECT_EQ(clz64(0x3FFFFFFFFFFFFFFFULL), 2);
    EXPECT_EQ(clz64(0x7FFFFFFFFFFFFFFFULL), 1);
}

TEST(BitTest, popcount32_zero) { EXPECT_EQ(popcount32(0U), 0); }

TEST(BitTest, popcount32_ones) { EXPECT_EQ(popcount32(0xFFFFFFFFU), 32); }

TEST(BitTest, popcount32_alternating) {
    EXPECT_EQ(popcount32(0x55555555U), 16);
    EXPECT_EQ(popcount32(0xAAAAAAAAU), 16);
}

TEST(BitTest, popcount32_single_bit) {
    for (int i = 0; i < 32; ++i) {
        EXPECT_EQ(popcount32(1U << i), 1);
    }
}

TEST(BitTest, clz32_zero) { EXPECT_EQ(clz32(0U), 32); }

TEST(BitTest, clz32_one) { EXPECT_EQ(clz32(1U), 31); }

TEST(BitTest, clz32_max) { EXPECT_EQ(clz32(0x80000000U), 0); }

TEST(BitTest, clz32_pattern) {
    EXPECT_EQ(clz32(0x0000FFFFU), 16);
    EXPECT_EQ(clz32(0x00FFFFFFU), 8);
    EXPECT_EQ(clz32(0x0FFFFFFFU), 4);
    EXPECT_EQ(clz32(0x3FFFFFFFU), 2);
    EXPECT_EQ(clz32(0x7FFFFFFFU), 1);
}

TEST(BitTest, popcount_ptr_zero) { EXPECT_EQ(popcount(uintptr_t(0)), 0); }

TEST(BitTest, popcount_ptr_ones) { EXPECT_EQ(popcount(~uintptr_t(0)), numeric_traits<uintptr_t>::digits); }

TEST(BitTest, popcount_ptr_single) {
    for (int i = 0; i < numeric_traits<uintptr_t>::digits; ++i) {
        EXPECT_EQ(popcount(uintptr_t(1) << i), 1);
    }
}

TEST(BitTest, countl_zero_ptr_zero) { EXPECT_EQ(countl_zero(uintptr_t(0)), numeric_traits<uintptr_t>::digits); }

TEST(BitTest, countl_zero_ptr_one) { EXPECT_EQ(countl_zero(uintptr_t(1)), numeric_traits<uintptr_t>::digits - 1); }

TEST(BitTest, countl_zero_ptr_max) {
    uintptr_t max_bit = uintptr_t(1) << (numeric_traits<uintptr_t>::digits - 1);
    EXPECT_EQ(countl_zero(max_bit), 0);
}

TEST(BitTest, countl_one_ptr_zero) { EXPECT_EQ(countl_one(uintptr_t(0)), 0); }

TEST(BitTest, countl_one_ptr_max) { EXPECT_EQ(countl_one(~uintptr_t(0)), numeric_traits<uintptr_t>::digits); }

TEST(BitTest, countl_one_ptr_pattern) {
    uintptr_t val = ~uintptr_t(0) << 4;
    EXPECT_EQ(countl_one(val), numeric_traits<uintptr_t>::digits - 4);
}

TEST(BitTest, countr_zero_ptr_zero) { EXPECT_EQ(countr_zero(uintptr_t(0)), numeric_traits<uintptr_t>::digits); }

TEST(BitTest, countr_zero_ptr_one) { EXPECT_EQ(countr_zero(uintptr_t(1)), 0); }

TEST(BitTest, countr_zero_ptr_low_bit) {
    EXPECT_EQ(countr_zero(uintptr_t(12)), 2);
    EXPECT_EQ(countr_zero(uintptr_t(8)), 3);
}

TEST(BitTest, countr_one_ptr_zero) { EXPECT_EQ(countr_one(uintptr_t(0)), 0); }

TEST(BitTest, countr_one_ptr_max) { EXPECT_EQ(countr_one(~uintptr_t(0)), numeric_traits<uintptr_t>::digits); }

TEST(BitTest, countr_one_ptr_pattern) {
    EXPECT_EQ(countr_one(uintptr_t(3)), 2);
    EXPECT_EQ(countr_one(uintptr_t(7)), 3);
    EXPECT_EQ(countr_one(uintptr_t(0x15)), 1);
}

TEST(BitTest, lowest_set_bit_pos_zero) { EXPECT_EQ(lowest_set_bit_pos(intptr_t(0)), -1); }

TEST(BitTest, lowest_set_bit_pos_values) {
    EXPECT_EQ(lowest_set_bit_pos(intptr_t(1)), 0);
    EXPECT_EQ(lowest_set_bit_pos(intptr_t(2)), 1);
    EXPECT_EQ(lowest_set_bit_pos(intptr_t(0x80)), 7);
    EXPECT_EQ(lowest_set_bit_pos(intptr_t(-1)), 0);
}

TEST(BitTest, highest_set_bit_pos_zero) { EXPECT_EQ(highest_set_bit_pos(intptr_t(0)), -1); }

TEST(BitTest, highest_set_bit_pos_values) {
    EXPECT_EQ(highest_set_bit_pos(intptr_t(1)), 0);
    EXPECT_EQ(highest_set_bit_pos(intptr_t(2)), 1);
    EXPECT_EQ(highest_set_bit_pos(intptr_t(0x80)), 7);
}

TEST(BitTest, highest_set_bit_pos_negative) {
    EXPECT_EQ(highest_set_bit_pos(intptr_t(-1)), numeric_traits<uintptr_t>::digits - 1);
}

TEST(BitTest, parity32_even) {
    EXPECT_FALSE(parity32(0U));
    EXPECT_FALSE(parity32(0xFFFFFFFFU));
    EXPECT_FALSE(parity32(0x55555555U));
}

TEST(BitTest, parity32_odd) {
    EXPECT_TRUE(parity32(1U));
    EXPECT_FALSE(parity32(0x80000001U));
    EXPECT_TRUE(parity32(0xAAAAAAABU));
}

TEST(BitTest, parity64_even) {
    EXPECT_FALSE(parity64(0ULL));
    EXPECT_FALSE(parity64(0xFFFFFFFFFFFFFFFFULL));
}

TEST(BitTest, parity64_odd) { EXPECT_TRUE(parity64(1ULL)); }

TEST(BitTest, parity_ptr) {
    EXPECT_FALSE(parity(uintptr_t(0)));
    EXPECT_FALSE(parity(~uintptr_t(0)));
    EXPECT_TRUE(parity(uintptr_t(1)));
}

TEST(BitTest, bit_width_zero) { EXPECT_EQ(bit_width(uintptr_t(0)), 0); }

TEST(BitTest, bit_width_values) {
    EXPECT_EQ(bit_width(uintptr_t(1)), 1);
    EXPECT_EQ(bit_width(uintptr_t(2)), 2);
    EXPECT_EQ(bit_width(uintptr_t(3)), 2);
    EXPECT_EQ(bit_width(uintptr_t(4)), 3);
    EXPECT_EQ(bit_width(~uintptr_t(0)), numeric_traits<uintptr_t>::digits);
    uintptr_t max = ~uintptr_t(0);
    EXPECT_EQ(bit_width(max), numeric_traits<uintptr_t>::digits);
}

TEST(BitTest, bit_floor_zero) { EXPECT_EQ(bit_floor(uintptr_t(0)), uintptr_t(0)); }

TEST(BitTest, bit_floor_pow2) {
    for (int i = 0; i < numeric_traits<uintptr_t>::digits; ++i) {
        uintptr_t v = uintptr_t(1) << i;
        EXPECT_EQ(bit_floor(v), v);
    }
}

TEST(BitTest, bit_floor_non_pow2) {
    EXPECT_EQ(bit_floor(uintptr_t(3)), uintptr_t(2));
    EXPECT_EQ(bit_floor(uintptr_t(5)), uintptr_t(4));
    EXPECT_EQ(bit_floor(uintptr_t(0x7FFF)), uintptr_t(0x4000));
}

TEST(BitTest, bit_ceil_zero_or_one) {
    EXPECT_EQ(bit_ceil(uintptr_t(0)), 1ULL);
    EXPECT_EQ(bit_ceil(uintptr_t(1)), 1ULL);
}

TEST(BitTest, bit_ceil_pow2) {
    for (int i = 1; i < numeric_traits<uintptr_t>::digits; ++i) {
        uintptr_t v = uintptr_t(1) << i;
        EXPECT_EQ(bit_ceil(v), uint64_t(v));
    }
}

TEST(BitTest, bit_ceil_non_pow2) {
    EXPECT_EQ(bit_ceil(uintptr_t(3)), 4ULL);
    EXPECT_EQ(bit_ceil(uintptr_t(5)), 8ULL);
    EXPECT_EQ(bit_ceil(uintptr_t(0x7FFF)), 0x8000ULL);
}

TEST(BitTest, has_single_bit_false) {
    EXPECT_FALSE(has_single_bit(uintptr_t(0)));
    EXPECT_FALSE(has_single_bit(uintptr_t(3)));
    EXPECT_FALSE(has_single_bit(uintptr_t(0x7FFFFFFF)));
}

TEST(BitTest, has_single_bit_true) {
    for (int i = 0; i < numeric_traits<uintptr_t>::digits; ++i) {
        EXPECT_TRUE(has_single_bit(uintptr_t(1) << i));
    }
}

TEST(BitTest, rotate_l32_identity) {
    EXPECT_EQ(rotate_l32(0x12345678U, 0), 0x12345678U);
    EXPECT_EQ(rotate_l32(0x12345678U, 32), 0x12345678U);
    EXPECT_EQ(rotate_l32(0x12345678U, -32), 0x12345678U);
}

TEST(BitTest, rotate_l32_by_one) {
    EXPECT_EQ(rotate_l32(0x80000000U, 1), 1U);
    EXPECT_EQ(rotate_l32(0x00000001U, 1), 2U);
}

TEST(BitTest, rotate_r32_equiv_left_neg) {
    EXPECT_EQ(rotate_r32(0x80000001U, 1), rotate_l32(0x80000001U, -1));
    EXPECT_EQ(rotate_r32(0x80000001U, 2), rotate_l32(0x80000001U, -2));
}

TEST(BitTest, rotate_r32_by_one) { EXPECT_EQ(rotate_r32(1U, 1), 0x80000000U); }

TEST(BitTest, rotate_l64_identity) {
    EXPECT_EQ(rotate_l64(0x123456789ABCDEF0ULL, 0), 0x123456789ABCDEF0ULL);
    EXPECT_EQ(rotate_l64(0x123456789ABCDEF0ULL, 64), 0x123456789ABCDEF0ULL);
}

TEST(BitTest, rotate_l64_by_one) {
    EXPECT_EQ(rotate_l64(0x8000000000000000ULL, 1), 1ULL);
    EXPECT_EQ(rotate_l64(1ULL, 1), 2ULL);
}

TEST(BitTest, rotate_r64_by_one) { EXPECT_EQ(rotate_r64(1ULL, 1), 0x8000000000000000ULL); }

TEST(BitTest, rotate_ptr_left) {
    uintptr_t one = 1;
    uintptr_t high_bit = one << (numeric_traits<uintptr_t>::digits - 1);
    EXPECT_EQ(rotate_l(high_bit, 1), uintptr_t(1));
    EXPECT_EQ(rotate_r(one, 1), high_bit);
}

TEST(BitTest, bit_extract_single_bit) {
    uintptr_t x = 0x1234;
    EXPECT_EQ(bit_extract(x, 0, 1), 0U);
    EXPECT_EQ(bit_extract(x, 2, 1), 1U);
}

TEST(BitTest, bit_extract_field) {
    uintptr_t x = 0xABCD;
    EXPECT_EQ(bit_extract(x, 4, 4), 0xCU);
}

TEST(BitTest, bit_extract_full_width) {
    uintptr_t x = ~uintptr_t(0);
    EXPECT_EQ(bit_extract(x, 0, numeric_traits<uintptr_t>::digits - 1),
              x & ((uintptr_t(1) << (numeric_traits<uintptr_t>::digits - 1)) - 1));
}

TEST(BitTest, bit_insert_clear_and_set) {
    uintptr_t x = 0xFFFF;
    uintptr_t result = bit_insert(x, 0xA, 4, 4);
    EXPECT_EQ(result, (0xFFFF & ~(0xF << 4)) | (0xA << 4));
}

TEST(BitTest, bit_insert_preserve_other_bits) {
    uintptr_t x = 0x12345678;
    uintptr_t bits = 0xE;
    int pos = 8, len = 4;
    uintptr_t res = bit_insert(x, bits, pos, len);
    EXPECT_EQ(res & (0xF << pos), bits << pos);
    EXPECT_EQ(res & ~(uintptr_t(0xF) << pos), x & ~(uintptr_t(0xF) << pos));
}

TEST(BitTest, reverse_bits32_zero) { EXPECT_EQ(reverse_bits32(0U), 0U); }

TEST(BitTest, reverse_bits32_all_ones) { EXPECT_EQ(reverse_bits32(0xFFFFFFFFU), 0xFFFFFFFFU); }

TEST(BitTest, reverse_bits32_pattern) {
    EXPECT_EQ(reverse_bits32(0x80000000U), 1U);
    EXPECT_EQ(reverse_bits32(0x00000001U), 0x80000000U);
    EXPECT_EQ(reverse_bits32(0x55555555U), 0xAAAAAAAAU);
}

TEST(BitTest, reverse_bits64_zero) { EXPECT_EQ(reverse_bits64(0ULL), 0ULL); }

TEST(BitTest, reverse_bits64_all_ones) { EXPECT_EQ(reverse_bits64(0xFFFFFFFFFFFFFFFFULL), 0xFFFFFFFFFFFFFFFFULL); }

TEST(BitTest, reverse_bits64_pattern) {
    EXPECT_EQ(reverse_bits64(0x8000000000000000ULL), 1ULL);
    EXPECT_EQ(reverse_bits64(1ULL), 0x8000000000000000ULL);
}

TEST(BitTest, reverse_bits_ptr) {
    uintptr_t one = 1;
    EXPECT_EQ(reverse_bits(one), one << (numeric_traits<uintptr_t>::digits - 1));
}

TEST(BitTest, mask_from_to_single_bit) {
    EXPECT_EQ(mask_from_to(0, 0), uintptr_t(1));
    EXPECT_EQ(mask_from_to(5, 5), uintptr_t(1) << 5);
}

TEST(BitTest, mask_from_to_range) {
    EXPECT_EQ(mask_from_to(0, 3), uintptr_t(0xF));
    EXPECT_EQ(mask_from_to(4, 7), uintptr_t(0xF0));
    EXPECT_EQ(mask_from_to(0, numeric_traits<uintptr_t>::digits - 2),
              (uintptr_t(1) << (numeric_traits<uintptr_t>::digits - 1)) - 1);
}

TEST(BitTest, mask_from_to_middle) { EXPECT_EQ(mask_from_to(8, 15), uintptr_t(0xFF00)); }
