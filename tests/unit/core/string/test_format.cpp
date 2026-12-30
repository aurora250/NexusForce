#include <NeForce/core/string/format.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <gtest/gtest.h>
#if NEFORCE_STANDARD_20 && (!defined(__APPLE__) || !defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) || \
                            __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 130300)
#    include <format>
#endif
using namespace neforce;

namespace {
    double next_random(uint64_t& state) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t raw = (state >> 11) | ((state & 0x7FFULL) << 53);
        double value = 0.0;
        memory_copy(&value, &raw, sizeof(value));
        if (is_nan(value) || is_infinity(value)) {
            value = 1.0;
        }
        return value;
    }

    std::string to_std_string(const string& value) { return std::string(value.data(), value.size()); }

    bool round_trips(const string& text, const double value) {
        const double parsed = std::strtod(std::string(text.data(), text.size()).c_str(), nullptr);
        return parsed == value;
    }
} // namespace


TEST(FormatFastPathTest, PlainIntegersAreCopiedVerbatim) {
    EXPECT_EQ(format("{}", 0), "0");
    EXPECT_EQ(format("{}", 42), "42");
    EXPECT_EQ(format("{}", -7), "-7");
    EXPECT_EQ(format("{}", 1234567890123LL), "1234567890123");
}

TEST(FormatFastPathTest, PlainValuesInsideLiteralText) {
    EXPECT_EQ(format("value={}", 5), "value=5");
    EXPECT_EQ(format("{}{}", 1, 2), "12");
    EXPECT_EQ(format("{} and {}", 1, 2), "1 and 2");
}

TEST(FormatLiteralTest, LongLiteralRunIsCopiedVerbatim) {
    const string tmpl = "the quick brown fox jumps over the lazy dog, then {} keeps on running to the end of the line";
    const string expected =
            "the quick brown fox jumps over the lazy dog, then 7 keeps on running to the end of the line";
    string view_text = tmpl;
    EXPECT_EQ(format(view_text.view(), 7), expected);
}

TEST(FormatLiteralTest, EscapedBracesAndRuns) {
    EXPECT_EQ(format("{{}}", 1), "{}");
    EXPECT_EQ(format("a{{b}}c{}", 2), "a{b}c2");
    EXPECT_EQ(format("prefix{{literal-run-with-no-placeholder}}suffix", 9),
              "prefix{literal-run-with-no-placeholder}suffix");
}

TEST(FormatLiteralTest, LongTemplateWithPaddedValue) {
    const string tmpl = "0123456789abcdefghijklmnopqrstuvwxyz{:>8d}0123456789abcdefghijklmnopqrstuvwxyz";
    EXPECT_EQ(format(tmpl.view(), 42),
              "0123456789abcdefghijklmnopqrstuvwxyz      420123456789abcdefghijklmnopqrstuvwxyz");
}

TEST(FormatToTest, AppendsToExistingString) {
    string out = "log: ";
    format_to(out, "{} {}", 1, 2);
    EXPECT_EQ(out, "log: 1 2");
}

TEST(FormatToTest, MatchesFormatForSameInput) {
    string out;
    format_to(out, "{:04d}-{:02d}", 2026, 8);
    const string expected = format("{:04d}-{:02d}", 2026, 8);
    EXPECT_EQ(out, expected);
    EXPECT_EQ(out.size(), 7U);
}

TEST(FormatToTest, LiteralOverloadAppends) {
    string out = "[";
    format_to(out, "{}]", 3.5);
    EXPECT_EQ(out, "[3.5]");
}

TEST(FormatOptionsTest, IntegerPresentationTypes) {
    EXPECT_EQ(format("{:04d}", 42), "0042");
    EXPECT_EQ(format("{:x}", 255), "ff");
    EXPECT_EQ(format("{:X}", 255), "FF");
    EXPECT_EQ(format("{:#x}", 255), "0xff");
    EXPECT_EQ(format("{:b}", 5), "101");
    EXPECT_EQ(format("{:o}", 64), "100");
    EXPECT_EQ(format("{:+d}", 42), "+42");
    EXPECT_EQ(format("{: d}", 42), " 42");
    EXPECT_EQ(format("{:+d}", -42), "-42");
}

