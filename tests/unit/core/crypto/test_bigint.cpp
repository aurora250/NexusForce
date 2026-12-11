#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    bigint big(string_view hex) { return bigint::from_bytes(from_hex(hex).value().view()); }

    struct vector_case {
        string_view a;
        string_view b;
        string_view m;
        uint64_t e;
        string_view product;
        string_view power;
        string_view inverse;
    };

    constexpr vector_case cases[] = {
            {"a83ac70ddc7528a7840a6540732ecfa60e07d44a8199f29f2e3ed4478ef375",
             "1b8bf9f3aaa15c9e9178d2cb6bb088ee4121541818e847a252ff80d5c9a593",
             "f9b2f089b8f8d5e1cc2bb516a34e49c0d10a688dfc945a7020b5bf1d66b2f43d", 65537,
             "eaaa6a0ee78122d702dd25b8eb28e063f9c2daf12a1c1569e0c6fe4e2c670633",
             "70d7c43ecb7ae8f5f7ae76399df525038c582d4d63248600e1d0f46adf70ae9d",
             "d0749721e05e8fb9c6d3a4d91e78c479f15a501503126b7fc6cde7772e3f3c58"},
            {"c867accfa8f74e548644f4aff9311be764755aa0dac63c902ce4553e0799a1ddb8f5248dd5b6a695b605b64183557e94c785440eb"
             "0fa4bdae96f2ded500b79",
             "20ef6520257606cb088d234939ce3e658e8fd2f844e7e4bbb7868a1353e17fa9c6478e4f6ce23cd417ddf4f38e65d0cb6ffaab27a"
             "34e86152ae2e3c60dfe39",
             "96c56af6263565e79fd51321d4206b01dc51d9d861de3e4052bb82da7ddd036b5217cd7d00ab93812e145139a6585a7da5dd98a3a"
             "af578c27f9f48f4c8fd64cf",
             65537,
             "8f28dff2f1ec44d6a8023cefcff1ca199037037f05c3cab49996eb38e7c779245908651306c3762028e1b34a1b213812ec338de53"
             "95607923e78906cb764f6c7",
             "67eb5fae00908e82d50f912b119936bd2fc3c3b620191bcf83fbce809f56bb3fe8e3743163081572a23d99260b99e1ee878813a1b"
             "86eb5b5bb394fe09914f039",
             "6ca0b2167c1db6fba56a6381f78b80923ac9e55f7d6566daaa7df4cb5c9b3870677378cc0723e4f69efacfc62be31160151f231ab"
             "3354fbf3b5e30ba47fdcaa4"},
    };
} // namespace


TEST(BigintTest, MultiplicationAndPower) {
    for (const auto& item: cases) {
        const bigint a = big(item.a);
        const bigint b = big(item.b);
        const bigint m = big(item.m);
        EXPECT_EQ(to_hex(a.mod_mul(b, m).to_bytes()), item.product);
        EXPECT_EQ(to_hex(a.mod_exp(bigint(item.e), m).to_bytes()), item.power);
        const optional<bigint> inverse = a.mod_inverse(m);
        ASSERT_TRUE(inverse.has_value());
        EXPECT_EQ(to_hex(inverse->to_bytes()), item.inverse);
        EXPECT_EQ(a.mod_mul(*inverse, m).compare(bigint(1)), 0);
    }
}

TEST(BigintTest, DivModIdentity) {
    for (const auto& item: cases) {
        const bigint a = big(item.a);
        const bigint m = big(item.m);
        bigint quotient;
        bigint remainder;
        bigint::div_mod(a, m, quotient, remainder);
        EXPECT_EQ(quotient.mul(m).add(remainder).compare(a), 0);
        EXPECT_LT(remainder.compare(m), 0);
    }
}

TEST(BigintTest, EvenModulus) {
    const bigint a = bigint(123456789);
    const bigint m = bigint(1000);
    EXPECT_EQ(a.mod_mul(a, m).compare(bigint(521)), 0);
    EXPECT_EQ(a.mod_exp(bigint(3), m).compare(bigint(69)), 0);
}

TEST(BigintTest, ByteRoundTrip) {
    const bigint value = big(cases[0].a);
    for (size_t length: {size_t(0), size_t(200), size_t(300)}) {
        const byte_vector encoded = value.to_bytes(length);
        EXPECT_EQ(bigint::from_bytes(encoded.view()).compare(value), 0);
    }
    EXPECT_THROW(ignore = value.to_bytes(1), value_exception);
    EXPECT_EQ(bigint(0).to_bytes().size(), 1u);
}

