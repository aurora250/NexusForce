#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class ToFloat32Test : public ::testing::Test {};
class ToFloat64Test : public ::testing::Test {};
class ToDecimalTest : public ::testing::Test {};
class ToInt64Test : public ::testing::Test {};
class ToUint64Test : public ::testing::Test {};
class ToInt32Test : public ::testing::Test {};
class ToUint32Test : public ::testing::Test {};
class ToInt16Test : public ::testing::Test {};
class ToUint16Test : public ::testing::Test {};
class ToInt8Test : public ::testing::Test {};
class ToUint8Test : public ::testing::Test {};

TEST_F(ToFloat32Test, Zero) {
    EXPECT_FLOAT_EQ(to_float32("0"), 0.0f);
    EXPECT_FLOAT_EQ(to_float32("0.0"), 0.0f);
    EXPECT_FLOAT_EQ(to_float32(".0"), 0.0f);
    EXPECT_FLOAT_EQ(to_float32("0."), 0.0f);
}

TEST_F(ToFloat32Test, PositiveInteger) {
    EXPECT_FLOAT_EQ(to_float32("42"), 42.0f);
    EXPECT_FLOAT_EQ(to_float32("+42"), 42.0f);
    EXPECT_FLOAT_EQ(to_float32("  42"), 42.0f);
}

TEST_F(ToFloat32Test, NegativeInteger) {
    EXPECT_FLOAT_EQ(to_float32("-42"), -42.0f);
    EXPECT_FLOAT_EQ(to_float32("  -42"), -42.0f);
}

TEST_F(ToFloat32Test, Fractional) {
    EXPECT_FLOAT_EQ(to_float32("3.14"), 3.14f);
    EXPECT_FLOAT_EQ(to_float32("-3.14"), -3.14f);
    EXPECT_FLOAT_EQ(to_float32("0.5"), 0.5f);
    EXPECT_FLOAT_EQ(to_float32(".5"), 0.5f);
}

TEST_F(ToFloat32Test, ScientificNotation) {
    EXPECT_FLOAT_EQ(to_float32("1e5"), 1e5f);
    EXPECT_FLOAT_EQ(to_float32("1E5"), 1e5f);
    EXPECT_FLOAT_EQ(to_float32("1e+5"), 1e5f);
    EXPECT_FLOAT_EQ(to_float32("1e-5"), 1e-5f);
    EXPECT_FLOAT_EQ(to_float32("-1e5"), -1e5f);
    EXPECT_FLOAT_EQ(to_float32("1.5e2"), 150.0f);
    EXPECT_FLOAT_EQ(to_float32("1.5e-2"), 0.015f);
}

TEST_F(ToFloat32Test, Infinity) {
    EXPECT_TRUE(is_infinity(to_float32("inf")));
    EXPECT_TRUE(is_infinity(to_float32("INF")));
    EXPECT_TRUE(is_infinity(to_float32("infinity")));
    EXPECT_TRUE(is_infinity(to_float32("INFINITY")));
    EXPECT_TRUE(is_infinity(to_float32("+inf")));
    EXPECT_TRUE(is_infinity(to_float32("-inf")));
    EXPECT_GT(to_float32("inf"), 0.0f);
    EXPECT_LT(to_float32("-inf"), 0.0f);
}

TEST_F(ToFloat32Test, NaN) {
    EXPECT_TRUE(is_nan(to_float32("nan")));
    EXPECT_TRUE(is_nan(to_float32("NAN")));
    EXPECT_TRUE(is_nan(to_float32("nan()")));
    EXPECT_TRUE(is_nan(to_float32("nan(something)")));
    EXPECT_TRUE(is_nan(to_float32("NAN(123)")));
}

TEST_F(ToFloat32Test, LeadingSpaces) {
    EXPECT_FLOAT_EQ(to_float32("  123"), 123.0f);
    EXPECT_FLOAT_EQ(to_float32("\t\n 456"), 456.0f);
}

TEST_F(ToFloat32Test, TrailingCharacters) {
    size_t idx = 0;
    ignore = to_float32("123abc", &idx);
    EXPECT_EQ(idx, 3u);
    ignore = to_float32("3.14xyz", &idx);
    EXPECT_EQ(idx, 4u);
}