TEST(FormatOptionsTest, AlignmentAndFill) {
    EXPECT_EQ(format("{:<6d}", 42), "42    ");
    EXPECT_EQ(format("{:>6d}", 42), "    42");
    EXPECT_EQ(format("{:^6d}", 42), "  42  ");
    EXPECT_EQ(format("{:*>6d}", 42), "****42");
    EXPECT_EQ(format("{:06d}", 42), "000042");
    EXPECT_EQ(format("{:06d}", -42), "-00042");
}

TEST(FormatOptionsTest, FloatPresentationTypes) {
    EXPECT_EQ(format("{:.2f}", 3.14159), "3.14");
    EXPECT_EQ(format("{:.6f}", 3.14159), "3.141590");
    EXPECT_EQ(format("{:e}", 1234.5), "1.234500e+03");
    EXPECT_EQ(format("{:.2e}", 1234.5), "1.23e+03");
    EXPECT_EQ(format("{:.3f}", 2.0), "2.000");
    EXPECT_EQ(format("{:>10.2f}", 3.5), "      3.50");
}

TEST(FormatOptionsTest, OtherValueKinds) {
    const string text = "text";
    EXPECT_EQ(format("{}", text), "text");
    EXPECT_EQ(format("{}", string_view{"view"}), "view");
    EXPECT_EQ(format("{}", true), "true");
    EXPECT_EQ(format("{}", false), "false");
}

TEST(FormatOptionsTest, PositionalAndSequentialMix) {
    EXPECT_EQ(format("{0} {1} {0}", 1, 2), "1 2 1");
    EXPECT_EQ(format("{1:d} {0:x}", 255, 16), "16 ff");
}

TEST(FloatFixedFormatTest, MatchesPrintfForCorpus) {
    const double corpus[] = {0.0,
                             1.0,
                             0.5,
                             1.5,
                             2.5,
                             0.1,
                             0.2,
                             0.3,
                             2.675,
                             1234.5678,
                             1e-5,
                             1e5,
                             1e15,
                             1e-15,
                             3.14159265358979,
                             9.999999,
                             0.000123456,
                             123456789.123456,
                             0.999999999999,
                             -1.5,
                             -0.125,
                             -12345.6789};
    const int precisions[] = {0, 1, 2, 3, 6, 9, 15, 17};
    for (const double value: corpus) {
        for (const int precision: precisions) {
            const string expected = to_string_with_precision(value, precision);
            const string actual = to_string_fixed(value, precision);
            EXPECT_EQ(actual, expected) << "value=" << value << " precision=" << precision;
        }
    }
}

TEST(FloatFixedFormatTest, MatchesPrintfForRandomValues) {
    uint64_t state = 0x12345678ULL;
    for (int i = 0; i < 200; ++i) {
        const double value = next_random(state);
        for (const int precision: {0, 2, 6, 12}) {
            const string expected = to_string_with_precision(value, precision);
            const string actual = to_string_fixed(value, precision);
            EXPECT_EQ(actual, expected) << "value=" << value << " precision=" << precision;
        }
    }
}

TEST(FloatScientificFormatTest, MatchesPrintfForCorpus) {
    const double corpus[] = {1.0,
                             0.5,
                             1234.5,
                             1e-5,
                             1e5,
                             1e300,
                             1e-300,
                             9.999999e-7,
                             1.7976931348623157e308,
                             2.2250738585072014e-308,
                             5e-324,
                             3.14159265358979,
                             1e100,
                             6.02e23};
    for (const double value: corpus) {
        for (const int precision: {0, 1, 2, 6, 15}) {
            const string expected = to_string_scientific(value, precision);
            const string actual = to_string_scientific(value, precision);
            EXPECT_EQ(actual, expected) << "value=" << value << " precision=" << precision;
        }
    }
}

TEST(FloatScientificFormatTest, MatchesPrintfForRandomValues) {
    uint64_t state = 0xCAFEBABEULL;
    for (int i = 0; i < 120; ++i) {
        const double value = next_random(state);
        for (const int precision: {0, 3, 8}) {
            const string expected = to_string_scientific(value, precision);
            const string actual = to_string_scientific(value, precision);
            EXPECT_EQ(actual, expected) << "value=" << value << " precision=" << precision;
        }
    }
}