TEST(BigintTest, EdgeAndErrors) {
    EXPECT_THROW(ignore = bigint::from_bytes(byte_vector(2049, 0).view()), value_exception);
    EXPECT_THROW(ignore = bigint(1).mod(bigint(0)), value_exception);
    bigint quotient;
    bigint remainder;
    EXPECT_THROW(bigint::div_mod(bigint(1), bigint(0), quotient, remainder), value_exception);
    EXPECT_THROW(ignore = bigint(1).sub(bigint(2)), value_exception);
    EXPECT_FALSE(bigint(5).mod_inverse(bigint(5)).has_value());
    EXPECT_EQ(bigint(0).bit_length(), 0u);
    EXPECT_TRUE(bigint(3).is_odd());
}

TEST(BigintTest, ConditionalAssign) {
    bigint target(1);
    target.conditional_assign(bigint(2), false);
    EXPECT_EQ(target.compare(bigint(1)), 0);
    target.conditional_assign(bigint(2), true);
    EXPECT_EQ(target.compare(bigint(2)), 0);
}

TEST(BigintTest, ClearResetsAndAllowsReuse) {
    bigint value(0x123456789ULL);
    value.clear();
    EXPECT_TRUE(value.is_zero());
    EXPECT_EQ(value.bit_length(), 0u);
    value = bigint(0xABCDEFULL);
    EXPECT_FALSE(value.is_zero());
    EXPECT_EQ(to_hex(value.to_bytes()), "abcdef");
}

TEST(BigintTest, FixedWidthShapeConsistency) {
    const bigint modulus = big("1fffffffffffffff");
    const bigint base(3);
    const uint64_t exponents[] = {0, 1, 2, 3, 0x0F0F0F0F0F0F0F0FULL, 0x8000000000000001ULL, 0xFFFFFFFFFFFFFFFFULL};
    for (const uint64_t exponent_value: exponents) {
        bigint expected(1);
        bigint power = base.mod(modulus);
        uint64_t remaining = exponent_value;
        while (remaining != 0) {
            if ((remaining & 1U) != 0) {
                expected = expected.mod_mul(power, modulus);
            }
            power = power.mod_mul(power, modulus);
            remaining >>= 1;
        }
        EXPECT_EQ(base.mod_exp(bigint(exponent_value), modulus).compare(expected), 0) << "exponent=" << exponent_value;
    }
    for (const size_t shift: {size_t(0), size_t(1), size_t(31), size_t(32), size_t(63), size_t(64), size_t(127),
                              size_t(128), size_t(255)}) {
        const bigint value = bigint(0x1234567).shl(shift);
        EXPECT_EQ(value.bit_length(), bigint(0x1234567).bit_length() + shift);
        EXPECT_EQ(value.to_bytes(64).size(), 64u);
        EXPECT_EQ(bigint::from_bytes(value.to_bytes(64).view()).compare(value), 0);
    }
    const bigint shapes[] = {bigint(0), bigint(1), bigint(0xFFFFFFFFULL), bigint(1).shl(33), bigint(1).shl(100)};
    for (const bigint& candidate: shapes) {
        for (const bool choose: {false, true}) {
            bigint target(7);
            target.conditional_assign(candidate, choose);
            EXPECT_EQ(target.compare(choose ? candidate : bigint(7)), 0);
        }
    }
    EXPECT_TRUE(bigint(0).is_zero());
    EXPECT_FALSE(bigint(0).is_odd());
    EXPECT_TRUE(bigint(3).is_odd());
    EXPECT_EQ(bigint(0).bit_length(), 0u);
    EXPECT_EQ(bigint(1).bit_length(), 1u);
    EXPECT_EQ(bigint(1).shl(64).bit_length(), 65u);
    EXPECT_EQ(bigint(1).shl(64).compare(bigint(1)), 1);
    EXPECT_EQ(bigint(1).compare(bigint(1).shl(64)), -1);
    EXPECT_EQ(bigint(1).shl(64).bit(64) ? 1 : 0, 1);
    EXPECT_EQ(bigint(1).shl(64).bit(63) ? 1 : 0, 0);
}

TEST(BigintTest, InverseEvenAndOddModuli) {
    const bigint five(5);
    const optional<bigint> inverse_six = five.mod_inverse(bigint(6));
    ASSERT_TRUE(inverse_six.has_value());
    EXPECT_EQ(inverse_six->compare(bigint(5)), 0);
    EXPECT_FALSE(bigint(3).mod_inverse(bigint(6)).has_value());
    const optional<bigint> inverse_ten = bigint(7).mod_inverse(bigint(10));
    ASSERT_TRUE(inverse_ten.has_value());
    EXPECT_EQ(inverse_ten->compare(bigint(3)), 0);
    const optional<bigint> inverse_odd = bigint(3).mod_inverse(bigint(11));
    ASSERT_TRUE(inverse_odd.has_value());
    EXPECT_EQ(inverse_odd->compare(bigint(4)), 0);
    const bigint wide = bigint(1).shl(300).add(bigint(7));
    EXPECT_EQ(wide.mod(bigint(3)).compare(bigint(2)), 0);
}
