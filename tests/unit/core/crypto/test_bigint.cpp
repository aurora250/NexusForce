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

TEST(BigintTest, FixedWidthBytesExport) {
    const bigint value = big("123456789abcdef0");
    EXPECT_EQ(to_hex(value.to_fixed_bytes(12)), "00000000123456789abcdef0");
    EXPECT_EQ(to_hex(value.to_fixed_bytes(12, false)), "f0debc9a7856341200000000");
    EXPECT_EQ(to_hex(bigint(0).to_fixed_bytes(4)), "00000000");
    EXPECT_EQ(bigint::from_bytes(value.to_fixed_bytes(12).view()).compare(value), 0);
    const bigint full_width = bigint(1).shl(160).sub(bigint(1));
    const byte_vector full_bytes = full_width.to_fixed_bytes(20);
    ASSERT_EQ(full_bytes.size(), 20u);
    EXPECT_EQ(full_bytes[0], 0xFF);
    EXPECT_EQ(full_bytes[19], 0xFF);
    EXPECT_THROW(ignore = value.to_fixed_bytes(0), value_exception);
    EXPECT_THROW(ignore = value.to_fixed_bytes(2049), value_exception);
    EXPECT_THROW(ignore = value.to_bytes(1), value_exception);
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

TEST(BigintTest, MovedFromValueBehavesAsZero) {
    bigint source(0x123456789ULL);
    bigint moved(move(source));
    EXPECT_EQ(moved.compare(bigint(0x123456789ULL)), 0);
    EXPECT_TRUE(source.is_zero());
    EXPECT_FALSE(source.is_odd());
    EXPECT_EQ(source.bit_length(), 0u);
    EXPECT_FALSE(source.bit(0));
    EXPECT_EQ(source.compare(bigint(0)), 0);
    const byte_vector bytes = source.to_bytes();
    ASSERT_EQ(bytes.size(), 1u);
    EXPECT_EQ(bytes[0], 0);
    EXPECT_EQ(source.add(bigint(2)).compare(bigint(2)), 0);
    EXPECT_TRUE(source.mul(bigint(3)).is_zero());
    EXPECT_TRUE(source.mod(bigint(7)).is_zero());
    EXPECT_THROW(ignore = bigint(5).mod(source), value_exception);
    EXPECT_TRUE(source.shl(5).is_zero());
    EXPECT_TRUE(source.shr(5).is_zero());
    EXPECT_EQ(source.mod_add(bigint(1), bigint(7)).compare(bigint(1)), 0);
    EXPECT_EQ(source.mod_sub(bigint(1), bigint(7)).compare(bigint(6)), 0);
    EXPECT_TRUE(source.mod_mul(bigint(1), bigint(7)).is_zero());
    EXPECT_TRUE(source.mod_exp(bigint(3), bigint(7)).is_zero());
    EXPECT_FALSE(source.mod_inverse(bigint(7)).has_value());
    bigint quotient;
    bigint remainder;
    bigint::div_mod(source, bigint(7), quotient, remainder);
    EXPECT_TRUE(quotient.is_zero());
    EXPECT_TRUE(remainder.is_zero());
    bigint target(4);
    target.conditional_assign(source, true);
    EXPECT_TRUE(target.is_zero());
    bigint copy(source);
    EXPECT_TRUE(copy.is_zero());
    bigint copy_assigned(5);
    copy_assigned = source;
    EXPECT_TRUE(copy_assigned.is_zero());
    source.clear();
    EXPECT_TRUE(source.is_zero());
    source = bigint(9);
    EXPECT_EQ(source.compare(bigint(9)), 0);

    bigint assigned_source(0xABCDEFULL);
    bigint assigned;
    assigned = move(assigned_source);
    EXPECT_EQ(assigned.compare(bigint(0xABCDEFULL)), 0);
    EXPECT_TRUE(assigned_source.is_zero());
    EXPECT_EQ(assigned_source.bit_length(), 0u);
    EXPECT_EQ(assigned_source.to_bytes().size(), 1u);
    EXPECT_FALSE(assigned_source.bit(0));
    EXPECT_THROW(ignore = bigint(5).mod(assigned_source), value_exception);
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
    const optional<bigint> inverse_eight = bigint(3).mod_inverse(bigint(8));
    ASSERT_TRUE(inverse_eight.has_value());
    EXPECT_EQ(inverse_eight->compare(bigint(3)), 0);
    const optional<bigint> inverse_sixteen = bigint(5).mod_inverse(bigint(16));
    ASSERT_TRUE(inverse_sixteen.has_value());
    EXPECT_EQ(inverse_sixteen->compare(bigint(13)), 0);
    byte_vector wide_sixteen(32, 0);
    wide_sixteen.back() = 0x10;
    const optional<bigint> inverse_wide = bigint(5).mod_inverse(bigint::from_bytes(wide_sixteen.view()));
    ASSERT_TRUE(inverse_wide.has_value());
    EXPECT_EQ(inverse_wide->compare(bigint(13)), 0);
    const bigint wide = bigint(1).shl(300).add(bigint(7));
    EXPECT_EQ(wide.mod(bigint(3)).compare(bigint(2)), 0);
}

TEST(BigintTest, LeadingZeroEncodingsBehaveIdentically) {
    const byte_vector minimal = from_hex("123456789abcdef0").value();
    const bigint reference = bigint::from_bytes(minimal.view());
    const bigint addend(0xBEEF);
    const bigint factor(0x100000001ULL);
    const bigint modulus(1000000007);
    const bigint even_modulus(1000000006);
    const bigint exponent(65537);
    bigint reference_quotient;
    bigint reference_remainder;
    bigint::div_mod(reference, modulus, reference_quotient, reference_remainder);
    const size_t prefixes[] = {size_t(0), size_t(1), size_t(2), size_t(7), size_t(32), size_t(200), size_t(2040)};
    for (const size_t prefix: prefixes) {
        byte_vector encoded(prefix, 0);
        encoded.insert(encoded.end(), minimal.begin(), minimal.end());
        const bigint value = bigint::from_bytes(encoded.view());
        EXPECT_EQ(value.compare(reference), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.bit_length(), reference.bit_length()) << "prefix=" << prefix;
        EXPECT_EQ(value.is_odd(), reference.is_odd()) << "prefix=" << prefix;
        EXPECT_EQ(to_hex(value.to_bytes()), to_hex(reference.to_bytes())) << "prefix=" << prefix;
        EXPECT_EQ(value.bit(63), reference.bit(63)) << "prefix=" << prefix;
        EXPECT_FALSE(value.bit(1000)) << "prefix=" << prefix;
        EXPECT_EQ(value.add(addend).compare(reference.add(addend)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.sub(addend).compare(reference.sub(addend)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mul(factor).compare(reference.mul(factor)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mod(modulus).compare(reference.mod(modulus)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mod_add(addend, modulus).compare(reference.mod_add(addend, modulus)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mod_sub(addend, modulus).compare(reference.mod_sub(addend, modulus)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mod_mul(factor, modulus).compare(reference.mod_mul(factor, modulus)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.mod_exp(exponent, modulus).compare(reference.mod_exp(exponent, modulus)), 0)
                << "prefix=" << prefix;
        EXPECT_EQ(value.mod_exp(exponent, even_modulus).compare(reference.mod_exp(exponent, even_modulus)), 0)
                << "prefix=" << prefix;
        const optional<bigint> inverse = value.mod_inverse(modulus);
        const optional<bigint> reference_inverse = reference.mod_inverse(modulus);
        ASSERT_EQ(inverse.has_value(), reference_inverse.has_value()) << "prefix=" << prefix;
        if (inverse) {
            EXPECT_EQ(inverse->compare(*reference_inverse), 0) << "prefix=" << prefix;
        }
        bigint quotient;
        bigint remainder;
        bigint::div_mod(value, modulus, quotient, remainder);
        EXPECT_EQ(quotient.compare(reference_quotient), 0) << "prefix=" << prefix;
        EXPECT_EQ(remainder.compare(reference_remainder), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.shl(13).compare(reference.shl(13)), 0) << "prefix=" << prefix;
        EXPECT_EQ(value.shr(13).compare(reference.shr(13)), 0) << "prefix=" << prefix;
    }
}

TEST(BigintTest, SameWidthDifferentValuesOperations) {
    const size_t width = 40;
    byte_vector patterns[5];
    for (size_t index = 0; index < 5; ++index) {
        patterns[index].assign(width, 0);
    }
    patterns[1][width - 1] = 0x5A;
    for (size_t index = 0; index < width; ++index) {
        patterns[2][index] = 0xFF;
        patterns[3][index] = static_cast<byte_t>(index % 3 == 0 ? 0x00 : (index * 37 + 11) & 0xFF);
    }
    patterns[4][0] = 0x80;
    patterns[4][width / 2] = 0x01;
    bigint wide[5];
    bigint compact[5];
    for (size_t index = 0; index < 5; ++index) {
        wide[index] = bigint::from_bytes(patterns[index].view());
        compact[index] = bigint::from_bytes(wide[index].to_bytes().view());
        EXPECT_EQ(wide[index].compare(compact[index]), 0);
        EXPECT_EQ(wide[index].bit_length(), compact[index].bit_length());
        EXPECT_EQ(to_hex(wide[index].to_bytes()), to_hex(compact[index].to_bytes()));
    }
    const bigint modulus(1000000007);
    const bigint even_modulus(1000000006);
    const bigint exponent(65537);
    for (size_t lhs = 0; lhs < 5; ++lhs) {
        for (size_t rhs = 0; rhs < 5; ++rhs) {
            EXPECT_EQ(wide[lhs].add(wide[rhs]).compare(compact[lhs].add(compact[rhs])), 0);
            EXPECT_EQ(wide[lhs].mul(wide[rhs]).compare(compact[lhs].mul(compact[rhs])), 0);
            if (wide[lhs].compare(wide[rhs]) >= 0) {
                EXPECT_EQ(wide[lhs].sub(wide[rhs]).compare(compact[lhs].sub(compact[rhs])), 0);
            }
            EXPECT_EQ(wide[lhs].mod(modulus).compare(compact[lhs].mod(modulus)), 0);
            EXPECT_EQ(wide[lhs].mod_add(wide[rhs], modulus).compare(compact[lhs].mod_add(compact[rhs], modulus)), 0);
            EXPECT_EQ(wide[lhs].mod_sub(wide[rhs], modulus).compare(compact[lhs].mod_sub(compact[rhs], modulus)), 0);
            EXPECT_EQ(wide[lhs].mod_mul(wide[rhs], modulus).compare(compact[lhs].mod_mul(compact[rhs], modulus)), 0);
            EXPECT_EQ(wide[lhs]
                              .mod_mul(wide[rhs], even_modulus)
                              .compare(compact[lhs].mod_mul(compact[rhs], even_modulus)),
                      0);
            bigint wide_q;
            bigint wide_r;
            bigint compact_q;
            bigint compact_r;
            bigint::div_mod(wide[lhs], wide[rhs].is_zero() ? modulus : wide[rhs], wide_q, wide_r);
            bigint::div_mod(compact[lhs], compact[rhs].is_zero() ? modulus : compact[rhs], compact_q, compact_r);
            EXPECT_EQ(wide_q.compare(compact_q), 0);
            EXPECT_EQ(wide_r.compare(compact_r), 0);
            const optional<bigint> wide_inverse = wide[lhs].mod_inverse(modulus);
            const optional<bigint> compact_inverse = compact[lhs].mod_inverse(modulus);
            ASSERT_EQ(wide_inverse.has_value(), compact_inverse.has_value());
            if (wide_inverse) {
                EXPECT_EQ(wide_inverse->compare(*compact_inverse), 0);
            }
            const optional<bigint> wide_even_inverse = wide[lhs].mod_inverse(even_modulus);
            const optional<bigint> compact_even_inverse = compact[lhs].mod_inverse(even_modulus);
            ASSERT_EQ(wide_even_inverse.has_value(), compact_even_inverse.has_value());
            if (wide_even_inverse) {
                EXPECT_EQ(wide_even_inverse->compare(*compact_even_inverse), 0);
            }
        }
        EXPECT_EQ(wide[lhs].mod_exp(exponent, modulus).compare(compact[lhs].mod_exp(exponent, modulus)), 0);
        EXPECT_EQ(wide[lhs].mod_exp_public(exponent, modulus).compare(compact[lhs].mod_exp_public(exponent, modulus)),
                  0);
        EXPECT_EQ(wide[lhs].mod_exp(exponent, even_modulus).compare(compact[lhs].mod_exp(exponent, even_modulus)), 0);
        EXPECT_EQ(wide[lhs].shl(13).compare(compact[lhs].shl(13)), 0);
        EXPECT_EQ(wide[lhs].shr(13).compare(compact[lhs].shr(13)), 0);
        EXPECT_EQ(wide[lhs].bit(63), compact[lhs].bit(63));
        EXPECT_EQ(wide[lhs].bit(159), compact[lhs].bit(159));
        bigint assigned(1);
        assigned.conditional_assign(wide[lhs], true);
        EXPECT_EQ(assigned.compare(wide[lhs]), 0);
        assigned.conditional_assign(compact[lhs], false);
        EXPECT_EQ(assigned.compare(wide[lhs]), 0);
    }
}

TEST(BigintTest, ExtremeWidthsAllZeroAndFullLimbValues) {
    const byte_vector zero_bytes(2048, 0);
    const bigint broad_zero = bigint::from_bytes(zero_bytes.view());
    EXPECT_TRUE(broad_zero.is_zero());
    EXPECT_FALSE(broad_zero.is_odd());
    EXPECT_EQ(broad_zero.bit_length(), 0u);
    EXPECT_EQ(to_hex(broad_zero.to_bytes()), "00");
    EXPECT_EQ(broad_zero.compare(bigint(0)), 0);
    EXPECT_FALSE(broad_zero.bit(0));
    EXPECT_FALSE(broad_zero.bit(16383));
    EXPECT_TRUE(broad_zero.shl(1).is_zero());
    EXPECT_TRUE(broad_zero.shl(16384).is_zero());
    EXPECT_THROW(ignore = broad_zero.shl(16385), value_exception);
    EXPECT_TRUE(broad_zero.shr(16384).is_zero());
    EXPECT_EQ(broad_zero.add(bigint(1)).compare(bigint(1)), 0);
    EXPECT_TRUE(broad_zero.mul(bigint(3)).is_zero());
    EXPECT_TRUE(broad_zero.mod(bigint(7)).is_zero());
    EXPECT_EQ(broad_zero.mod_add(bigint(1), bigint(7)).compare(bigint(1)), 0);
    EXPECT_EQ(broad_zero.mod_sub(bigint(1), bigint(7)).compare(bigint(6)), 0);
    EXPECT_TRUE(broad_zero.mod_mul(bigint(3), bigint(7)).is_zero());
    EXPECT_TRUE(broad_zero.mod_exp(bigint(3), bigint(7)).is_zero());
    EXPECT_FALSE(broad_zero.mod_inverse(bigint(7)).has_value());

    const byte_vector full_bytes(2048, 0xFF);
    const bigint full = bigint::from_bytes(full_bytes.view());
    EXPECT_FALSE(full.is_zero());
    EXPECT_TRUE(full.is_odd());
    EXPECT_EQ(full.bit_length(), 16384u);
    const byte_vector full_output = full.to_bytes(2048);
    EXPECT_EQ(full_output.size(), 2048u);
    EXPECT_EQ(full_output.front(), 0xFF);
    EXPECT_EQ(full_output.back(), 0xFF);
    EXPECT_TRUE(full.bit(16383));
    EXPECT_FALSE(full.bit(16384));
    EXPECT_THROW(ignore = full.add(bigint(1)), value_exception);
    EXPECT_THROW(ignore = full.mul(bigint(2)), value_exception);
    EXPECT_THROW(ignore = full.shl(1), value_exception);
    EXPECT_EQ(full.sub(bigint(0)).compare(full), 0);
    EXPECT_EQ(full.shl(0).compare(full), 0);
    EXPECT_TRUE(full.shr(16384).is_zero());
    EXPECT_TRUE(full.mod(bigint(1)).is_zero());

    byte_vector broad_one_bytes(2048, 0);
    broad_one_bytes.back() = 1;
    const bigint broad_one = bigint::from_bytes(broad_one_bytes.view());
    EXPECT_EQ(broad_one.bit_length(), 1u);
    EXPECT_TRUE(broad_one.is_odd());
    EXPECT_EQ(to_hex(broad_one.to_bytes()), "01");
    EXPECT_EQ(broad_one.add(bigint(1)).compare(bigint(2)), 0);
    EXPECT_EQ(broad_one.mul(bigint(3)).compare(bigint(3)), 0);
    EXPECT_EQ(broad_one.mod(bigint(7)).compare(bigint(1)), 0);
    EXPECT_EQ(broad_one.mod_add(broad_one, bigint(7)).compare(bigint(2)), 0);
    EXPECT_EQ(broad_one.mod_mul(broad_one, bigint(7)).compare(bigint(1)), 0);
    EXPECT_EQ(broad_one.mod_exp(bigint(3), bigint(7)).compare(bigint(1)), 0);
    EXPECT_EQ(broad_one.shl(1).compare(bigint(2)), 0);
    const optional<bigint> broad_inverse = broad_one.mod_inverse(bigint(7));
    ASSERT_TRUE(broad_inverse.has_value());
    EXPECT_EQ(broad_inverse->compare(bigint(1)), 0);
    EXPECT_THROW(ignore = bigint::from_bytes(byte_vector(2049, 0).view()), value_exception);
}

TEST(BigintTest, ModulusLeadingZeroWidthInvariance) {
    const byte_vector minimal_odd = from_hex("07").value();
    const byte_vector minimal_even = from_hex("06").value();
    const byte_vector minimal_one = from_hex("01").value();
    const bigint odd_reference = bigint::from_bytes(minimal_odd.view());
    const bigint even_reference = bigint::from_bytes(minimal_even.view());
    const bigint one_reference = bigint::from_bytes(minimal_one.view());
    byte_vector base_bytes(16, 0);
    for (size_t index = 0; index < base_bytes.size(); ++index) {
        base_bytes[index] = static_cast<byte_t>((index * 29 + 3) & 0xFF);
    }
    base_bytes.back() |= 0x01;
    const bigint base = bigint::from_bytes(base_bytes.view());
    const bigint exponent(13);
    const bigint other(0x123456789ULL);
    const size_t prefixes[] = {size_t(0), size_t(1), size_t(4), size_t(32)};
    for (const size_t prefix: prefixes) {
        byte_vector odd_bytes(prefix, 0);
        odd_bytes.insert(odd_bytes.end(), minimal_odd.begin(), minimal_odd.end());
        byte_vector even_bytes(prefix, 0);
        even_bytes.insert(even_bytes.end(), minimal_even.begin(), minimal_even.end());
        byte_vector one_bytes(prefix, 0);
        one_bytes.insert(one_bytes.end(), minimal_one.begin(), minimal_one.end());
        const bigint odd_modulus = bigint::from_bytes(odd_bytes.view());
        const bigint even_modulus = bigint::from_bytes(even_bytes.view());
        const bigint one_modulus = bigint::from_bytes(one_bytes.view());
        EXPECT_EQ(base.mod(odd_modulus).compare(base.mod(odd_reference)), 0);
        EXPECT_EQ(base.mod(even_modulus).compare(base.mod(even_reference)), 0);
        EXPECT_EQ(base.mod(one_modulus).compare(base.mod(one_reference)), 0);
        EXPECT_EQ(base.mod_add(other, odd_modulus).compare(base.mod_add(other, odd_reference)), 0);
        EXPECT_EQ(base.mod_sub(other, odd_modulus).compare(base.mod_sub(other, odd_reference)), 0);
        EXPECT_EQ(base.mod_mul(other, odd_modulus).compare(base.mod_mul(other, odd_reference)), 0);
        EXPECT_EQ(base.mod_mul(other, even_modulus).compare(base.mod_mul(other, even_reference)), 0);
        EXPECT_EQ(base.mod_exp(exponent, odd_modulus).compare(base.mod_exp(exponent, odd_reference)), 0);
        EXPECT_EQ(base.mod_exp(exponent, even_modulus).compare(base.mod_exp(exponent, even_reference)), 0);
        EXPECT_TRUE(base.mod_exp(exponent, one_modulus).is_zero());
        EXPECT_EQ(base.mod_add(other, one_modulus).compare(bigint(0)), 0);
        EXPECT_EQ(base.mod_sub(other, one_modulus).compare(bigint(0)), 0);
        EXPECT_EQ(base.mod_mul(other, one_modulus).compare(bigint(0)), 0);
        EXPECT_FALSE(base.mod_inverse(one_modulus).has_value());
        const optional<bigint> inverse_odd = base.mod_inverse(odd_modulus);
        const optional<bigint> reference_inverse = base.mod_inverse(odd_reference);
        ASSERT_EQ(inverse_odd.has_value(), reference_inverse.has_value());
        if (inverse_odd) {
            EXPECT_EQ(inverse_odd->compare(*reference_inverse), 0);
        }
    }
}

TEST(BigintTest, ExponentRepresentationWidthInvariance) {
    const byte_vector exponent_bytes = from_hex("010001").value();
    const bigint base(0x123456789ULL);
    const bigint modulus(1000000007);
    const bigint reference = base.mod_exp(bigint(65537), modulus);
    const bigint reference_public = base.mod_exp_public(bigint(65537), modulus);
    const size_t prefixes[] = {size_t(0), size_t(4), size_t(32)};
    for (const size_t prefix: prefixes) {
        byte_vector encoded(prefix, 0);
        encoded.insert(encoded.end(), exponent_bytes.begin(), exponent_bytes.end());
        const bigint exponent = bigint::from_bytes(encoded.view());
        EXPECT_EQ(exponent.bit_length(), 17u);
        EXPECT_EQ(base.mod_exp(exponent, modulus).compare(reference), 0);
        EXPECT_EQ(base.mod_exp_public(exponent, modulus).compare(reference_public), 0);
        EXPECT_EQ(base.mod_exp(exponent, modulus).compare(base.mod_exp_public(exponent, modulus)), 0);
    }
}

TEST(BigintTest, Uint64WidthsAndSelfAssignment) {
    const bigint low(0x12345678ULL);
    EXPECT_EQ(low.bit_length(), 29u);
    EXPECT_EQ(to_hex(low.to_bytes()), "12345678");
    const bigint high(0x123456789ABCDEF0ULL);
    EXPECT_EQ(high.bit_length(), 61u);
    EXPECT_EQ(to_hex(high.to_bytes()), "123456789abcdef0");
    const bigint maximum(0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(maximum.bit_length(), 64u);
    EXPECT_EQ(to_hex(maximum.to_bytes()), "ffffffffffffffff");
    const bigint one_high(0x100000000ULL);
    EXPECT_EQ(one_high.bit_length(), 33u);
    EXPECT_EQ(to_hex(one_high.to_bytes()), "0100000000");

    bigint self_copy(0x1122334455667788ULL);
    const bigint& copy_reference = self_copy;
    self_copy = copy_reference;
    EXPECT_EQ(to_hex(self_copy.to_bytes()), "1122334455667788");
    bigint other(7);
    self_copy = other;
    EXPECT_EQ(self_copy.compare(bigint(7)), 0);
    bigint self_move(0xABCDEF0123456789ULL);
    bigint& move_reference = self_move;
    self_move = move(move_reference);
    EXPECT_EQ(to_hex(self_move.to_bytes()), "abcdef0123456789");
    self_move = move(other);
    EXPECT_EQ(self_move.compare(bigint(7)), 0);
}

TEST(BigintTest, PublicExponentAndEvenInverseEdgeWidths) {
    const bigint base(5);
    const bigint modulus(23);
    EXPECT_EQ(base.mod_exp_public(bigint(0), modulus).compare(bigint(1)), 0);
    EXPECT_EQ(base.mod_exp_public(bigint(1), modulus).compare(bigint(5)), 0);
    EXPECT_TRUE(base.mod_exp_public(bigint(0), bigint(1)).is_zero());
    for (const size_t shift: {size_t(32), size_t(64), size_t(96), size_t(128)}) {
        const bigint power_of_two = bigint(1).shl(shift);
        for (const uint64_t value: {uint64_t(3), uint64_t(5), uint64_t(7)}) {
            const optional<bigint> inverse = bigint(value).mod_inverse(power_of_two);
            ASSERT_TRUE(inverse.has_value());
            EXPECT_EQ(bigint(value).mod_mul(*inverse, power_of_two).compare(bigint(1)), 0);
        }
        const bigint mixed = bigint(3).shl(shift);
        const optional<bigint> mixed_inverse = bigint(5).mod_inverse(mixed);
        ASSERT_TRUE(mixed_inverse.has_value());
        EXPECT_EQ(bigint(5).mod_mul(*mixed_inverse, mixed).compare(bigint(1)), 0);
    }
    EXPECT_FALSE(bigint(2).mod_inverse(bigint(1).shl(64)).has_value());
}

TEST(BigintTest, EmptyMovedFromOperands) {
    bigint carrier(0x12345678ULL);
    const bigint moved_out = move(carrier);
    EXPECT_EQ(moved_out.bit_length(), 29u);
    EXPECT_TRUE(carrier.is_zero());
    bigint second_holder(0x1);
    const bigint second_out = move(second_holder);
    EXPECT_EQ(second_out.compare(bigint(1)), 0);
    EXPECT_TRUE(second_holder.is_zero());
    EXPECT_EQ(carrier.add(second_holder).compare(bigint(0)), 0);
    EXPECT_EQ(carrier.sub(second_holder).compare(bigint(0)), 0);
    EXPECT_EQ(carrier.mul(second_holder).compare(bigint(0)), 0);
    EXPECT_TRUE(bigint(5).mul(second_holder).is_zero());
    EXPECT_EQ(carrier.compare(second_holder), 0);
    EXPECT_EQ(carrier.mod_add(second_holder, bigint(7)).compare(bigint(0)), 0);
    EXPECT_EQ(carrier.mod_sub(second_holder, bigint(7)).compare(bigint(0)), 0);
    EXPECT_EQ(carrier.mod_mul(second_holder, bigint(7)).compare(bigint(0)), 0);
    EXPECT_TRUE(carrier.mod_exp(bigint(3), bigint(7)).is_zero());
    bigint empty_target(0x55);
    const bigint empty_sink = move(empty_target);
    EXPECT_EQ(empty_sink.compare(bigint(0x55)), 0);
    empty_target.conditional_assign(carrier, true);
    EXPECT_TRUE(empty_target.is_zero());
    empty_target.conditional_assign(carrier, false);
    EXPECT_TRUE(empty_target.is_zero());
}

TEST(BigintTest, MontgomeryCacheRotationAcrossWidths) {
    for (const size_t width: {size_t(1), size_t(2), size_t(3), size_t(4), size_t(5), size_t(6), size_t(7), size_t(8),
                              size_t(9), size_t(10), size_t(11)}) {
        byte_vector bytes(width * 4, 0);
        bytes[0] = 0x01;
        bytes.back() = static_cast<byte_t>(0x1F | 0x01);
        const bigint modulus = bigint::from_bytes(bytes.view());
        const bigint lhs(3);
        const bigint rhs(5);
        EXPECT_EQ(lhs.mod_mul(rhs, modulus).compare(bigint(15).mod(modulus)), 0);
        EXPECT_EQ(lhs.mod_exp_public(bigint(5), modulus).compare(bigint(243).mod(modulus)), 0);
    }
}

TEST(BigintTest, MaxWidthAddPreservesOverflowBoundary) {
    const byte_vector full_bytes(2048, 0xFF);
    const bigint full = bigint::from_bytes(full_bytes.view());
    const bigint widened = full.add(bigint(0));
    EXPECT_EQ(widened.compare(full), 0);
    EXPECT_EQ(full.compare(full), 0);
    EXPECT_THROW(ignore = widened.add(full), value_exception);
    EXPECT_THROW(ignore = widened.add(widened), value_exception);
    EXPECT_THROW(ignore = full.add(full), value_exception);
    EXPECT_TRUE(full.sub(full).is_zero());
    EXPECT_EQ(widened.shr(1).compare(full.shr(1)), 0);
    EXPECT_EQ(widened.mul(bigint(1)).compare(full), 0);
    EXPECT_EQ(widened.mod_sub(bigint(1), widened).compare(full.sub(bigint(1))), 0);
    bigint target = full;
    target.conditional_assign(full, true);
    EXPECT_EQ(target.compare(full), 0);
}

TEST(BigintTest, MaxWidthShiftAndDivisionBoundaries) {
    const byte_vector full_bytes(2048, 0xFF);
    const bigint full = bigint::from_bytes(full_bytes.view());
    EXPECT_THROW(ignore = bigint(1).shl(16384), value_exception);
    const bigint half = full.shr(1);
    EXPECT_EQ(half.bit_length(), 16383u);
    EXPECT_TRUE(half.bit(16382));
    EXPECT_FALSE(half.bit(16383));
    EXPECT_EQ(half.shl(1).compare(full.sub(bigint(1))), 0);
    bigint quotient;
    bigint remainder;
    bigint::div_mod(full, bigint(7), quotient, remainder);
    EXPECT_EQ(quotient.mul(bigint(7)).add(remainder).compare(full), 0);
    EXPECT_LT(remainder.compare(bigint(7)), 0);
}

TEST(BigintTest, MaxWidthModularBoundaries) {
    const byte_vector full_bytes(2048, 0xFF);
    const bigint full = bigint::from_bytes(full_bytes.view());
    EXPECT_TRUE(full.mod(full).is_zero());
    EXPECT_EQ(bigint(2).mod_mul(bigint(3), full).compare(bigint(6)), 0);
    EXPECT_EQ(bigint(2).mod_add(bigint(3), full).compare(bigint(5)), 0);
    EXPECT_EQ(bigint(2).mod_sub(bigint(3), full).compare(full.sub(bigint(1))), 0);
    EXPECT_EQ(bigint(2).mod_exp_public(bigint(5), full).compare(bigint(32)), 0);
    EXPECT_EQ(bigint(2).mod_mul(bigint(3), full.sub(bigint(1))).compare(bigint(6)), 0);
    const bigint exponent(0xFFFFFFFFULL);
    EXPECT_EQ(bigint(2)
                      .mod_exp(exponent, bigint(1000000007))
                      .compare(bigint(2).mod_exp_public(exponent, bigint(1000000007))),
              0);
    EXPECT_THROW(ignore = full.mul(full), value_exception);
    EXPECT_EQ(full.mul(bigint(1)).compare(full), 0);
}

TEST(BigintTest, MovedFromMaxWidthOperandBoundaries) {
    const byte_vector full_bytes(2048, 0xFF);
    const bigint full = bigint::from_bytes(full_bytes.view());
    bigint source = full;
    bigint moved(move(source));
    EXPECT_EQ(moved.compare(full), 0);
    EXPECT_TRUE(source.is_zero());
    EXPECT_EQ(source.add(full).compare(full), 0);
    EXPECT_EQ(source.sub(bigint(0)).compare(bigint(0)), 0);
    EXPECT_EQ(source.mul(full).compare(bigint(0)), 0);
    source.conditional_assign(full, true);
    EXPECT_EQ(source.compare(full), 0);
}

TEST(BigintTest, EvenModulusLargeTrailingZeroInverse) {
    const bigint moduli[] = {bigint(1).shl(521), bigint(3).shl(521), bigint(1).shl(512)};
    const bigint values[] = {bigint(3), bigint(5), bigint(3)};
    for (size_t index = 0; index < 3; ++index) {
        const optional<bigint> inverse = values[index].mod_inverse(moduli[index]);
        ASSERT_TRUE(inverse.has_value());
        EXPECT_EQ(values[index].mod_mul(*inverse, moduli[index]).compare(bigint(1)), 0);
    }
}