TEST_F(ToFloat32Test, EmptyString) { EXPECT_THROW(ignore = to_float32(""), typecast_exception); }

TEST_F(ToFloat32Test, InvalidString) { EXPECT_THROW(ignore = to_float32("abc"), typecast_exception); }

TEST_F(ToFloat32Test, OverflowToInfinity) {
    EXPECT_TRUE(is_infinity(to_float32("1e40")));
    EXPECT_TRUE(is_infinity(to_float32("-1e40")));
}

TEST_F(ToFloat32Test, UnderflowToZero) {
    EXPECT_FLOAT_EQ(to_float32("1e-50"), 0.0f);
    EXPECT_FLOAT_EQ(to_float32("-1e-50"), -0.0f);
}

TEST_F(ToFloat64Test, Zero) {
    EXPECT_DOUBLE_EQ(to_float64("0"), 0.0);
    EXPECT_DOUBLE_EQ(to_float64("0.0"), 0.0);
    EXPECT_DOUBLE_EQ(to_float64(".0"), 0.0);
    EXPECT_DOUBLE_EQ(to_float64("0."), 0.0);
}

TEST_F(ToFloat64Test, PositiveInteger) {
    EXPECT_DOUBLE_EQ(to_float64("42"), 42.0);
    EXPECT_DOUBLE_EQ(to_float64("+42"), 42.0);
}

TEST_F(ToFloat64Test, NegativeInteger) { EXPECT_DOUBLE_EQ(to_float64("-42"), -42.0); }

TEST_F(ToFloat64Test, Fractional) {
    EXPECT_DOUBLE_EQ(to_float64("3.141592653589793"), 3.141592653589793);
    EXPECT_DOUBLE_EQ(to_float64("-3.14"), -3.14);
}

TEST_F(ToFloat64Test, ScientificNotation) {
    EXPECT_DOUBLE_EQ(to_float64("1e10"), 1e10);
    EXPECT_DOUBLE_EQ(to_float64("1.5e-3"), 0.0015);
    EXPECT_DOUBLE_EQ(to_float64("-2.5e4"), -25000.0);
}

TEST_F(ToFloat64Test, Infinity) {
    EXPECT_TRUE(is_infinity(to_float64("inf")));
    EXPECT_TRUE(is_infinity(to_float64("-infinity")));
}

TEST_F(ToFloat64Test, NaN) {
    EXPECT_TRUE(is_nan(to_float64("nan")));
    EXPECT_TRUE(is_nan(to_float64("NAN(123)")));
}

TEST_F(ToFloat64Test, EmptyString) { EXPECT_THROW(ignore = to_float64(""), typecast_exception); }

TEST_F(ToFloat64Test, InvalidString) { EXPECT_THROW(ignore = to_float64("xyz"), typecast_exception); }

TEST_F(ToFloat64Test, OverflowToInfinity) { EXPECT_TRUE(is_infinity(to_float64("1e400"))); }

TEST_F(ToFloat64Test, UnderflowToZero) { EXPECT_DOUBLE_EQ(to_float64("1e-400"), 0.0); }

TEST_F(ToFloat64Test, CorrectlyRounded) {
    struct case_type {
        string_view text;
        uint64_t bits;
    };

    static const case_type cases[] = {
            {"52.285", 0x404A247AE147AE14ULL},
            {"0.1", 0x3FB999999999999AULL},
            {"1e22", 0x4480F0CF064DD592ULL},
            {"1e23", 0x44B52D02C7E14AF6ULL},
            {"1.5e300", 0x7E41EB2D66005835ULL},
            {"2.2250738585072011e-308", 0x000FFFFFFFFFFFFFULL},
            {"2.2250738585072014e-308", 0x0010000000000000ULL},
            {"2.4703282292062327e-324", 0x0000000000000000ULL},
            {"2.4703282292062328e-324", 0x0000000000000001ULL},
            {"4.9406564584124654e-324", 0x0000000000000001ULL},
            {"1.7976931348623157e308", 0x7FEFFFFFFFFFFFFFULL},
            {"1.7976931348623158e308", 0x7FEFFFFFFFFFFFFFULL},
            {"1.7976931348623159e308", 0x7FF0000000000000ULL},
            {"1.0000000000000000000000000000000000001", 0x3FF0000000000000ULL},
            {"12345678901234567890123456789", 0x45C3F20D99235F65ULL},
            {"0.0000000000000000000000000000000000000001", 0x37A16C262777579CULL},
    };
    for (const case_type& item: cases) {
        const double value = to_float64(item.text);
        uint64_t bits = 0;
        memory_copy(&bits, &value, sizeof(bits));
        EXPECT_EQ(bits, item.bits) << item.text.data();
    }
}