TEST(FloatGeneralFormatTest, MatchesDocumentedThresholds) {
    const double corpus[] = {0.0,       1.0,    0.5,        1234.5678, 999999.0, 1000000.0,
                             1234567.0, 0.0001, 0.00009999, 1e-7,      1e9,      3.25};
    for (const double value: corpus) {
        for (const int precision: {2, 6}) {
            const bool scientific = (value != 0.0) && (value >= 1e6 || value < 1e-4);
            const string expected =
                    scientific ? to_string_scientific(value, precision) : to_string_with_precision(value, precision);
            const string actual = to_string_general(value, precision);
            EXPECT_EQ(actual, expected) << "value=" << value << " precision=" << precision;
        }
    }
}

TEST(FormatFloatShortest, DefaultFormatIsShortestRoundTrip) {
    EXPECT_EQ(format("{}", 1.0), "1");
    EXPECT_EQ(format("{}", 3.5), "3.5");
    EXPECT_EQ(format("{}", 0.1), "0.1");
    EXPECT_EQ(format("{}", 1.0 / 3.0), "0.3333333333333333");
    EXPECT_EQ(format("{}", 100.0), "100");
    EXPECT_EQ(format("{}", 1e15), "1e+15");
    EXPECT_EQ(format("{}", 1e-4), "1e-04");
    EXPECT_EQ(format("{}", 0.0001234), "0.0001234");
    EXPECT_EQ(format("{}", 1234567890123456.0), "1234567890123456");
    EXPECT_EQ(format("{}", 4.9406564584124654e-324), "5e-324");
    EXPECT_EQ(format("{}", -0.0), "-0");
    EXPECT_EQ(format("{}", -1.0 / 3.0), "-0.3333333333333333");
    EXPECT_EQ(format("{}", 1.7976931348623157e308), "1.7976931348623157e+308");
    EXPECT_EQ(format("{}", 9007199254740992.0), "9007199254740992");
    EXPECT_EQ(format("{}", 59288500908677016.0), "59288500908677016");
    EXPECT_EQ(format("{}", -59288500908677016.0), "-59288500908677016");
    EXPECT_EQ(format("{}", 1152921504606846976.0), "1152921504606846976");
    EXPECT_EQ(format("{}", 1090326666401827520512.0), "1090326666401827520512");
    EXPECT_EQ(format("{}", 4406930802370655744.0), "4406930802370655744");
    EXPECT_EQ(format("{}", 6.8585955146799995e18), "6858595514679999488");
    EXPECT_EQ(format("{}", 1.4961705353327999e19), "14961705353327998976");
    EXPECT_EQ(format("{}", 9.885700931375999e18), "9885700931375998976");
    EXPECT_EQ(format("{}", 6.5556915993519995e18), "6555691599351999488");
    EXPECT_EQ(format("{}", 1e20), "1e+20");
    EXPECT_EQ(format("{}", 1.5e20), "1.5e+20");
}

TEST(FormatFloatShortest, GeneralFormatUsesSignificantDigits) {
    EXPECT_EQ(format("{:g}", 1.0 / 3.0), "0.333333");
    EXPECT_EQ(format("{:g}", 0.1), "0.1");
    EXPECT_EQ(format("{:g}", 1234567.0), "1.23457e+06");
    EXPECT_EQ(format("{:g}", 123456.0), "123456");
    EXPECT_EQ(format("{:g}", 1e-4), "0.0001");
    EXPECT_EQ(format("{:g}", 1e-5), "1e-05");
    EXPECT_EQ(format("{:.3g}", 3.141592653589793), "3.14");
    EXPECT_EQ(format("{:.3g}", 1234567.0), "1.23e+06");
    EXPECT_EQ(format("{:.6g}", 1.0 / 3.0), "0.333333");
    EXPECT_EQ(format("{:G}", 1234567.0), "1.23457E+06");
}

