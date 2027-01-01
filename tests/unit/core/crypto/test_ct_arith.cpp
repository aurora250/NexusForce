#include "../../../../src/core/crypto/ct_arith.hpp"
#include "test_ct_arith_vectors.hpp"
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    namespace vectors = test_ct_arith_vectors;

    void expect_words(const uint32_t* actual, const uint32_t* expected, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "limb " << i;
        }
    }

    void expect_bytes(const byte_t* actual, const byte_t* expected, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            EXPECT_EQ(actual[i], expected[i]) << "byte " << i;
        }
    }
} // namespace


TEST(CtArithAdd, MatchesLeanModel) {
    for (const vectors::add_case& test: vectors::add_cases) {
        uint32_t result[inner::ct_max_limbs] = {};
        const uint32_t carry = inner::ct_add(result, test.lhs, test.rhs, test.count);
        EXPECT_EQ(carry, test.carry) << "count " << test.count;
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithSub, MatchesLeanModel) {
    for (const vectors::sub_case& test: vectors::sub_cases) {
        uint32_t result[inner::ct_max_limbs] = {};
        const uint32_t borrow = inner::ct_sub(result, test.lhs, test.rhs, test.count);
        EXPECT_EQ(borrow, test.borrow) << "count " << test.count;
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithCompare, MatchesLeanModel) {
    for (const vectors::compare_case& test: vectors::compare_cases) {
        const int actual = inner::ct_compare(test.lhs, test.rhs, test.count);
        EXPECT_EQ(actual, test.result) << "count " << test.count;
    }
}

TEST(CtArithNonzero, MatchesLeanModel) {
    for (const vectors::nonzero_case& test: vectors::nonzero_cases) {
        const uint32_t actual = inner::ct_nonzero(test.value, test.count);
        EXPECT_EQ(actual, test.result) << "count " << test.count;
    }
}

TEST(CtArithBitMask, MatchesLeanModel) {
    for (const vectors::bit_mask_case& test: vectors::bit_mask_cases) {
        const uint32_t actual = inner::ct_bit_mask(test.value, test.bit);
        EXPECT_EQ(actual, test.result) << "count " << test.count << " bit " << test.bit;
    }
}

TEST(CtArithSelect, MatchesLeanModel) {
    for (const vectors::select_case& test: vectors::select_cases) {
        uint32_t result[inner::ct_max_limbs] = {};
        inner::ct_select(result, test.lhs, test.rhs, test.mask, test.count);
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithMul, MatchesLeanModel) {
    for (const vectors::mul_case& test: vectors::mul_cases) {
        uint32_t result[inner::ct_max_limbs * 2] = {};
        inner::ct_mul(result, test.lhs, test.rhs, test.count);
        expect_words(result, test.result, test.count * 2);
    }
}

TEST(CtArithInverse, MatchesLeanModel) {
    for (const vectors::inverse_case& test: vectors::inverse_cases) {
        EXPECT_EQ(inner::ct_inverse_mod_2_32(test.value), test.result) << "value " << test.value;
    }
}

TEST(CtArithCondSubHigh, MatchesLeanModel) {
    for (const vectors::cond_sub_high_case& test: vectors::cond_sub_high_cases) {
        uint32_t result[inner::ct_max_limbs + 1] = {};
        inner::ct_cond_sub_high(result, test.value, test.modulus, test.count);
        expect_words(result, test.result, test.count + 1);
    }
}

TEST(CtArithReduceOnce, MatchesLeanModel) {
    for (const vectors::reduce_once_case& test: vectors::reduce_once_cases) {
        inner::ct_mont_context context{};
        context.count = test.count;
        for (size_t i = 0; i < test.count; ++i) {
            context.modulus[i] = test.modulus[i];
        }
        uint32_t result[inner::ct_max_limbs] = {};
        inner::ct_reduce_once(result, test.value, context);
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithModAdd, MatchesLeanModel) {
    for (const vectors::mod_add_case& test: vectors::mod_add_cases) {
        inner::ct_mont_context context{};
        context.count = test.count;
        for (size_t i = 0; i < test.count; ++i) {
            context.modulus[i] = test.modulus[i];
        }
        uint32_t result[inner::ct_max_limbs] = {};
        inner::ct_mod_add(result, test.lhs, test.rhs, context);
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithModSub, MatchesLeanModel) {
    for (const vectors::mod_sub_case& test: vectors::mod_sub_cases) {
        inner::ct_mont_context context{};
        context.count = test.count;
        for (size_t i = 0; i < test.count; ++i) {
            context.modulus[i] = test.modulus[i];
        }
        uint32_t result[inner::ct_max_limbs] = {};
        inner::ct_mod_sub(result, test.lhs, test.rhs, context);
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithFromBytes, MatchesLeanModel) {
    for (const vectors::from_bytes_case& test: vectors::from_bytes_cases) {
        uint32_t result[inner::ct_max_limbs] = {};
        inner::ct_from_bytes(result, test.count, test.data, test.bytes);
        expect_words(result, test.result, test.count);
    }
}

TEST(CtArithToBytes, MatchesLeanModel) {
    for (const vectors::to_bytes_case& test: vectors::to_bytes_cases) {
        byte_t result[vectors::max_bytes] = {};
        inner::ct_to_bytes(result, test.bytes, test.value, test.count);
        expect_bytes(result, test.result, test.bytes);
    }
}