TEST_F(ToFloat64Test, NegativeIsSymmetric) {
    EXPECT_EQ(to_float64("-52.285"), -to_float64("52.285"));
    EXPECT_EQ(to_float64("-1e-320"), -to_float64("1e-320"));
    EXPECT_TRUE(is_infinity(to_float64("-1e400")));
}

TEST_F(ToFloat64Test, RoundTripsShortestRepr) {
    const double values[] = {
            1e30,      1e-30,  1.7976931348623157e308, 2.2250738585072014e-308, 4.9406564584124654e-324, 0.1, 52.285,
            1.0 / 3.0, 1e-320, 9007199254740992.0};
    for (const double value: values) {
        string text;
        inner::append_float_shortest(text, value);
        EXPECT_EQ(to_float64(string_view(text.data(), text.size())), value) << text.data();
    }
}

TEST_F(ToDecimalTest, BasicConversion) {
    EXPECT_EQ(to_decimal("0"), decimal_t(0));
    EXPECT_EQ(to_decimal("123"), decimal_t(123));
    EXPECT_EQ(to_decimal("-456"), decimal_t(-456));
}

TEST_F(ToDecimalTest, Fractional) {
    EXPECT_TRUE(absolute(to_decimal("3.14") - decimal_t(3.14)) < constants::loose_tolerance);
    EXPECT_TRUE(absolute(to_decimal("-0.5") - decimal_t(-0.5)) < constants::loose_tolerance);
}

TEST_F(ToDecimalTest, ScientificNotation) {
    EXPECT_EQ(to_decimal("1e3"), decimal_t(1000));
    EXPECT_EQ(to_decimal("1.5e2"), decimal_t(150));
}

TEST_F(ToDecimalTest, EmptyString) { EXPECT_THROW(ignore = to_decimal(""), typecast_exception); }

TEST_F(ToDecimalTest, InvalidString) { EXPECT_THROW(ignore = to_decimal("abc"), typecast_exception); }

TEST_F(ToInt64Test, PositiveDecimal) {
    EXPECT_EQ(to_int64("0"), 0);
    EXPECT_EQ(to_int64("42"), 42);
    EXPECT_EQ(to_int64("+42"), 42);
    EXPECT_EQ(to_int64("9223372036854775807"), 9223372036854775807LL);
}

TEST_F(ToInt64Test, NegativeDecimal) {
    EXPECT_EQ(to_int64("-1"), -1);
    EXPECT_EQ(to_int64("-42"), -42);
    EXPECT_EQ(to_int64("-9223372036854775808"), (-9223372036854775807LL - 1));
}

TEST_F(ToInt64Test, LeadingSpaces) {
    EXPECT_EQ(to_int64("  123"), 123);
    EXPECT_EQ(to_int64("  -456"), -456);
}

TEST_F(ToInt64Test, TrailingCharacters) {
    size_t idx = 0;
    ignore = to_int64("789xyz", &idx);
    EXPECT_EQ(idx, 3u);
}

TEST_F(ToInt64Test, Hexadecimal) {
    EXPECT_EQ(to_int64("0xA", nullptr, 0), 10);
    EXPECT_EQ(to_int64("0XFF", nullptr, 0), 255);
    EXPECT_EQ(to_int64("FF", nullptr, 16), 255);
    EXPECT_EQ(to_int64("-0x10", nullptr, 0), -16);
}

TEST_F(ToInt64Test, Octal) {
    EXPECT_EQ(to_int64("010", nullptr, 0), 8);
    EXPECT_EQ(to_int64("777", nullptr, 8), 511);
}

TEST_F(ToInt64Test, Binary) {
    EXPECT_EQ(to_int64("1010", nullptr, 2), 10);
    EXPECT_EQ(to_int64("11111111", nullptr, 2), 255);
}

