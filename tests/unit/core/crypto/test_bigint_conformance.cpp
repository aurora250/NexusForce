#include <NeForce/core/crypto/bigint.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include "test_bigint_conformance_vectors.hpp"
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    namespace vectors = test_bigint_conformance_vectors;
    using vectors::case_status;

    byte_vector decode_hex(const char* text) {
        const optional<byte_vector> decoded = from_hex(string_view(text));
        EXPECT_TRUE(decoded.has_value()) << "invalid hexadecimal vector: " << text;
        return decoded ? *decoded : byte_vector();
    }

    bigint value_of(const char* text) {
        const byte_vector bytes = decode_hex(text);
        return bigint::from_bytes(bytes.view());
    }

    void expect_value(const bigint& actual, const char* expected) {
        EXPECT_EQ(to_hex(actual.to_bytes()), string_view(expected));
    }

    void expect_bytes(const byte_vector& actual, const char* expected) {
        EXPECT_EQ(to_hex(actual), string_view(expected));
    }
} // namespace

TEST(BigIntConformance, FromUInt64) {
    size_t case_index = 0;
    for (const vectors::fromu64_case& test: vectors::fromu64_cases) {
        SCOPED_TRACE(case_index++);
        expect_value(bigint(test.value), test.result);
    }
}

TEST(BigIntConformance, Properties) {
    size_t case_index = 0;
    for (const vectors::properties_case& test: vectors::properties_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.x);
        EXPECT_EQ(value.is_zero(), test.is_zero);
        EXPECT_EQ(value.is_odd(), test.is_odd);
        EXPECT_EQ(static_cast<uint64_t>(value.bit_length()), test.bit_length);
    }
}

TEST(BigIntConformance, Bit) {
    size_t case_index = 0;
    for (const vectors::bit_case& test: vectors::bit_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.x);
        EXPECT_EQ(value.bit(static_cast<size_t>(test.index)), test.result);
    }
}

TEST(BigIntConformance, Compare) {
    size_t case_index = 0;
    for (const vectors::compare_case& test: vectors::compare_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        EXPECT_EQ(lhs.compare(rhs), static_cast<int>(test.result));
    }
}

TEST(BigIntConformance, Add) {
    size_t case_index = 0;
    for (const vectors::add_case& test: vectors::add_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.add(rhs)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.add(rhs), test.result);
    }
}

TEST(BigIntConformance, Sub) {
    size_t case_index = 0;
    for (const vectors::sub_case& test: vectors::sub_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.sub(rhs)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.sub(rhs), test.result);
    }
}

TEST(BigIntConformance, Mul) {
    size_t case_index = 0;
    for (const vectors::mul_case& test: vectors::mul_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.mul(rhs)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.mul(rhs), test.result);
    }
}

TEST(BigIntConformance, Shl) {
    size_t case_index = 0;
    for (const vectors::shl_case& test: vectors::shl_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.a);
        const size_t bits = static_cast<size_t>(test.bits);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(value.shl(bits)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(value.shl(bits), test.result);
    }
}

TEST(BigIntConformance, Shr) {
    size_t case_index = 0;
    for (const vectors::shr_case& test: vectors::shr_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.a);
        expect_value(value.shr(static_cast<size_t>(test.bits)), test.result);
    }
}

