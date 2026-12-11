#include <NeForce/core/crypto/bigint.hpp>
#include <gtest/gtest.h>
#include "vec_crypto_util.hpp"
using namespace neforce;

namespace {
    bigint parse_value(const string& text) {
        const byte_vector bytes = veccrypto::hex(text);
        return bigint::from_bytes(bytes.view());
    }

    void expect_bytes(const bigint& value, const string& expected, const bool big_endian = true) {
        const byte_vector actual = value.to_bytes(0, big_endian);
        const byte_vector reference = veccrypto::hex(expected);
        EXPECT_EQ(veccrypto::to_hex(actual), veccrypto::to_hex(reference));
    }

    void run_case_impl(const veccrypto::table_row& row) {
        const string& op = row.at(0);
        const string& in1 = row.at(1);
        const string& in2 = row.at(2);
        const string& in3 = row.at(3);
        const string& out1 = row.at(4);
        const string& out2 = row.at(5);
        if (op == "add") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(a.add(b)), value_exception);
            } else {
                expect_bytes(a.add(b), out1);
            }
        } else if (op == "sub") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(a.sub(b)), value_exception);
            } else {
                expect_bytes(a.sub(b), out1);
            }
        } else if (op == "mul") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(a.mul(b)), value_exception);
            } else {
                expect_bytes(a.mul(b), out1);
            }
        } else if (op == "divmod") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            if (out1 == "ERR") {
                bigint quotient;
                bigint remainder;
                EXPECT_THROW(bigint::div_mod(a, b, quotient, remainder), value_exception);
            } else {
                bigint quotient;
                bigint remainder;
                bigint::div_mod(a, b, quotient, remainder);
                expect_bytes(quotient, out1);
                expect_bytes(remainder, out2);
            }
        } else if (op == "mod") {
            const bigint a = parse_value(in1);
            const bigint modulus = parse_value(in2);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(a.mod(modulus)), value_exception);
            } else {
                expect_bytes(a.mod(modulus), out1);
            }
        } else if (op == "modadd" || op == "modsub" || op == "modmul") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            const bigint modulus = parse_value(in3);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(a.mod_add(b, modulus)), value_exception);
                EXPECT_THROW(static_cast<void>(a.mod_sub(b, modulus)), value_exception);
                EXPECT_THROW(static_cast<void>(a.mod_mul(b, modulus)), value_exception);
            } else if (op == "modadd") {
                expect_bytes(a.mod_add(b, modulus), out1);
            } else if (op == "modsub") {
                expect_bytes(a.mod_sub(b, modulus), out1);
            } else {
                expect_bytes(a.mod_mul(b, modulus), out1);
            }
        } else if (op == "modexp") {
            const bigint base = parse_value(in1);
            const bigint exponent = parse_value(in2);
            const bigint modulus = parse_value(in3);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(base.mod_exp(exponent, modulus)), value_exception);
            } else {
                expect_bytes(base.mod_exp(exponent, modulus), out1);
            }
        } else if (op == "modinv") {
            const bigint value = parse_value(in1);
            const bigint modulus = parse_value(in2);
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(value.mod_inverse(modulus)), value_exception);
            } else if (out1 == "NONE") {
                EXPECT_FALSE(value.mod_inverse(modulus).has_value());
            } else {
                const optional<bigint> inverse = value.mod_inverse(modulus);
                ASSERT_TRUE(inverse.has_value());
                expect_bytes(*inverse, out1);
                const bigint reduced = value.mod(modulus);
                if (modulus.compare(bigint(1)) > 0) {
                    expect_bytes(reduced.mod_mul(*inverse, modulus), "01");
                }
            }
        } else if (op == "shl") {
            const bigint value = parse_value(in1);
            const size_t shift = to_uint64(in2.view());
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(value.shl(shift)), value_exception);
            } else {
                expect_bytes(value.shl(shift), out1);
            }
        } else if (op == "shr") {
            const bigint value = parse_value(in1);
            expect_bytes(value.shr(to_uint64(in2.view())), out1);
        } else if (op == "compare") {
            const bigint a = parse_value(in1);
            const bigint b = parse_value(in2);
            const int expected = to_int32(out1.view());
            EXPECT_EQ(a.compare(b), expected);
            EXPECT_EQ(b.compare(a), -expected);
        } else if (op == "bitlen") {
            const bigint value = parse_value(in1);
            EXPECT_EQ(value.bit_length(), to_uint64(out1.view()));
            if (!value.is_zero()) {
                EXPECT_TRUE(value.bit(value.bit_length() - 1));
                EXPECT_FALSE(value.bit(value.bit_length()));
            }
        } else if (op == "to_bytes") {
            const bigint value = parse_value(in1);
            const size_t length = to_uint64(in2.view());
            const bool big_endian = in3 != "le";
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(value.to_bytes(length, big_endian)), value_exception);
            } else {
                const byte_vector actual = value.to_bytes(length, big_endian);
                EXPECT_EQ(veccrypto::to_hex(actual), out1);
                const bigint restored = bigint::from_bytes(actual.view(), big_endian);
                EXPECT_EQ(restored.compare(value), 0);
            }
        } else if (op == "from_bytes") {
            const byte_vector bytes = veccrypto::hex(in1);
            const bool big_endian = in2 != "le";
            if (out1 == "ERR") {
                EXPECT_THROW(static_cast<void>(bigint::from_bytes(bytes.view(), big_endian)), value_exception);
            } else {
                const bigint value = bigint::from_bytes(bytes.view(), big_endian);
                expect_bytes(value, out1);
            }
        } else {
            ADD_FAILURE() << "unknown bigint vector op: " << op.data();
        }
    }

    void run_case(const veccrypto::table_row& row) {
        try {
            run_case_impl(row);
        } catch (const exception& error) {
            ADD_FAILURE() << "unexpected exception: " << error.what();
        } catch (...) {
            ADD_FAILURE() << "unexpected non-standard exception";
        }
    }
} // namespace