TEST_F(ToInt64Test, Base36) {
    EXPECT_EQ(to_int64("Z", nullptr, 36), 35);
    EXPECT_EQ(to_int64("10", nullptr, 36), 36);
}

TEST_F(ToInt64Test, OverflowToMax) {
    EXPECT_EQ(to_int64("9223372036854775808"), 9223372036854775807LL);
    EXPECT_EQ(to_int64("9999999999999999999"), 9223372036854775807LL);
}

TEST_F(ToInt64Test, OverflowToMin) {
    EXPECT_EQ(to_int64("-9223372036854775809"), (-9223372036854775807LL - 1));
    EXPECT_EQ(to_int64("-9999999999999999999"), (-9223372036854775807LL - 1));
}

TEST_F(ToInt64Test, EmptyString) { EXPECT_THROW(ignore = to_int64(""), typecast_exception); }

TEST_F(ToInt64Test, InvalidString) { EXPECT_THROW(ignore = to_int64("abc"), typecast_exception); }

TEST_F(ToInt64Test, InvalidBase) {
    EXPECT_THROW(ignore = to_int64("123", nullptr, 1), typecast_exception);
    EXPECT_THROW(ignore = to_int64("123", nullptr, 37), typecast_exception);
}

TEST_F(ToInt64Test, Base0AutoDetect) {
    EXPECT_EQ(to_int64("123", nullptr, 0), 123);
    EXPECT_EQ(to_int64("0x1A", nullptr, 0), 26);
    EXPECT_EQ(to_int64("077", nullptr, 0), 63);
}

TEST_F(ToUint64Test, PositiveDecimal) {
    EXPECT_EQ(to_uint64("0"), 0u);
    EXPECT_EQ(to_uint64("42"), 42u);
    EXPECT_EQ(to_uint64("+42"), 42u);
    EXPECT_EQ(to_uint64("18446744073709551615"), 18446744073709551615ULL);
}

TEST_F(ToUint64Test, NegativeHandling) {
    EXPECT_EQ(to_uint64("-1"), 18446744073709551615ULL);
    EXPECT_EQ(to_uint64("-2"), 18446744073709551614ULL);
}

TEST_F(ToUint64Test, Hexadecimal) {
    EXPECT_EQ(to_uint64("0xFF", nullptr, 0), 255u);
    EXPECT_EQ(to_uint64("FF", nullptr, 16), 255u);
    EXPECT_EQ(to_uint64("-0x1", nullptr, 0), 18446744073709551615ULL);
}

TEST_F(ToUint64Test, Overflow) {
    EXPECT_EQ(to_uint64("18446744073709551616"), 18446744073709551615ULL);
    EXPECT_EQ(to_uint64("99999999999999999999"), 18446744073709551615ULL);
}

TEST_F(ToUint64Test, EmptyString) { EXPECT_THROW(ignore = to_uint64(""), typecast_exception); }

TEST_F(ToUint64Test, InvalidString) { EXPECT_THROW(ignore = to_uint64("xyz"), typecast_exception); }

TEST_F(ToUint64Test, LeadingSpaces) { EXPECT_EQ(to_uint64("  999"), 999u); }

TEST_F(ToInt32Test, PositiveRange) {
    EXPECT_EQ(to_int32("0"), 0);
    EXPECT_EQ(to_int32("42"), 42);
    EXPECT_EQ(to_int32("2147483647"), 2147483647);
}

TEST_F(ToInt32Test, NegativeRange) {
    EXPECT_EQ(to_int32("-1"), -1);
    EXPECT_EQ(to_int32("-2147483648"), -2147483648);
}

TEST_F(ToInt32Test, Hexadecimal) {
    EXPECT_EQ(to_int32("0x7FFFFFFF", nullptr, 0), 2147483647);
    EXPECT_EQ(to_int32("-0x80000000", nullptr, 0), -2147483648);
}

TEST_F(ToInt32Test, OverflowToMax) {
    EXPECT_EQ(to_int32("2147483648"), 2147483647);
    EXPECT_EQ(to_int32("9999999999"), 2147483647);
}

TEST_F(ToInt32Test, OverflowToMin) {
    EXPECT_EQ(to_int32("-2147483649"), -2147483648);
    EXPECT_EQ(to_int32("-9999999999"), -2147483648);
}