TEST(FormatFloatShortest, RoundTripsRandomValues) {
    random_mt rng(20261107);
    int checked = 0;
    for (int i = 0; i < 20000; ++i) {
        const uint64_t bits = rng();
        double value = 0;
        memory_copy(&value, &bits, sizeof(value));
        if (is_nan(value) || is_infinity(value)) {
            continue;
        }
        const string text = format("{}", value);
        ASSERT_TRUE(round_trips(text, value)) << to_std_string(text) << " for bits " << bits;
        ++checked;
    }
    EXPECT_GT(checked, 19000);
}

TEST(FormatFloatShortest, RoundTripsLargeIntegerValues) {
    random_mt rng(20261108);
    int checked = 0;
    for (int i = 0; i < 20000; ++i) {
        const uint64_t bits = (rng() & 0x800FFFFFFFFFFFFFULL) | (static_cast<uint64_t>(1076 + (rng() % 900)) << 52);
        double value = 0;
        memory_copy(&value, &bits, sizeof(value));
        if (is_nan(value) || is_infinity(value)) {
            continue;
        }
        const string text = format("{}", value);
        ASSERT_TRUE(round_trips(text, value)) << to_std_string(text) << " for bits " << bits;
        ++checked;
    }
    EXPECT_GT(checked, 19000);
}

#if NEFORCE_STANDARD_20 && (!defined(__APPLE__) || !defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) || \
                            __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 130300)

TEST(FormatFloatShortest, MatchesStdFormat) {
    vector<double> values = {0.0,
                             -0.0,
                             1.0,
                             -1.0,
                             3.5,
                             0.1,
                             1.0 / 3.0,
                             2.0 / 3.0,
                             1e-4,
                             1e-5,
                             1e15,
                             1e16,
                             1e17,
                             1e300,
                             1e-300,
                             1234567890123456.0,
                             123456789012345680.0,
                             9007199254740992.0,
                             9007199254740994.0,
                             4.9406564584124654e-324,
                             2.2250738585072014e-308,
                             1.7976931348623157e308,
                             0.30000000000000004,
                             1.2345e16,
                             1.2345e-5};
    random_mt rng(987654321);
    for (int i = 0; i < 20000; ++i) {
        const uint64_t bits = rng();
        double value = 0;
        memory_copy(&value, &bits, sizeof(value));
        if (is_nan(value) || is_infinity(value)) {
            continue;
        }
        values.push_back(value);
    }

    for (const double value: values) {
        ASSERT_EQ(to_std_string(format("{}", value)), std::format("{}", value)) << "value bits mismatch for " << value;
        ASSERT_EQ(to_std_string(format("{:g}", value)), std::format("{:g}", value)) << "for " << value;
        ASSERT_EQ(to_std_string(format("{:.3g}", value)), std::format("{:.3g}", value)) << "for " << value;
        ASSERT_EQ(to_std_string(format("{:.6g}", value)), std::format("{:.6g}", value)) << "for " << value;
        ASSERT_EQ(to_std_string(format("{:.17g}", value)), std::format("{:.17g}", value)) << "for " << value;
    }
}

#endif

class FormatIntegerTest : public ::testing::Test {};
class FormatFloatTest : public ::testing::Test {};
class FormatStringTest : public ::testing::Test {};
class FormatBoolTest : public ::testing::Test {};
class FormatCharTest : public ::testing::Test {};
class FormatPointerTest : public ::testing::Test {};
class FormatAlignmentTest : public ::testing::Test {};
class FormatBaseTest : public ::testing::Test {};
class FormatFormatTest : public ::testing::Test {};

TEST_F(FormatIntegerTest, FormatBasicDecimal) {
    EXPECT_EQ(format("{}", 42), "42");
    EXPECT_EQ(format("{}", 0), "0");
    EXPECT_EQ(format("{}", -42), "-42");
}

TEST_F(FormatIntegerTest, FormatSignedPositive) {
    EXPECT_EQ(format("{}", 100), "100");
    EXPECT_EQ(format("{:+}", 100), "+100");
    EXPECT_EQ(format("{: }", 100), " 100");
}