TEST(BigintDifferentialTest, PythonReferenceCases) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/bigint/bigint_cases.tsv");
    ASSERT_FALSE(rows.empty()) << "missing tests/resource/vectors/bigint/bigint_cases.tsv";
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.data());
        run_case(row);
    }
    EXPECT_GT(rows.size(), 3000U);
}

TEST(BigintDifferentialTest, RandomRoundTripAgainstByteSerialization) {
    // Exercises from_bytes/to_bytes agreement on pseudo random values even if the
    // generated table above is unavailable in a stripped test checkout.
    uint64_t state = 0x9E3779B97F4A7C15ULL;
    for (size_t length = 0; length <= 2048; length += (length < 32 ? 1 : 97)) {
        byte_vector data(length, 0);
        for (size_t i = 0; i < length; ++i) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            data[i] = static_cast<byte_t>(state & 0xFFU);
        }
        for (const bool big_endian: {true, false}) {
            const bigint value = bigint::from_bytes(data.view(), big_endian);
            const byte_vector required = value.to_bytes(0, big_endian);
            const bigint restored = bigint::from_bytes(required.view(), big_endian);
            EXPECT_EQ(restored.compare(value), 0);
            EXPECT_LE(required.size(), data.size() == 0 ? 1U : data.size());
        }
    }
}

TEST(BigintDifferentialTest, ZeroAndOneBoundaries) {
    const bigint zero;
    const bigint one(1);
    EXPECT_TRUE(zero.is_zero());
    EXPECT_FALSE(zero.is_odd());
    EXPECT_EQ(zero.bit_length(), 0U);
    EXPECT_EQ(one.bit_length(), 1U);
    EXPECT_TRUE(one.is_odd());
    EXPECT_EQ(zero.compare(one), -1);
    EXPECT_EQ(one.compare(zero), 1);
    EXPECT_EQ(one.compare(one), 0);
    EXPECT_EQ(one.mod(bigint(1)).compare(zero), 0);
    EXPECT_EQ(one.mod(bigint(2)).compare(one), 0);
    EXPECT_EQ(one.mod_add(one, bigint(1)).compare(zero), 0);
    EXPECT_EQ(one.mod_mul(one, bigint(1)).compare(zero), 0);
    EXPECT_EQ(zero.mod_exp(bigint(0), bigint(7)).compare(one), 0);
    EXPECT_EQ(zero.mod_exp(bigint(5), bigint(7)).compare(zero), 0);
    EXPECT_EQ(bigint(2).mod_exp(bigint(0), bigint(1)).compare(zero), 0);
    EXPECT_EQ(zero.shl(1000).compare(zero), 0);
    EXPECT_EQ(zero.shr(1000).compare(zero), 0);
    EXPECT_EQ(one.shr(1).compare(zero), 0);
    EXPECT_EQ(one.shl(0).compare(one), 0);
    EXPECT_EQ(one.sub(one).compare(zero), 0);
    EXPECT_EQ(one.mul(zero).compare(zero), 0);
    EXPECT_EQ(one.mul(one).compare(one), 0);
    EXPECT_FALSE(one.mod_inverse(bigint(1)).has_value());
    EXPECT_FALSE(zero.mod_inverse(bigint(7)).has_value());
    EXPECT_EQ(one.mod_inverse(bigint(2)).value().compare(one), 0);
}

TEST(BigintDifferentialTest, ModulusOneIsZero) {
    const bigint values[] = {bigint(0), bigint(1), bigint(2), bigint(0xFFFFFFFFULL),
                             bigint::from_bytes(veccrypto::hex(string(512, 'f')).view())};
    for (const bigint& value: values) {
        EXPECT_EQ(value.mod(bigint(1)).compare(bigint(0)), 0);
        EXPECT_EQ(value.mod_add(value, bigint(1)).compare(bigint(0)), 0);
        EXPECT_EQ(value.mod_sub(value, bigint(1)).compare(bigint(0)), 0);
        EXPECT_EQ(value.mod_mul(value, bigint(1)).compare(bigint(0)), 0);
        EXPECT_EQ(value.mod_exp(bigint(0), bigint(1)).compare(bigint(0)), 0);
        EXPECT_THROW(static_cast<void>(value.mod_exp(bigint(0), bigint(0))), value_exception);
    }
}