TEST_F(ToInt32Test, EmptyString) { EXPECT_THROW(ignore = to_int32(""), typecast_exception); }

TEST_F(ToInt32Test, InvalidString) { EXPECT_THROW(ignore = to_int32("abc"), typecast_exception); }

TEST_F(ToUint32Test, PositiveRange) {
    EXPECT_EQ(to_uint32("0"), 0u);
    EXPECT_EQ(to_uint32("42"), 42u);
    EXPECT_EQ(to_uint32("4294967295"), 4294967295u);
}

TEST_F(ToUint32Test, NegativeHandling) { EXPECT_EQ(to_uint32("-1"), 4294967295u); }

TEST_F(ToUint32Test, Hexadecimal) { EXPECT_EQ(to_uint32("0xFFFFFFFF", nullptr, 0), 4294967295u); }

TEST_F(ToUint32Test, Overflow) { EXPECT_EQ(to_uint32("4294967296"), 4294967295u); }

TEST_F(ToUint32Test, EmptyString) { EXPECT_THROW(ignore = to_uint32(""), typecast_exception); }

TEST_F(ToUint32Test, InvalidString) { EXPECT_THROW(ignore = to_uint32("abc"), typecast_exception); }

TEST_F(ToInt16Test, ValidRange) {
    EXPECT_EQ(to_int16("0"), 0);
    EXPECT_EQ(to_int16("32767"), 32767);
    EXPECT_EQ(to_int16("-32768"), -32768);
}

TEST_F(ToInt16Test, Overflow) {
    EXPECT_THROW(ignore = to_int16("32768"), typecast_exception);
    EXPECT_THROW(ignore = to_int16("-32769"), typecast_exception);
}

TEST_F(ToInt16Test, EmptyString) { EXPECT_THROW(ignore = to_int16(""), typecast_exception); }

TEST_F(ToInt16Test, InvalidString) { EXPECT_THROW(ignore = to_int16("xyz"), typecast_exception); }

TEST_F(ToUint16Test, ValidRange) {
    EXPECT_EQ(to_uint16("0"), 0u);
    EXPECT_EQ(to_uint16("65535"), 65535u);
}

TEST_F(ToUint16Test, Overflow) { EXPECT_THROW(ignore = to_uint16("65536"), typecast_exception); }

TEST_F(ToUint16Test, NegativeOverflow) { EXPECT_THROW(ignore = to_uint16("-1"), typecast_exception); }

TEST_F(ToUint16Test, EmptyString) { EXPECT_THROW(ignore = to_uint16(""), typecast_exception); }

TEST_F(ToUint16Test, InvalidString) { EXPECT_THROW(ignore = to_uint16("abc"), typecast_exception); }

TEST_F(ToInt8Test, ValidRange) {
    EXPECT_EQ(to_int8("0"), 0);
    EXPECT_EQ(to_int8("127"), 127);
    EXPECT_EQ(to_int8("-128"), -128);
}

TEST_F(ToInt8Test, Overflow) {
    EXPECT_THROW(ignore = to_int8("128"), typecast_exception);
    EXPECT_THROW(ignore = to_int8("-129"), typecast_exception);
}

TEST_F(ToInt8Test, EmptyString) { EXPECT_THROW(ignore = to_int8(""), typecast_exception); }

TEST_F(ToInt8Test, InvalidString) { EXPECT_THROW(ignore = to_int8("abc"), typecast_exception); }

TEST_F(ToUint8Test, ValidRange) {
    EXPECT_EQ(to_uint8("0"), 0u);
    EXPECT_EQ(to_uint8("255"), 255u);
}

TEST_F(ToUint8Test, Overflow) { EXPECT_THROW(ignore = to_uint8("256"), typecast_exception); }

TEST_F(ToUint8Test, NegativeOverflow) { EXPECT_THROW(ignore = to_uint8("-1"), typecast_exception); }

TEST_F(ToUint8Test, EmptyString) { EXPECT_THROW(ignore = to_uint8(""), typecast_exception); }

TEST_F(ToUint8Test, InvalidString) { EXPECT_THROW(ignore = to_uint8("abc"), typecast_exception); }