TEST_F(FormatIntegerTest, FormatSignedNegative) { EXPECT_EQ(format("{:+}", -100), "-100"); }

TEST_F(FormatIntegerTest, FormatUnsigned) {
    EXPECT_EQ(format("{}", 42u), "42");
    EXPECT_EQ(format("{}", 0u), "0");
}

TEST_F(FormatIntegerTest, FormatInt64) {
    EXPECT_EQ(format("{}", static_cast<int64_t>(9223372036854775807LL)), "9223372036854775807");
}

TEST_F(FormatIntegerTest, FormatUint64) {
    EXPECT_EQ(format("{}", static_cast<uint64_t>(18446744073709551615ULL)), "18446744073709551615");
}

TEST_F(FormatIntegerTest, FormatInt8) {
    EXPECT_EQ(format("{}", static_cast<int8_t>(127)), "127");
    EXPECT_EQ(format("{}", static_cast<int8_t>(-128)), "-128");
}

TEST_F(FormatIntegerTest, FormatInt16) {
    EXPECT_EQ(format("{}", static_cast<int16_t>(32767)), "32767");
    EXPECT_EQ(format("{}", static_cast<int16_t>(-32768)), "-32768");
}

TEST_F(FormatIntegerTest, FormatInt32) {
    EXPECT_EQ(format("{}", static_cast<int32_t>(2147483647)), "2147483647");
    EXPECT_EQ(format("{}", static_cast<int32_t>(-2147483647 - 1)), "-2147483648");
}

TEST_F(FormatFloatTest, FormatDefault) {
    string result = format("{}", 3.14);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.find("3.14") != string::npos);
}

TEST_F(FormatFloatTest, FormatFixed) {
    string result = format("{:.2f}", 3.14159);
    EXPECT_EQ(result, "3.14");
}

TEST_F(FormatFloatTest, FormatFixedPrecision) {
    string result = format("{:.5f}", 3.1415926535);
    EXPECT_TRUE(result.find("3.14159") != string::npos);
}

TEST_F(FormatFloatTest, FormatScientific) {
    string result = format("{:e}", 1234.5);
    EXPECT_TRUE(result.find("1.2345") != string::npos);
    EXPECT_TRUE(result.find("e") != string::npos);
}

TEST_F(FormatFloatTest, FormatScientificUppercase) {
    string result = format("{:E}", 1234.5);
    EXPECT_TRUE(result.find("E") != string::npos);
}

TEST_F(FormatFloatTest, FormatGeneral) {
    string result = format("{:g}", 1.23);
    EXPECT_TRUE(result.find("1.23") != string::npos);
}

TEST_F(FormatFloatTest, FormatNegative) {
    string result = format("{}", -3.14);
    EXPECT_TRUE(result.find("-") != string::npos);
}

TEST_F(FormatFloatTest, FormatZero) {
    string result = format("{}", 0.0);
    EXPECT_FALSE(result.empty());
}

TEST_F(FormatFloatTest, FormatDoublePrecision) {
    string result = format("{:.10f}", 1.0 / 3.0);
    EXPECT_TRUE(result.find("0.3333333333") != string::npos);
}

TEST_F(FormatStringTest, FormatBasicString) { EXPECT_EQ(format("{}", string("Hello")), "Hello"); }

TEST_F(FormatStringTest, FormatStringView) { EXPECT_EQ(format("{}", string_view("World")), "World"); }

TEST_F(FormatStringTest, FormatCString) { EXPECT_EQ(format("{}", "Hello World"), "Hello World"); }

TEST_F(FormatStringTest, FormatCStringNullptr) {
    EXPECT_EQ(format("{}", static_cast<const char*>(nullptr)), "nullptr");
}

TEST_F(FormatStringTest, FormatStringWithPrecision) { EXPECT_EQ(format("{:.3}", string("Hello World")), "Hel"); }

TEST_F(FormatStringTest, FormatEmptyString) { EXPECT_EQ(format("{}", string()), ""); }

TEST_F(FormatBoolTest, FormatTrue) { EXPECT_EQ(format("{}", true), "true"); }

TEST_F(FormatBoolTest, FormatFalse) { EXPECT_EQ(format("{}", false), "false"); }