TEST(BigIntConformance, DivMod) {
    size_t case_index = 0;
    for (const vectors::divmod_case& test: vectors::divmod_cases) {
        SCOPED_TRACE(case_index++);
        const bigint dividend = value_of(test.a);
        const bigint divisor = value_of(test.b);
        if (test.status == case_status::error) {
            bigint quotient;
            bigint remainder;
            EXPECT_THROW(bigint::div_mod(dividend, divisor, quotient, remainder), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        bigint quotient;
        bigint remainder;
        bigint::div_mod(dividend, divisor, quotient, remainder);
        expect_value(quotient, test.quotient);
        expect_value(remainder, test.remainder);
    }
}

TEST(BigIntConformance, Mod) {
    size_t case_index = 0;
    for (const vectors::mod_case& test: vectors::mod_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.a);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(value.mod(modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(value.mod(modulus), test.result);
    }
}

TEST(BigIntConformance, ModAdd) {
    size_t case_index = 0;
    for (const vectors::modadd_case& test: vectors::modadd_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.mod_add(rhs, modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.mod_add(rhs, modulus), test.result);
    }
}

TEST(BigIntConformance, ModSub) {
    size_t case_index = 0;
    for (const vectors::modsub_case& test: vectors::modsub_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.mod_sub(rhs, modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.mod_sub(rhs, modulus), test.result);
    }
}

TEST(BigIntConformance, ModMul) {
    size_t case_index = 0;
    for (const vectors::modmul_case& test: vectors::modmul_cases) {
        SCOPED_TRACE(case_index++);
        const bigint lhs = value_of(test.a);
        const bigint rhs = value_of(test.b);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(lhs.mod_mul(rhs, modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(lhs.mod_mul(rhs, modulus), test.result);
    }
}

TEST(BigIntConformance, ModExp) {
    size_t case_index = 0;
    for (const vectors::modexp_case& test: vectors::modexp_cases) {
        SCOPED_TRACE(case_index++);
        const bigint base = value_of(test.base);
        const bigint exponent = value_of(test.exponent);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(base.mod_exp(exponent, modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(base.mod_exp(exponent, modulus), test.result);
    }
}

TEST(BigIntConformance, ModExpPublic) {
    size_t case_index = 0;
    for (const vectors::modexppublic_case& test: vectors::modexppublic_cases) {
        SCOPED_TRACE(case_index++);
        const bigint base = value_of(test.base);
        const bigint exponent = value_of(test.exponent);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(base.mod_exp_public(exponent, modulus)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(base.mod_exp_public(exponent, modulus), test.result);
    }
}

TEST(BigIntConformance, ModInverse) {
    size_t case_index = 0;
    for (const vectors::modinverse_case& test: vectors::modinverse_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.a);
        const bigint modulus = value_of(test.modulus);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(value.mod_inverse(modulus)), value_exception);
            continue;
        }
        const optional<bigint> inverse = value.mod_inverse(modulus);
        if (test.status == case_status::none) {
            EXPECT_FALSE(inverse.has_value());
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        ASSERT_TRUE(inverse.has_value());
        expect_value(*inverse, test.result);
    }
}

TEST(BigIntConformance, ConditionalAssign) {
    size_t case_index = 0;
    for (const vectors::conditional_assign_case& test: vectors::conditional_assign_cases) {
        SCOPED_TRACE(case_index++);
        bigint value = value_of(test.x);
        value.conditional_assign(value_of(test.other), test.condition);
        expect_value(value, test.result);
    }
}

TEST(BigIntConformance, Clear) {
    size_t case_index = 0;
    for (const vectors::clear_case& test: vectors::clear_cases) {
        SCOPED_TRACE(case_index++);
        bigint value = value_of(test.x);
        value.clear();
        expect_value(value, test.result);
    }
}

TEST(BigIntConformance, FromBytes) {
    size_t case_index = 0;
    for (const vectors::frombytes_case& test: vectors::frombytes_cases) {
        SCOPED_TRACE(case_index++);
        const byte_vector data = decode_hex(test.data);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(bigint::from_bytes(data.view(), test.big_endian)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_value(bigint::from_bytes(data.view(), test.big_endian), test.result);
    }
}

TEST(BigIntConformance, ToBytes) {
    size_t case_index = 0;
    for (const vectors::tobytes_case& test: vectors::tobytes_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.x);
        const size_t length = static_cast<size_t>(test.length);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(value.to_bytes(length, test.big_endian)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_bytes(value.to_bytes(length, test.big_endian), test.result);
    }
}

TEST(BigIntConformance, ToFixedBytes) {
    size_t case_index = 0;
    for (const vectors::tofixedbytes_case& test: vectors::tofixedbytes_cases) {
        SCOPED_TRACE(case_index++);
        const bigint value = value_of(test.x);
        const size_t length = static_cast<size_t>(test.length);
        if (test.status == case_status::error) {
            EXPECT_THROW(static_cast<void>(value.to_fixed_bytes(length, test.big_endian)), value_exception);
            continue;
        }
        EXPECT_EQ(test.status, case_status::ok);
        expect_bytes(value.to_fixed_bytes(length, test.big_endian), test.result);
    }
}