TEST_F(ToFloat64Test, ExactParserRejectsMalformedLiterals) {
    const char* invalid[] = {"",   "+",   "-",   ".",    "1.",   "1e",  "1e+", "1e-",  "12x",   " 1",
                             "1 ", "--1", "+-2", "1..2", "1e2x", "abc", ".5",  "1e2.", "1e+2.5"};
    for (const char* text: invalid) {
        double value = 123.5;
        EXPECT_FALSE(inner::parse_double_exact(string_view(text), value)) << text;
        EXPECT_DOUBLE_EQ(value, 123.5) << text;
    }
}

TEST_F(ToFloat64Test, ExactParserHandlesLongAndBoundaryLiterals) {
    struct item {
        string_view text;
        uint64_t bits;
    };
    const item cases[] = {
            {"+0", 0ULL},
            {"-0.0", 0x8000000000000000ULL},
            {"000000000000000000000001.5", 0x3FF8000000000000ULL},
            {"0.12345678901234567890123456789", 0x3FBF9ADD3746F65FULL},
            {"123456789012345678901234567890", 0x45F8EE90FF6C373EULL},
            {"1.00000000000000011102230246251565404236316680908203125", 0x3FF0000000000000ULL},
            {"1.000000000000000111022302462515654042363166809082031251", 0x3FF0000000000001ULL},
            {"0.500000000000000055511151231257827021181583404541015625", 0x3FE0000000000000ULL},
            {"0.500000000000000055511151231257827021181583404541015626", 0x3FE0000000000001ULL},
            {"1e999999999999999", 0x7FF0000000000000ULL},
            {"1e-999999999999999", 0ULL},
    };
    for (const item& entry: cases) {
        double value = 0.0;
        ASSERT_TRUE(inner::parse_double_exact(entry.text, value)) << entry.text.data();
        uint64_t bits = 0;
        memory_copy(&bits, &value, sizeof(bits));
        EXPECT_EQ(bits, entry.bits) << entry.text.data();
    }

    const string long_inf = "1" + string(400, '0');
    double value = 0.0;
    ASSERT_TRUE(inner::parse_double_exact(long_inf.view(), value));
    uint64_t bits = 0;
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x7FF0000000000000ULL);

    const string long_zero = "0." + string(400, '0') + "1";
    ASSERT_TRUE(inner::parse_double_exact(long_zero.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0ULL);

    const string ones = "1." + string(410, '1');
    ASSERT_TRUE(inner::parse_double_exact(ones.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FF1C71C71C71C72ULL);

    const string fraction = "0." + string(410, '1');
    ASSERT_TRUE(inner::parse_double_exact(fraction.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FBC71C71C71C71CULL);

    const string halfway = "1.00000000000000011102230246251565404236316680908203125";
    const string padded = halfway + string(360, '0');
    ASSERT_TRUE(inner::parse_double_exact(padded.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FF0000000000000ULL);

    const string padded_up = padded + "1";
    ASSERT_TRUE(inner::parse_double_exact(padded_up.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FF0000000000001ULL);

    const string below = halfway.substr(0, halfway.size() - 1) + "4" + string(360, '0');
    ASSERT_TRUE(inner::parse_double_exact(below.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FF0000000000000ULL);

    const string above = halfway.substr(0, halfway.size() - 1) + "6" + string(360, '0');
    ASSERT_TRUE(inner::parse_double_exact(above.view(), value));
    memory_copy(&bits, &value, sizeof(bits));
    EXPECT_EQ(bits, 0x3FF0000000000001ULL);
}

TEST_F(ToFloat64Test, MalformedExponentStopsBeforeMarker) {
    size_t index = 0;
    EXPECT_DOUBLE_EQ(to_float64("1e", &index), 1.0);
    EXPECT_EQ(index, 1u);
    EXPECT_DOUBLE_EQ(to_float64("1e+", &index), 1.0);
    EXPECT_EQ(index, 1u);
    EXPECT_DOUBLE_EQ(to_float64("1e-", &index), 1.0);
    EXPECT_EQ(index, 1u);
    EXPECT_DOUBLE_EQ(to_float64("1e+2x", &index), 100.0);
    EXPECT_EQ(index, 4u);
    const string huge = "1" + string(400, '0');
    const string tiny = "0." + string(400, '0') + "1";
    EXPECT_TRUE(is_infinity(to_float64(huge.view())));
    EXPECT_DOUBLE_EQ(to_float64(tiny.view()), 0.0);
}