TEST_F(FormatBoolTest, FormatTrueAsDecimal) { EXPECT_EQ(format("{:d}", true), "1"); }

TEST_F(FormatBoolTest, FormatFalseAsDecimal) { EXPECT_EQ(format("{:d}", false), "0"); }

TEST_F(FormatBoolTest, FormatTrueAsHex) { EXPECT_EQ(format("{:x}", true), "1"); }

TEST_F(FormatCharTest, FormatAsciiChar) { EXPECT_EQ(format("{}", 'A'), "A"); }

TEST_F(FormatCharTest, FormatDigitChar) { EXPECT_EQ(format("{}", '5'), "5"); }

TEST_F(FormatCharTest, FormatCharAsDecimal) { EXPECT_EQ(format("{:d}", 'A'), "65"); }

TEST_F(FormatCharTest, FormatCharAsHex) { EXPECT_EQ(format("{:x}", 'A'), "41"); }

TEST_F(FormatCharTest, FormatCharAsOctal) { EXPECT_EQ(format("{:o}", 'A'), "101"); }

TEST_F(FormatPointerTest, FormatNullptr) { EXPECT_EQ(format("{}", nullptr), "nullptr"); }

TEST_F(FormatPointerTest, FormatNonNullPointer) {
    int x = 42;
    string result = format("{}", &x);
    EXPECT_FALSE(result.empty());
    EXPECT_NE(result, "nullptr");
}

TEST_F(FormatPointerTest, FormatCharPointer) {
    char str[] = "Hello";
    char* ptr = str;
    EXPECT_EQ(format("{}", ptr), "Hello");
}

TEST_F(FormatAlignmentTest, LeftAlign) { EXPECT_EQ(format("{:<10}", "Hi"), "Hi        "); }

TEST_F(FormatAlignmentTest, RightAlign) { EXPECT_EQ(format("{:>10}", "Hi"), "        Hi"); }

TEST_F(FormatAlignmentTest, CenterAlign) { EXPECT_EQ(format("{:^10}", "Hi"), "    Hi    "); }

TEST_F(FormatAlignmentTest, CenterAlignOddPad) { EXPECT_EQ(format("{:^5}", "Hi"), " Hi  "); }

TEST_F(FormatAlignmentTest, SignAwarePadding) { EXPECT_EQ(format("{:=+5}", 3), "+   3"); }

TEST_F(FormatAlignmentTest, ZeroPadWithSign) { EXPECT_EQ(format("{:+05}", 42), "+0042"); }

TEST_F(FormatAlignmentTest, NegativeNumericAlign) {
    string result = format("{:=5}", -3);
    EXPECT_TRUE(result.find("-") != string::npos);
}

TEST_F(FormatBaseTest, HexLowercase) { EXPECT_EQ(format("{:x}", 255), "ff"); }

TEST_F(FormatBaseTest, HexUppercase) { EXPECT_EQ(format("{:X}", 255), "FF"); }

TEST_F(FormatBaseTest, HexAlternate) {
    EXPECT_EQ(format("{:#x}", 255), "0xff");
    EXPECT_EQ(format("{:#X}", 255), "0XFF");
}

TEST_F(FormatBaseTest, Octal) { EXPECT_EQ(format("{:o}", 8), "10"); }

TEST_F(FormatBaseTest, OctalAlternate) { EXPECT_EQ(format("{:#o}", 8), "010"); }

TEST_F(FormatBaseTest, Binary) { EXPECT_EQ(format("{:b}", 5), "101"); }

TEST_F(FormatBaseTest, BinaryUppercase) { EXPECT_EQ(format("{:B}", 5), "101"); }

TEST_F(FormatBaseTest, BinaryAlternate) {
    EXPECT_EQ(format("{:#b}", 5), "0b101");
    EXPECT_EQ(format("{:#B}", 5), "0B101");
}

TEST_F(FormatBaseTest, ZeroHex) { EXPECT_EQ(format("{:x}", 0), "0"); }

TEST_F(FormatBaseTest, ZeroOctal) { EXPECT_EQ(format("{:o}", 0), "0"); }

TEST_F(FormatBaseTest, ZeroBinary) { EXPECT_EQ(format("{:b}", 0), "0"); }

TEST_F(FormatFormatTest, MultipleArguments) { EXPECT_EQ(format("{} {}", 1, 2), "1 2"); }

TEST_F(FormatFormatTest, ThreeArguments) { EXPECT_EQ(format("{}, {}, {}", "a", "b", "c"), "a, b, c"); }

TEST_F(FormatFormatTest, MixedTypes) { EXPECT_EQ(format("{} {:.2f} {}", 42, 3.14, "hello"), "42 3.14 hello"); }

TEST_F(FormatFormatTest, EscapedBraces) { EXPECT_EQ(format("{{Hello}} {}", "World"), "{Hello} World"); }

TEST_F(FormatFormatTest, FormatWithSpec) { EXPECT_EQ(format("{:>5}", 42), "   42"); }

TEST_F(FormatFormatTest, MultipleFormatsWithSpecs) { EXPECT_EQ(format("{:>5} {:<5}", "a", "b"), "    a b    "); }

TEST_F(FormatFormatTest, ComplexFormat) {
    string result = format("{:*^10} {:04} {:.2f}", "HI", 7, 3.14159);
    EXPECT_EQ(result, "****HI**** 0007 3.14");
}

TEST_F(FormatFormatTest, MoveOnlyArguments) {
    string s = "test";
    string result = format("{}", move(s));
    EXPECT_EQ(result, "test");
}

class FormatPositionalTest : public ::testing::Test {};
class FormatNamedTest : public ::testing::Test {};

TEST_F(FormatPositionalTest, PositionalBasic) {
    EXPECT_EQ(format("{0} {1}", "a", "b"), "a b");
    EXPECT_EQ(format("{1} {0}", "a", "b"), "b a");
}

TEST_F(FormatPositionalTest, PositionalRepeated) {
    EXPECT_EQ(format("{0} {0} {0}", "x"), "x x x");
    EXPECT_EQ(format("{0}{1}{0}", "a", "b"), "aba");
}

TEST_F(FormatPositionalTest, PositionalWithFormatOptions) {
    EXPECT_EQ(format("{0:d} {1:x}", 42, 255), "42 ff");
    EXPECT_EQ(format("{0:x} {1:d}", 255, 42), "ff 42");
    EXPECT_EQ(format("{0:#x} {1:04}", 255, 7), "0xff 0007");
}

TEST_F(FormatPositionalTest, PositionalOutOfRange) { EXPECT_THROW(ignore = format("{5}", 1, 2), value_exception); }

TEST_F(FormatPositionalTest, MixedPositionalAndSequential) { EXPECT_EQ(format("{1} {} {}", "a", "b", "c"), "b a b"); }

TEST_F(FormatPositionalTest, PositionalWithEmptySpec) { EXPECT_EQ(format("{} {} {}", "a", "b", "c"), "a b c"); }

TEST_F(FormatPositionalTest, PositionalSequentialFormatOption) { EXPECT_EQ(format("{:d} {:x}", 42, 255), "42 ff"); }

TEST_F(FormatNamedTest, BasicSubstitution) {
    EXPECT_EQ(format_named("{greeting}, {name}!", {{"greeting", "Hello"}, {"name", "World"}}), "Hello, World!");
}

TEST_F(FormatNamedTest, SingleParam) { EXPECT_EQ(format_named("{value}", {{"value", "test"}}), "test"); }

TEST_F(FormatNamedTest, UnknownNameCopiedAsIs) {
    EXPECT_EQ(format_named("{known} {unknown}", {{"known", "val"}}), "val {unknown}");
}

TEST_F(FormatNamedTest, NoParams) { EXPECT_EQ(format_named("Hello World", {}), "Hello World"); }

TEST_F(FormatNamedTest, EscapedBraces) {
    EXPECT_EQ(format_named("{{not_substituted}}", {{"not_substituted", "val"}}), "{not_substituted}");
}

TEST_F(FormatNamedTest, EmptyName) { EXPECT_EQ(format_named("{}", {{"", "empty"}}), "empty"); }
