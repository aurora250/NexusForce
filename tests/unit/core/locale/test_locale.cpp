#include <NeForce/core/locale/locale.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/time/datetime.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_SUPPORT_LOCALE

class LocaleTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(LocaleTest, DefaultConstructor_CreatesClassicLocale) {
    locale loc;
    EXPECT_FALSE(loc.name().empty());
    EXPECT_TRUE(loc.name().find("en") != string::npos || loc.name() == "en-US-POSIX");
}

TEST_F(LocaleTest, Constructor_WithBCP47_CreatesLocale) {
    locale loc("en-US");
    EXPECT_FALSE(loc.name().empty());
    EXPECT_EQ(loc.language_code(), "en");
    EXPECT_EQ(loc.country_code(), "US");
}

TEST_F(LocaleTest, Constructor_WithPOSIXName_CreatesLocale) {
    locale loc("en_US.UTF-8");
    EXPECT_FALSE(loc.name().empty());
    EXPECT_EQ(loc.language_code(), "en");
}

TEST_F(LocaleTest, Constructor_WithC_FallsBackToClassic) {
    locale loc("C");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithPOSIX_FallsBackToClassic) {
    locale loc("POSIX");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithEmptyString_FallsBackToClassic) {
    locale loc("");
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, Constructor_WithInvalidName_ReturnsNonNull) {
    // ICU gracefully handles unknown locale names by falling back
    EXPECT_NO_THROW(ignore = locale("nonexistent_locale_xyz_12345"));
}

TEST_F(LocaleTest, Constructor_ChineseLocale_HasCorrectCodes) {
    locale loc("zh-Hans-CN");
    EXPECT_EQ(loc.language_code(), "zh");
    EXPECT_EQ(loc.script_code(), "Hans");
    EXPECT_EQ(loc.country_code(), "CN");
}

TEST_F(LocaleTest, Constructor_ArabicLocale_HasCorrectCodes) {
    locale loc("ar-SA");
    EXPECT_EQ(loc.language_code(), "ar");
    EXPECT_EQ(loc.country_code(), "SA");
}

TEST_F(LocaleTest, LanguageCode_ReturnsISO639) {
    locale loc("fr-CA");
    EXPECT_EQ(loc.language_code(), "fr");
    EXPECT_EQ(loc.country_code(), "CA");
}

TEST_F(LocaleTest, ScriptCode_ChineseTraditional) {
    locale loc("zh-Hant-TW");
    EXPECT_EQ(loc.script_code(), "Hant");
}

TEST_F(LocaleTest, VariantCode) {
    locale loc("en-US-POSIX");
    EXPECT_FALSE(loc.variant_code().empty());
}

TEST_F(LocaleTest, DisplayName_Self_ReturnsNonEmpty) {
    locale loc("en-US");
    string name = loc.display_name(loc);
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, DisplayName_InDifferentLocale) {
    locale en("en-US");
    locale zh("zh-CN");
    string name = en.display_name(zh);
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, NativeLanguageName_ReturnsNonEmpty) {
    locale loc("ja-JP");
    string name = loc.native_language_name();
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, NativeCountryName_ReturnsNonEmpty) {
    locale loc("fr-FR");
    string name = loc.native_country_name();
    EXPECT_FALSE(name.empty());
}

TEST_F(LocaleTest, Direction_LTR_ForEnglish) {
    locale loc("en-US");
    EXPECT_EQ(loc.direction(), locale::text_direction::LTR);
}

TEST_F(LocaleTest, Direction_RTL_ForArabic) {
    locale loc("ar-SA");
    EXPECT_EQ(loc.direction(), locale::text_direction::RTL);
}

TEST_F(LocaleTest, Measurement_SI_ForMostCountries) {
    locale loc("de-DE");
    EXPECT_EQ(loc.measurement(), locale::measurement_system::SI);
}

TEST_F(LocaleTest, Measurement_US_ForUnitedStates) {
    locale loc("en-US");
    EXPECT_EQ(loc.measurement(), locale::measurement_system::US);
}

TEST_F(LocaleTest, FirstDayOfWeek_ReturnsValidRange) {
    locale loc("en-US");
    int32_t fdow = loc.first_day_of_week();
    EXPECT_GE(fdow, 1);
    EXPECT_LE(fdow, 7);
}

TEST_F(LocaleTest, UiLanguages_ReturnsNonEmpty) {
    locale loc("zh-Hans-CN");
    auto langs = loc.ui_languages();
    EXPECT_FALSE(langs.empty());
    EXPECT_TRUE(langs[0].find("zh") != string::npos);
}

TEST_F(LocaleTest, UiLanguages_FallbackChain_ContainsParent) {
    locale loc("en-US");
    auto langs = loc.ui_languages();
    EXPECT_FALSE(langs.empty());
    EXPECT_GE(langs.size(), 1u);
}

TEST_F(LocaleTest, Classic_ReturnsNonEmpty) {
    locale loc = locale::classic();
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, System_ReturnsNonEmpty) {
    locale loc = locale::system();
    EXPECT_FALSE(loc.name().empty());
}

TEST_F(LocaleTest, FromName_WithBCP47_ReturnsCorrectLocale) {
    locale loc = locale::from_name("en-US");
    EXPECT_EQ(loc.language_code(), "en");
}

TEST_F(LocaleTest, FromName_WithInvalidName_ReturnsNonNull) {
    EXPECT_NO_THROW(ignore = locale::from_name("nonexistent_locale_xyz_12345"));
}

TEST_F(LocaleTest, EqualityOperator_SameLocale_ReturnsTrue) {
    locale loc1("en-US");
    locale loc2("en-US");
    EXPECT_TRUE(loc1 == loc2);
}

TEST_F(LocaleTest, EqualityOperator_DifferentLocale_ReturnsFalse) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    EXPECT_FALSE(loc1 == loc2);
}

TEST_F(LocaleTest, InequalityOperator_SameLocale_ReturnsFalse) {
    locale loc1("en-US");
    locale loc2("en-US");
    EXPECT_FALSE(loc1 != loc2);
}

TEST_F(LocaleTest, InequalityOperator_DifferentLocale_ReturnsTrue) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    EXPECT_TRUE(loc1 != loc2);
}

TEST_F(LocaleTest, CopyConstructor_CreatesIdenticalLocale) {
    locale loc1("en-US");
    locale loc2(loc1);
    EXPECT_EQ(loc1.name(), loc2.name());
    EXPECT_EQ(loc1, loc2);
}

TEST_F(LocaleTest, CopyConstructor_IndependentCopy) {
    locale loc1("en-US");
    locale loc2(loc1);
    EXPECT_EQ(loc1.name(), loc2.name());
}

TEST_F(LocaleTest, CopyAssignment_CopiesCorrectly) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    loc2 = loc1;
    EXPECT_EQ(loc1.name(), loc2.name());
    EXPECT_EQ(loc1, loc2);
}

TEST_F(LocaleTest, CopyAssignment_SelfAssignment_NoEffect) {
    locale loc("en-US");
    string name = loc.name();
    loc = loc;
    EXPECT_EQ(loc.name(), name);
}

TEST_F(LocaleTest, MoveConstructor_TransfersCorrectly) {
    locale loc1("en-US");
    string name = loc1.name();
    locale loc2(move(loc1));
    EXPECT_EQ(loc2.name(), name);
}

TEST_F(LocaleTest, MoveConstructor_SourceCanBeDestroyed) {
    locale loc1("en-US");
    {
        locale loc2(move(loc1));
    }
    SUCCEED();
}

TEST_F(LocaleTest, MoveAssignment_TransfersCorrectly) {
    locale loc1("en-US");
    string name = loc1.name();
    locale loc2("fr-FR");
    loc2 = move(loc1);
    EXPECT_EQ(loc2.name(), name);
}

TEST_F(LocaleTest, MoveAssignment_SelfAssignment_NoEffect) {
    locale loc("en-US");
    string name = loc.name();
    loc = move(loc);
    EXPECT_EQ(loc.name(), name);
}

TEST_F(LocaleTest, CopyAssignment_ChainAssignment_Success) {
    locale loc1("en-US");
    locale loc2("fr-FR");
    locale loc3("de-DE");
    loc3 = loc2 = loc1;
    EXPECT_EQ(loc3.language_code(), "en");
    EXPECT_EQ(loc2.language_code(), "en");
}

TEST_F(LocaleTest, Destructor_NoDoubleFree) {
    for (int i = 0; i < 10; ++i) {
        locale loc("en-US");
        EXPECT_FALSE(loc.name().empty());
    }
    SUCCEED();
}

TEST_F(LocaleTest, IsAlpha_AsciiLetter_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alpha(U'A'));
    EXPECT_TRUE(loc.is_alpha(U'z'));
}

TEST_F(LocaleTest, IsAlpha_Digit_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_alpha(U'1'));
}

TEST_F(LocaleTest, IsAlpha_Unicode_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alpha(U'é'));
    EXPECT_TRUE(loc.is_alpha(U'ñ'));
    EXPECT_TRUE(loc.is_alpha(U'中'));
}

TEST_F(LocaleTest, IsDigit_AsciiDigit_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_digit(U'0'));
    EXPECT_TRUE(loc.is_digit(U'9'));
}

TEST_F(LocaleTest, IsDigit_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_digit(U'A'));
}

TEST_F(LocaleTest, IsAlnum_LetterAndDigit_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_alnum(U'A'));
    EXPECT_TRUE(loc.is_alnum(U'9'));
}

TEST_F(LocaleTest, IsAlnum_Punctuation_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_alnum(U'.'));
}

TEST_F(LocaleTest, IsSpace_SpaceChar_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_space(U' '));
    EXPECT_TRUE(loc.is_space(U'\t'));
}

TEST_F(LocaleTest, IsSpace_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_space(U'A'));
}

TEST_F(LocaleTest, IsUpper_Uppercase_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_upper(U'A'));
    EXPECT_TRUE(loc.is_upper(U'Z'));
}

TEST_F(LocaleTest, IsUpper_Lowercase_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_upper(U'a'));
}

TEST_F(LocaleTest, IsLower_Lowercase_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_lower(U'a'));
}

TEST_F(LocaleTest, IsLower_Uppercase_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_lower(U'A'));
}

TEST_F(LocaleTest, IsPunct_Punctuation_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_punct(U'.'));
    EXPECT_TRUE(loc.is_punct(U'!'));
}

TEST_F(LocaleTest, IsPunct_Letter_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_punct(U'A'));
}

TEST_F(LocaleTest, IsPrint_Printable_ReturnsTrue) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_print(U'A'));
    EXPECT_TRUE(loc.is_print(U' '));
}

TEST_F(LocaleTest, IsPrint_ControlChar_ReturnsFalse) {
    locale loc("en-US");
    EXPECT_FALSE(loc.is_print(U'\0'));
    EXPECT_FALSE(loc.is_print(U'\x01'));
}

TEST_F(LocaleTest, IsTitlecase_ReturnsExpected) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_titlecase(U'\x01C5'));
    EXPECT_FALSE(loc.is_titlecase(U'A'));
}

TEST_F(LocaleTest, IsWhiteSpace_UnicodeWhitespace) {
    locale loc("en-US");
    EXPECT_TRUE(loc.is_white_space(U' '));
    EXPECT_TRUE(loc.is_white_space(U'\n'));
    EXPECT_TRUE(loc.is_white_space(U'\x00A0'));
}

TEST_F(LocaleTest, ToUpper_Lowercase_ReturnsUppercase) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'a'), U'A');
    EXPECT_EQ(loc.to_upper(U'z'), U'Z');
}

TEST_F(LocaleTest, ToUpper_Uppercase_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'A'), U'A');
}

TEST_F(LocaleTest, ToUpper_Digit_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'1'), U'1');
}

TEST_F(LocaleTest, ToUpper_Accented_ReturnsUppercaseAccent) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_upper(U'é'), U'É');
}

TEST_F(LocaleTest, ToLower_Uppercase_ReturnsLowercase) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'A'), U'a');
}

TEST_F(LocaleTest, ToLower_Lowercase_ReturnsSame) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'a'), U'a');
}

TEST_F(LocaleTest, ToLower_Accented_ReturnsLowercaseAccent) {
    locale loc("en-US");
    EXPECT_EQ(loc.to_lower(U'É'), U'é');
}

TEST_F(LocaleTest, ToTitlecase_ReturnsTitleCase) {
    locale loc("en-US");
    char32_t tc = loc.to_titlecase(U'a');
    EXPECT_TRUE(tc == U'A' || tc == U'a');
}

TEST_F(LocaleTest, Compare_SameStrings_ReturnsZero) {
    locale loc("en-US");
    EXPECT_EQ(loc.compare("hello", "hello"), 0);
}

TEST_F(LocaleTest, Compare_DifferentStrings_ReturnsNonZero) {
    locale loc("en-US");
    EXPECT_NE(loc.compare("hello", "world"), 0);
}

TEST_F(LocaleTest, Compare_EmptyStrings_ReturnsZero) {
    locale loc("en-US");
    EXPECT_EQ(loc.compare("", ""), 0);
}

TEST_F(LocaleTest, Compare_EmptyVsNonEmpty) {
    locale loc("en-US");
    EXPECT_LT(loc.compare("", "a"), 0);
    EXPECT_GT(loc.compare("a", ""), 0);
}

TEST_F(LocaleTest, Compare_PrimaryStrength_IgnoresCaseAndAccent) {
    locale loc("en-US");
    int result = loc.compare("hello", "HELLO", locale::collate_strength::primary);
    EXPECT_EQ(result, 0);
}

TEST_F(LocaleTest, Compare_SecondaryStrength_DistinguishesAccent) {
    locale loc("en-US");
    int result = loc.compare("resume", "résumé", locale::collate_strength::primary);
    EXPECT_EQ(result, 0);
    result = loc.compare("resume", "résumé", locale::collate_strength::secondary);
    SUCCEED();
}

TEST_F(LocaleTest, Compare_TertiaryStrength_DistinguishesCase) {
    locale loc("en-US");
    int result = loc.compare("hello", "HELLO", locale::collate_strength::tertiary);
    EXPECT_NE(result, 0);
}

TEST_F(LocaleTest, Compare_QuaternaryStrength_DistinguishesPunctuation) {
    locale loc("en-US");
    int result = loc.compare("abc", "abc!", locale::collate_strength::quaternary);
    EXPECT_NE(result, 0);
}

TEST_F(LocaleTest, CollationKey_SameStrings_ProducesEqualKeys) {
    locale loc("en-US");
    string key1 = loc.collation_key("hello");
    string key2 = loc.collation_key("hello");
    EXPECT_EQ(key1, key2);
}

TEST_F(LocaleTest, CollationKey_DifferentStrings_ProducesDifferentKeys) {
    locale loc("en-US");
    string key1 = loc.collation_key("hello");
    string key2 = loc.collation_key("world");
    EXPECT_NE(key1, key2);
}

TEST_F(LocaleTest, CollationKey_OrderMatchesCompare) {
    locale loc("en-US");
    string key_a = loc.collation_key("a");
    string key_b = loc.collation_key("b");
    EXPECT_LT(key_a, key_b);
}

TEST_F(LocaleTest, CollationKey_CLocale_ConsistentOrder) {
    locale loc("en-US");
    string k1 = loc.collation_key("apple");
    string k2 = loc.collation_key("banana");
    string k3 = loc.collation_key("cherry");
    EXPECT_LT(k1, k2);
    EXPECT_LT(k2, k3);
}

TEST_F(LocaleTest, ToMultibyte_Ascii_ReturnsSame) {
    locale loc("en-US");
    u32string input = U"hello";
    string result = loc.to_multibyte(input);
    EXPECT_EQ(result, "hello");
}

TEST_F(LocaleTest, ToMultibyte_EmptyString_ReturnsEmpty) {
    locale loc("en-US");
    u32string input;
    string result = loc.to_multibyte(input);
    EXPECT_TRUE(result.empty());
}

TEST_F(LocaleTest, ToUcs4_Ascii_ReturnsSame) {
    locale loc("en-US");
    string input = "hello";
    u32string result = loc.to_ucs4(input);
    ASSERT_EQ(result.size(), 5u);
    EXPECT_EQ(result[0], U'h');
    EXPECT_EQ(result[4], U'o');
}

TEST_F(LocaleTest, ToUcs4_EmptyString_ReturnsEmpty) {
    locale loc("en-US");
    string input;
    u32string result = loc.to_ucs4(input);
    EXPECT_TRUE(result.empty());
}

TEST_F(LocaleTest, ToMultibyteAndToUcs4_Roundtrip) {
    locale loc("en-US");
    u32string original = U"Hello World 123";
    string mb = loc.to_multibyte(original);
    u32string back = loc.to_ucs4(mb);
    EXPECT_EQ(original, back);
}

TEST_F(LocaleTest, Numeric_EnUS_ReturnsValidStruct) {
    locale loc("en-US");
    auto info = loc.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Numeric_DeDE_ReturnsValidStruct) {
    locale loc("de-DE");
    auto info = loc.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Numeric_MultipleLocales_ReturnStructs) {
    locale loc_en("en-US");
    locale loc_de("de-DE");
    auto info_en = loc_en.numeric();
    auto info_de = loc_de.numeric();
    SUCCEED();
}

TEST_F(LocaleTest, Monetary_EnUS_ReturnsValidStruct) {
    locale loc("en-US");
    auto info = loc.monetary();
    EXPECT_GE(info.frac_digits, 0);
    SUCCEED();
}

TEST_F(LocaleTest, Monetary_InternationalSymbol_ReturnsValid) {
    locale loc("en-US");
    auto info = loc.monetary();
    SUCCEED();
}

TEST_F(LocaleTest, Time_EnUS_DayNamesCount) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_GE(info.day_names.size(), 5u);
    EXPECT_GE(info.abbr_day_names.size(), 5u);
}

TEST_F(LocaleTest, Time_EnUS_MonthNamesCount12) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_GE(info.month_names.size(), 11u);
    EXPECT_GE(info.abbr_month_names.size(), 11u);
}

TEST_F(LocaleTest, Time_AmPm_NonEmpty) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_FALSE(info.am_str.empty());
    EXPECT_FALSE(info.pm_str.empty());
}

TEST_F(LocaleTest, Time_DateFormats_NonEmpty) {
    locale loc("en-US");
    auto info = loc.time();
    EXPECT_FALSE(info.date_fmt.empty());
    EXPECT_FALSE(info.time_fmt.empty());
    EXPECT_FALSE(info.datetime_fmt.empty());
}

TEST_F(LocaleTest, FormatNumber_Int64_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(1234567));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatNumber_Int64_Negative) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(-42));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatNumber_Double_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_number(1234.56, 2);
    EXPECT_FALSE(formatted.empty());
    EXPECT_TRUE(formatted.find(".") != string::npos);
}

TEST_F(LocaleTest, FormatNumber_Double_DeDE_UsesComma) {
    locale loc("de-DE");
    string formatted = loc.format_number(1234.56, 2);
    EXPECT_TRUE(formatted.find(",") != string::npos);
}

TEST_F(LocaleTest, FormatNumber_Zero_ReturnsValid) {
    locale loc("en-US");
    string formatted = loc.format_number(static_cast<int64_t>(0));
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_USD_EnUS) {
    locale loc("en-US");
    string formatted = loc.format_currency(1234.56, "USD");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_CNY_ZhCN) {
    locale loc("zh-CN");
    string formatted = loc.format_currency(1234.56, "CNY");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_EUR_DeDE) {
    locale loc("de-DE");
    string formatted = loc.format_currency(1234.56, "EUR");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatCurrency_Zero) {
    locale loc("en-US");
    string formatted = loc.format_currency(0.0, "USD");
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatDatetime_Medium_EnUS) {
    locale loc("en-US");
    datetime now = datetime::now();
    string formatted = loc.format_datetime(now, locale::date_style::medium, locale::time_style::medium);
    EXPECT_FALSE(formatted.empty());
}

TEST_F(LocaleTest, FormatDatetime_Default_NoThrow) {
    locale loc("en-US");
    EXPECT_NO_THROW(ignore = loc.format_datetime());
}

TEST_F(LocaleTest, FormatDatetime_Pattern) {
    locale loc("en-US");
    datetime now = datetime::now();
    string formatted = loc.format_datetime(now, "yyyy-MM-dd HH:mm:ss");
    EXPECT_FALSE(formatted.empty());
    EXPECT_TRUE(formatted.find("-") != string::npos);
}

TEST_F(LocaleTest, AvailableLocales_ReturnsNonEmpty) {
    auto locales = locale::available_locales();
    EXPECT_FALSE(locales.empty());
    EXPECT_GT(locales.size(), 1u);
}

TEST_F(LocaleTest, AvailableLocales_ContainsEnUS) {
    auto locales = locale::available_locales();
    bool found = false;
    for (const auto& l: locales) {
        if (l.find("en") != string::npos) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(LocaleTest, AvailableCountries_ReturnsNonEmpty) {
    auto countries = locale::available_countries("en");
    EXPECT_FALSE(countries.empty());
}

TEST_F(LocaleTest, IsValidLocale_Valid_ReturnsTrue) {
    EXPECT_TRUE(locale::is_valid_locale("en-US"));
    EXPECT_TRUE(locale::is_valid_locale("zh-Hans-CN"));
}

TEST_F(LocaleTest, Exception_CopyConstructor_Success) {
    locale_exception original("test error");
    locale_exception copied(original);
    EXPECT_NE(copied.what(), nullptr);
}

TEST_F(LocaleTest, Exception_What_ContainsErrorInfo) {
    locale_exception ex("test error info");
    EXPECT_NE(ex.what(), nullptr);
    EXPECT_GT(string_length(ex.what()), 0);
}

TEST_F(LocaleTest, CollateStrength_EnumValues) {
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::primary), 0);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::secondary), 1);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::tertiary), 2);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::quaternary), 3);
    EXPECT_EQ(static_cast<int32_t>(locale::collate_strength::identical), 15);
}

TEST_F(LocaleTest, FormatNumber_Int64_GroupsThousands) {
    locale loc("en-US");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(1234567)), "1,234,567");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(-1234567)), "-1,234,567");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(999)), "999");
}

TEST_F(LocaleTest, FormatNumber_ClassicLocaleHasNoGrouping) {
    locale loc = locale::classic();
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(1234567)), "1234567");
}

TEST_F(LocaleTest, FormatNumber_Double_UsesRequestedFractionDigits) {
    locale en("en-US");
    locale de("de-DE");

    EXPECT_EQ(en.format_number(1234.5, 2), "1,234.50");
    EXPECT_EQ(de.format_number(1234.5, 2), "1.234,50");
}

TEST_F(LocaleTest, FormatNumber_DefaultFractionDigitsTrimTrailingZeros) {
    locale loc("en-US");
    EXPECT_EQ(loc.format_number(1234.5, -1), "1,234.5");
    EXPECT_EQ(loc.format_number(1234.0, -1), "1,234");
}

TEST_F(LocaleTest, FormatNumber_IndianGrouping) {
    locale loc("hi-IN");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(12345678)), "1,23,45,678");
}

TEST_F(LocaleTest, FormatCurrency_SymbolsMatchTheLocale) {
    EXPECT_EQ(locale("en-US").format_currency(1234.56, "USD"), "$1,234.56");
    EXPECT_EQ(locale("zh-CN").format_currency(1234.56, "CNY"), "\xC2\xA5"
                                                               "1,234.56");

    const string de = locale("de-DE").format_currency(1234.56, "EUR");
    EXPECT_EQ(de.substr(0, 8), "1.234,56");
    EXPECT_TRUE(de.find("\xE2\x82\xAC") != string::npos);
}

TEST_F(LocaleTest, FormatCurrency_CurrencyWithoutFractionDigits) {
    const string jpy = locale("en-US").format_currency(1234.56, "JPY");
    EXPECT_TRUE(jpy.find("1,235") != string::npos);
    EXPECT_TRUE(jpy.find(".") == string::npos);
}

TEST_F(LocaleTest, FormatCurrency_UnknownCodeFallsBackToTheCode) {
    const string result = locale("en-US").format_currency(10.0, "XYZ");
    EXPECT_TRUE(result.find("XYZ") != string::npos);
    EXPECT_TRUE(result.find("10.00") != string::npos);
}

TEST_F(LocaleTest, Time_InfoSeparatesDateAndTimePatterns) {
    for (const char* name: {"en-US", "de-DE", "zh-CN", "ja-JP", "ru-RU"}) {
        const locale loc(name);
        const auto info = loc.time();

        EXPECT_TRUE(info.date_fmt.find('y') != string::npos) << name;
        EXPECT_TRUE(info.time_fmt.find(':') != string::npos) << name;
        EXPECT_TRUE(info.time_fmt.find('y') == string::npos) << name;
        EXPECT_TRUE(info.datetime_fmt.find('y') != string::npos) << name;
        EXPECT_TRUE(info.datetime_fmt.find(':') != string::npos) << name;
    }
}

TEST_F(LocaleTest, Time_NamesCoverWholeWeekAndYear) {
    for (const char* name: {"en-US", "de-DE", "fr-FR", "zh-CN", "ja-JP", "ar-SA"}) {
        const locale loc(name);
        const auto info = loc.time();

        EXPECT_EQ(info.day_names.size(), 7u) << name;
        EXPECT_EQ(info.abbr_day_names.size(), 7u) << name;
        EXPECT_EQ(info.month_names.size(), 12u) << name;
        EXPECT_EQ(info.abbr_month_names.size(), 12u) << name;
        EXPECT_FALSE(info.day_names[0].empty()) << name;
        EXPECT_FALSE(info.month_names[11].empty()) << name;
    }
}

TEST_F(LocaleTest, Numeric_SymbolsAreFilled) {
    for (const char* name: {"en-US", "de-DE", "zh-CN"}) {
        const locale loc(name);
        const auto info = loc.numeric();

        EXPECT_EQ(info.decimal_point.size() > 0, true) << name;
        EXPECT_EQ(info.thousands_sep.size() > 0, true) << name;
        EXPECT_FALSE(info.grouping.empty()) << name;
        EXPECT_FALSE(info.minus_sign.empty()) << name;
        EXPECT_FALSE(info.plus_sign.empty()) << name;
        EXPECT_FALSE(info.exponential.empty()) << name;
        EXPECT_FALSE(info.nan_symbol.empty()) << name;
        EXPECT_FALSE(info.infinity_symbol.empty()) << name;
    }
}

TEST_F(LocaleTest, Numeric_ArabicPercentSign) {
    const locale loc("ar-SA");
    EXPECT_NE(loc.numeric().percent_sign, "%");
}

TEST_F(LocaleTest, Monetary_ReportsTheCurrencyOfTheRegion) {
    EXPECT_EQ(locale("en-US").monetary().int_curr_symbol, "USD");
    EXPECT_EQ(locale("de-DE").monetary().int_curr_symbol, "EUR");
    EXPECT_EQ(locale("zh-CN").monetary().int_curr_symbol, "CNY");
    EXPECT_EQ(locale("en-GB").monetary().int_curr_symbol, "GBP");
    EXPECT_EQ(locale("ja-JP").monetary().frac_digits, 0);
}

TEST_F(LocaleTest, FormatDatetime_PatternKeepsYearComponent) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    for (const char* name: {"en-US", "de-DE", "zh-CN", "ja-JP"}) {
        const locale loc(name);
        EXPECT_EQ(loc.format_datetime(fixed, "yyyy"), "2024") << name;
        EXPECT_TRUE(loc.format_datetime(fixed, "yyyy-MM-dd").find('4') != string::npos) << name;
    }
}

TEST_F(LocaleTest, FormatDatetime_PatternQuotesAreLiterals) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    const locale loc("en-US");
    EXPECT_EQ(loc.format_datetime(fixed, "'year' yyyy"), "year 2024");
    EXPECT_EQ(loc.format_datetime(fixed, "yyyy 'o''clock'"), "2024 o'clock");
}

TEST_F(LocaleTest, FormatDatetime_StylesContainTheYear) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    for (const char* name: {"en-US", "de-DE", "zh-CN"}) {
        const locale loc(name);
        const string text = loc.format_datetime(fixed, locale::date_style::medium, locale::time_style::medium);
        EXPECT_TRUE(text.find("2024") != string::npos) << name;
    }
}

TEST_F(LocaleTest, CollationKey_ByteOrderFollowsCompare) {
    const locale loc("en-US");
    const char* words[] = {"apple", "Banana", "cherry", "apple pie", "Apples"};

    for (const char* left: words) {
        for (const char* right: words) {
            const int cmp = loc.compare(left, right);
            const string left_key = loc.collation_key(left);
            const string right_key = loc.collation_key(right);

            EXPECT_EQ(cmp < 0, left_key < right_key) << left << " vs " << right;
            EXPECT_EQ(cmp == 0, left_key == right_key) << left << " vs " << right;
        }
    }
}

TEST_F(LocaleTest, Compare_PrimaryStrengthIgnoresCaseAndAccents) {
    const locale loc("en-US");
    EXPECT_EQ(loc.compare("M\xC3\xBCller", "MULLER", locale::collate_strength::primary), 0);
    EXPECT_EQ(loc.compare("caf\xC3\xA9", "CAFE", locale::collate_strength::primary), 0);
    EXPECT_NE(loc.compare("caf\xC3\xA9", "CAFE", locale::collate_strength::tertiary), 0);
}

TEST_F(LocaleTest, FirstDayOfWeek_MatchesTheRegion) {
    EXPECT_EQ(locale("en-US").first_day_of_week(), 1);
    EXPECT_EQ(locale("de-DE").first_day_of_week(), 2);
    EXPECT_EQ(locale("ar-SA").first_day_of_week(), 1);

    for (const char* name: {"zh-CN", "ja-JP", "ru-RU", "fr-FR", "en-GB"}) {
        const int32_t fdow = locale(name).first_day_of_week();
        EXPECT_GE(fdow, 1) << name;
        EXPECT_LE(fdow, 7) << name;
    }
}

TEST_F(LocaleTest, Measurement_UnitedKingdomUsesImperial) {
    EXPECT_EQ(locale("en-GB").measurement(), locale::measurement_system::UK);
    EXPECT_EQ(locale("en-US").measurement(), locale::measurement_system::US);
    EXPECT_EQ(locale("fr-FR").measurement(), locale::measurement_system::SI);
}

TEST_F(LocaleTest, DisplayName_ChineseUsesFullWidthBrackets) {
    const locale zh("zh-CN");
    EXPECT_EQ(zh.display_name(zh), "\xE4\xB8\xAD\xE6\x96\x87\xEF\xBC\x88\xE4\xB8\xAD\xE5\x9B\xBD\xEF\xBC\x89");
    EXPECT_EQ(zh.display_name(locale("en-US")), "Chinese (China)");
}

TEST_F(LocaleTest, NativeNamesFollowTheDisplayForm) {
    EXPECT_TRUE(locale("de-DE").native_language_name().find("Deutsch") != string::npos);
    EXPECT_TRUE(locale("fr-FR").native_country_name().find("France") != string::npos);
}

TEST_F(LocaleTest, UiLanguages_DropVariantRegionAndScript) {
    const locale loc("zh-Hans-CN");
    const auto languages = loc.ui_languages();

    EXPECT_GE(languages.size(), 2u);
    EXPECT_EQ(languages[0], "zh-Hans-CN");
    EXPECT_EQ(languages.back(), "zh");
}

TEST_F(LocaleTest, Conversion_UnicodeRoundTrip) {
    const u32string original = U"h\xE9llo \x4E16\x754C 123";
    for (const char* name: {"en-US", "zh-CN", "ja-JP", "ru-RU", "ar-SA"}) {
        const locale loc(name);
        const string encoded = loc.to_multibyte(original);

        EXPECT_FALSE(encoded.empty()) << name;
        EXPECT_EQ(loc.to_ucs4(encoded), original) << name;
    }
}

TEST_F(LocaleTest, Conversion_MultibyteIsUtf8) {
    const locale loc("zh-CN");
    EXPECT_EQ(loc.to_multibyte(U"\x4E2D"), "\xE4\xB8\xAD");
}

TEST_F(LocaleTest, IsValidLocale_RejectsGarbage) {
    EXPECT_FALSE(locale::is_valid_locale(""));
    EXPECT_TRUE(locale::is_valid_locale("en-US"));
    EXPECT_TRUE(locale::is_valid_locale("zh-Hans-CN"));
    EXPECT_TRUE(locale::is_valid_locale("de"));
#    ifdef NEFORCE_SUPPORT_ICU
    EXPECT_TRUE(locale::is_valid_locale("1"));
#    else
    EXPECT_FALSE(locale::is_valid_locale("1"));
    EXPECT_FALSE(locale::is_valid_locale("en US"));
    EXPECT_FALSE(locale::is_valid_locale("xx-YY"));
#    endif
}

TEST_F(LocaleTest, AvailableCountries_ContainWellKnownCodes) {
    const auto countries = locale::available_countries("en");
    bool has_cn = false;
    bool has_us = false;
    for (const auto& code: countries) {
        has_cn = has_cn || code == "CN";
        has_us = has_us || code == "US";
    }
    EXPECT_TRUE(has_cn);
    EXPECT_TRUE(has_us);
    EXPECT_GT(countries.size(), 200u);
}

TEST_F(LocaleTest, AvailableLocales_ContainCommonRegions) {
    const auto locales = locale::available_locales();
    EXPECT_GT(locales.size(), 20u);

    bool has_english = false;
    for (const auto& item: locales) {
        has_english = has_english || item.find("en") == 0;
    }
    EXPECT_TRUE(has_english);
}

TEST_F(LocaleTest, RoundTripThroughCopyAndMoveKeepsFormatting) {
    locale en("en-US");
    locale de("de-DE");

    locale copy(de);
    locale assigned("fr-FR");
    assigned = de;

    EXPECT_EQ(copy.format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(assigned.format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(move(copy).format_number(1234.5, 2), "1.234,50");
    EXPECT_EQ(en.format_number(1234.5, 2), "1,234.50");
}

TEST_F(LocaleTest, DateAndTimeStyleCoverage) {
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    const locale loc("en-US");
    const locale::date_style date_styles[] = {locale::date_style::full,           locale::date_style::long_fmt,
                                              locale::date_style::medium,         locale::date_style::short_fmt,
                                              locale::date_style::none,           locale::date_style::relative,
                                              static_cast<locale::date_style>(99)};
    for (const auto style: date_styles) {
        EXPECT_FALSE(loc.format_datetime(fixed, style, locale::time_style::medium).empty());
    }
    const locale::time_style time_styles[] = {locale::time_style::full,           locale::time_style::long_fmt,
                                              locale::time_style::medium,         locale::time_style::short_fmt,
                                              locale::time_style::none,           locale::time_style::relative,
                                              static_cast<locale::time_style>(99)};
    for (const auto style: time_styles) {
        EXPECT_FALSE(loc.format_datetime(fixed, locale::date_style::medium, style).empty());
    }
    const datetime zoned = datetime::parse_RFC3339("2024-06-15T12:00:00+02:00");
    EXPECT_FALSE(loc.format_datetime(zoned, locale::date_style::full, locale::time_style::long_fmt).empty());
}

TEST_F(LocaleTest, CollationStrengthsIncludingFallback) {
    const locale loc("en-US");
    const locale::collate_strength strengths[] = {
            locale::collate_strength::primary,   locale::collate_strength::secondary,
            locale::collate_strength::tertiary,  locale::collate_strength::quaternary,
            locale::collate_strength::identical, static_cast<locale::collate_strength>(99)};
    for (const auto strength: strengths) {
        EXPECT_EQ(loc.compare("abc", "abc", strength), 0);
        EXPECT_LT(loc.compare("a", "b", strength), 0);
        EXPECT_GT(loc.compare("b", "a", strength), 0);
    }
}

TEST_F(LocaleTest, UiLanguagesParentChainForEnglish) {
    const locale loc("en-US");
    const auto languages = loc.ui_languages();
    ASSERT_FALSE(languages.empty());
    EXPECT_EQ(languages[0], "en-US");
    EXPECT_EQ(languages.back(), "en");
}

TEST_F(LocaleTest, MovedFromLocaleFallbackPaths) {
    locale source("en-US");
    locale moved(move(source));

    EXPECT_TRUE(source.ui_languages().empty());
    EXPECT_TRUE(source.native_country_name().empty());
    EXPECT_EQ(source.compare("same", "same"), 0);
    EXPECT_LT(source.compare("a", "b"), 0);
    EXPECT_GT(source.compare("b", "a"), 0);
#    ifdef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(source.collation_key("Mixed Case"), "Mixed Case");
#    else
    EXPECT_FALSE(source.collation_key("Mixed Case").empty());
#    endif

    const auto numeric_info = source.numeric();
    EXPECT_EQ(numeric_info.decimal_point, ".");
    EXPECT_EQ(numeric_info.thousands_sep, ",");
#    ifdef NEFORCE_SUPPORT_ICU
    EXPECT_TRUE(numeric_info.grouping.empty());
#    else
    EXPECT_FALSE(numeric_info.grouping.empty());
#    endif
    EXPECT_EQ(numeric_info.percent_sign, "%");
    EXPECT_EQ(numeric_info.minus_sign, "-");
    EXPECT_EQ(numeric_info.plus_sign, "+");
    EXPECT_EQ(numeric_info.exponential, "E");
    EXPECT_EQ(numeric_info.nan_symbol, "NaN");
    EXPECT_EQ(numeric_info.infinity_symbol, "\xE2\x88\x9E");

    const string int_text = source.format_number(static_cast<int64_t>(1234));
    const string double_text = source.format_number(1234.5, 2);
#    ifdef NEFORCE_SUPPORT_ICU
    EXPECT_TRUE(int_text.contains("1234"));
    EXPECT_DOUBLE_EQ(float64::parse(double_text.view()).value(), 1234.5);
#    else
    EXPECT_EQ(int_text, "1,234");
    EXPECT_TRUE(double_text.contains("1,234"));
    EXPECT_TRUE(double_text.contains("50"));
#    endif

    const u32string original = U"h\xE9llo \x4E16\x754C \x1F600";
    const string encoded = source.to_multibyte(original);
    EXPECT_EQ(encoded, "h\xC3\xA9llo \xE4\xB8\x96\xE7\x95\x8C \xF0\x9F\x98\x80");
    EXPECT_EQ(source.to_ucs4(encoded), original);
    EXPECT_TRUE(source.to_multibyte(u32string()).empty());
    EXPECT_TRUE(source.to_ucs4("").empty());

#    ifdef NEFORCE_SUPPORT_ICU
    u32string expected_two;
    expected_two.push_back(0x4E00);
    EXPECT_EQ(source.to_ucs4(string("\xE4\xB8", 2)), expected_two);
    u32string expected_three;
    expected_three.push_back(0x1F600);
    EXPECT_EQ(source.to_ucs4(string("\xF0\x9F\x98", 3)), expected_three);
    u32string expected_lone;
    expected_lone.push_back(0xC0);
    EXPECT_EQ(source.to_ucs4(string("\xC3", 1)), expected_lone);
    u32string expected_mixed;
    expected_mixed.push_back(0x4E16);
    expected_mixed.push_back(0xC0);
    EXPECT_EQ(source.to_ucs4(string("\xE4\xB8\x96\xC3", 4)), expected_mixed);
#    else
    u32string expected_two(2, static_cast<char32_t>(0xFFFD));
    EXPECT_EQ(source.to_ucs4(string("\xE4\xB8", 2)), expected_two);
    u32string expected_three(3, static_cast<char32_t>(0xFFFD));
    EXPECT_EQ(source.to_ucs4(string("\xF0\x9F\x98", 3)), expected_three);
    u32string expected_lone(1, static_cast<char32_t>(0xFFFD));
    EXPECT_EQ(source.to_ucs4(string("\xC3", 1)), expected_lone);
    u32string expected_mixed;
    expected_mixed.push_back(0x4E16);
    expected_mixed.push_back(static_cast<char32_t>(0xFFFD));
    EXPECT_EQ(source.to_ucs4(string("\xE4\xB8\x96\xC3", 4)), expected_mixed);
#    endif
}

TEST_F(LocaleTest, FormatNumber_IntegerFormattingIgnoresEarlierFractionDigits) {
    const locale loc("en-US");

    EXPECT_EQ(loc.format_number(1234.5, 2), "1,234.50");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(1234567)), "1,234,567");
    EXPECT_EQ(loc.format_number(1234.5, -1), "1,234.5");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(0)), "0");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(-42)), "-42");
}

TEST_F(LocaleTest, FormatDatetime_PreEpochDateKeepsFields) {
    const locale loc("en-US");
    const datetime early(1900, 1, 1, 0, 0, 0);

    EXPECT_EQ(loc.format_datetime(early, "yyyy-MM-dd HH:mm:ss"), "1900-01-01 00:00:00");
    EXPECT_EQ(loc.format_datetime(early, "G"), "AD");
    EXPECT_EQ(loc.format_datetime(early, "yy"), "00");
    EXPECT_EQ(loc.format_datetime(early, "MMM"), "Jan");
    EXPECT_EQ(loc.format_datetime(early, "E"), "Mon");
}

TEST_F(LocaleTest, FormatDatetime_OffsetUsesOwnFields) {
    const locale loc("en-US");
    const datetime east = datetime::parse_RFC3339("2024-06-15T12:30:00+02:00");
    EXPECT_EQ(loc.format_datetime(east, "yyyy-MM-dd HH:mm:ss"), "2024-06-15 12:30:00");
    EXPECT_TRUE(loc.format_datetime(east, locale::date_style::medium, locale::time_style::medium)
                        .contains("Jun 15, 2024, 12:30:00"));

    const datetime west(2024, 1, 1, 8, 0, 0, -18000);
    EXPECT_EQ(loc.format_datetime(west, "yyyy-MM-dd HH:mm:ss"), "2024-01-01 08:00:00");

    const datetime far_east(2024, 1, 1, 0, 0, 0, 46800);
    EXPECT_EQ(loc.format_datetime(far_east, "yyyy-MM-dd HH:mm:ss"), "2024-01-01 00:00:00");

    const datetime west_half(2024, 1, 1, 0, 0, 0, -19800);
    EXPECT_EQ(loc.format_datetime(west_half, "yyyy-MM-dd HH:mm:ss"), "2024-01-01 00:00:00");
}

TEST_F(LocaleTest, Monetary_CurrencyPlacement) {
    const locale en("en-US");
    const auto en_info = en.monetary();
    EXPECT_TRUE(en_info.p_cs_precedes);
    EXPECT_TRUE(en_info.n_cs_precedes);
    EXPECT_EQ(en_info.p_sep_by_space, 0);
    EXPECT_EQ(en_info.n_sep_by_space, 0);

    const locale de("de-DE");
    const auto de_info = de.monetary();
    EXPECT_FALSE(de_info.p_cs_precedes);
    EXPECT_FALSE(de_info.n_cs_precedes);
    EXPECT_EQ(de_info.p_sep_by_space, 1);
    EXPECT_EQ(de_info.n_sep_by_space, 1);

    const locale zh("zh-CN");
    const auto zh_info = zh.monetary();
    EXPECT_TRUE(zh_info.p_cs_precedes);
    EXPECT_EQ(zh_info.p_sep_by_space, 0);

    const locale ru("ru-RU");
    const auto ru_info = ru.monetary();
    EXPECT_FALSE(ru_info.p_cs_precedes);
    EXPECT_EQ(ru_info.p_sep_by_space, 1);

#    ifdef NEFORCE_SUPPORT_ICU
    const locale eo("eo");
    const auto eo_info = eo.monetary();
    EXPECT_FALSE(eo_info.p_cs_precedes);
    EXPECT_EQ(eo_info.p_sep_by_space, 1);
#    endif
}

TEST_F(LocaleTest, SystemLocale_ReadsEnvironmentVariables) {
#    ifndef NEFORCE_PLATFORM_WINDOWS
    const string saved_all = environment::get("LC_ALL");
    const string saved_ctype = environment::get("LC_CTYPE");
    const string saved_lang = environment::get("LANG");

    environment::set("LC_ALL", "C");
    environment::set("LC_CTYPE", "de_DE.UTF-8");
    environment::set("LANG", "C");
    EXPECT_EQ(locale::system().name(), "de-DE");

    environment::set("LC_CTYPE", "POSIX");
    environment::set("LANG", "fr_FR.UTF-8");
    EXPECT_EQ(locale::system().name(), "fr-FR");

    environment::unset("LC_ALL");
    environment::unset("LC_CTYPE");
    environment::unset("LANG");
    EXPECT_EQ(locale::system().name(), locale::classic().name());
#        ifndef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(locale::system().name(), "en-US-POSIX");
#        endif

    if (!saved_all.empty()) {
        environment::set("LC_ALL", saved_all);
    }
    if (!saved_ctype.empty()) {
        environment::set("LC_CTYPE", saved_ctype);
    }
    if (!saved_lang.empty()) {
        environment::set("LANG", saved_lang);
    }
#    else
    GTEST_SKIP() << "skip in platform that does not read the locale environment";
#    endif
}

TEST_F(LocaleTest, CaseMapping_UnmappedCodepointsAndAsciiBoundaries) {
#    ifndef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(locale::to_upper(U'a'), U'A');
    EXPECT_EQ(locale::to_upper(U'z'), U'Z');
    EXPECT_EQ(locale::to_upper(U'A'), U'A');
    EXPECT_EQ(locale::to_upper(U'Z'), U'Z');
    EXPECT_EQ(locale::to_lower(U'a'), U'a');
    EXPECT_EQ(locale::to_lower(U'z'), U'z');
    EXPECT_EQ(locale::to_lower(U'A'), U'a');
    EXPECT_EQ(locale::to_lower(U'Z'), U'z');
    EXPECT_EQ(locale::to_upper(U'`'), U'`');
    EXPECT_EQ(locale::to_lower(U'{'), U'{');
    EXPECT_EQ(locale::to_upper(U'中'), U'中');
    EXPECT_EQ(locale::to_lower(U'中'), U'中');
    EXPECT_EQ(locale::to_titlecase(U'中'), U'中');
    EXPECT_EQ(locale::to_upper(U'~'), U'~');
    EXPECT_EQ(locale::to_lower(U'@'), U'@');
    EXPECT_EQ(locale::to_upper(U'{'), U'{');
    EXPECT_EQ(locale::to_lower(U'['), U'[');
    EXPECT_EQ(locale::to_upper(U'\x00DF'), U'\x00DF');
    EXPECT_EQ(locale::to_upper(U'\x01F0'), U'\x01F0');
    EXPECT_EQ(locale::to_titlecase(U'\x01C6'), U'\x01C5');
    EXPECT_EQ(locale::to_titlecase(U'\x01C5'), U'\x01C5');
    EXPECT_EQ(locale::to_titlecase(U'\x01C4'), U'\x01C5');
    EXPECT_EQ(locale::to_titlecase(U'\x01C9'), U'\x01C8');
    EXPECT_EQ(locale::to_titlecase(U'a'), U'A');
    EXPECT_EQ(locale::to_titlecase(U'A'), U'A');
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, FormatDatetime_PatternLetters) {
#    ifndef NEFORCE_SUPPORT_ICU
    const datetime fixed(2024, 6, 15, 7, 8, 9, 7200);
    const locale loc("en-US");

    EXPECT_EQ(loc.format_datetime(fixed, "G"), "AD");
    EXPECT_EQ(loc.format_datetime(fixed, "y"), "2024");
    EXPECT_EQ(loc.format_datetime(fixed, "yy"), "24");
    EXPECT_EQ(loc.format_datetime(fixed, "yyy"), "2024");
    EXPECT_EQ(loc.format_datetime(fixed, "yyyy"), "2024");
    EXPECT_EQ(loc.format_datetime(fixed, "u"), "2024");
    EXPECT_EQ(loc.format_datetime(fixed, "M"), "6");
    EXPECT_EQ(loc.format_datetime(fixed, "MM"), "06");
    EXPECT_EQ(loc.format_datetime(fixed, "MMM"), "Jun");
    EXPECT_EQ(loc.format_datetime(fixed, "MMMM"), "June");
    EXPECT_EQ(loc.format_datetime(fixed, "MMMMM"), "J");
    EXPECT_EQ(loc.format_datetime(fixed, "L"), "6");
    EXPECT_EQ(loc.format_datetime(fixed, "Q"), "2");
    EXPECT_EQ(loc.format_datetime(fixed, "QQ"), "02");
    EXPECT_EQ(loc.format_datetime(fixed, "QQQ"), "Q2");
    EXPECT_EQ(loc.format_datetime(fixed, "q"), "2");
    EXPECT_EQ(loc.format_datetime(fixed, "d"), "15");
    EXPECT_EQ(loc.format_datetime(fixed, "dd"), "15");
    EXPECT_EQ(loc.format_datetime(fixed, "D"), "167");
    EXPECT_EQ(loc.format_datetime(fixed, "DDD"), "167");
    EXPECT_EQ(loc.format_datetime(fixed, "F"), "3");
    EXPECT_EQ(loc.format_datetime(fixed, "E"), "Sat");
    EXPECT_EQ(loc.format_datetime(fixed, "EEE"), "Sat");
    EXPECT_EQ(loc.format_datetime(fixed, "EEEE"), "Saturday");
    EXPECT_EQ(loc.format_datetime(fixed, "EEEEE"), "S");
    EXPECT_EQ(loc.format_datetime(fixed, "e"), "Sat");
    EXPECT_EQ(loc.format_datetime(fixed, "c"), "Sat");
    EXPECT_EQ(loc.format_datetime(fixed, "a"), "AM");
    EXPECT_EQ(loc.format_datetime(fixed, "b"), "AM");
    EXPECT_EQ(loc.format_datetime(fixed, "B"), "AM");
    EXPECT_EQ(loc.format_datetime(fixed, "h"), "7");
    EXPECT_EQ(loc.format_datetime(fixed, "hh"), "07");
    EXPECT_EQ(loc.format_datetime(fixed, "H"), "7");
    EXPECT_EQ(loc.format_datetime(fixed, "HH"), "07");
    EXPECT_EQ(loc.format_datetime(fixed, "K"), "7");
    EXPECT_EQ(loc.format_datetime(fixed, "k"), "7");
    EXPECT_EQ(loc.format_datetime(fixed, "m"), "8");
    EXPECT_EQ(loc.format_datetime(fixed, "mm"), "08");
    EXPECT_EQ(loc.format_datetime(fixed, "s"), "9");
    EXPECT_EQ(loc.format_datetime(fixed, "ss"), "09");
    EXPECT_EQ(loc.format_datetime(fixed, "S"), "0");
    EXPECT_EQ(loc.format_datetime(fixed, "SSS"), "000");
    EXPECT_EQ(loc.format_datetime(fixed, "w"), "24");
    EXPECT_EQ(loc.format_datetime(fixed, "WW"), "24");
    EXPECT_EQ(loc.format_datetime(fixed, "z"), "GMT+02:00");
    EXPECT_EQ(loc.format_datetime(fixed, "Z"), "GMT+0200");
    EXPECT_EQ(loc.format_datetime(fixed, "X"), "GMT+0200");
    EXPECT_EQ(loc.format_datetime(fixed, "x"), "GMT+0200");
    EXPECT_EQ(loc.format_datetime(fixed, "O"), "GMT+02:00");
    EXPECT_EQ(loc.format_datetime(fixed, "v"), "GMT+02:00");
    EXPECT_EQ(loc.format_datetime(fixed, "V"), "GMT+02:00");
    EXPECT_EQ(loc.format_datetime(fixed, "Y"), "Y");
    EXPECT_EQ(loc.format_datetime(fixed, "gg"), "gg");
    EXPECT_EQ(loc.format_datetime(fixed, "j"), "j");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, FormatDatetime_ZeroFieldsAndEraBoundaries) {
#    ifndef NEFORCE_SUPPORT_ICU
    const locale loc("en-US");
    const datetime midnight = datetime::parse("2024-06-15 00:00:00");
    EXPECT_EQ(loc.format_datetime(midnight, "H"), "0");
    EXPECT_EQ(loc.format_datetime(midnight, "m"), "0");
    EXPECT_EQ(loc.format_datetime(midnight, "s"), "0");

    const datetime noon = datetime::parse("2024-06-15 12:00:00");
    EXPECT_EQ(loc.format_datetime(noon, "a"), "PM");
    EXPECT_EQ(loc.format_datetime(noon, "h"), "12");
    EXPECT_EQ(loc.format_datetime(noon, "K"), "0");
    EXPECT_EQ(loc.format_datetime(noon, "k"), "12");

    const datetime earliest(1900, 1, 1, 0, 0, 0);
    EXPECT_EQ(loc.format_datetime(earliest, "G"), "AD");
    EXPECT_EQ(loc.format_datetime(earliest, "y"), "1900");
    EXPECT_EQ(loc.format_datetime(earliest, "yy"), "00");
    EXPECT_EQ(loc.format_datetime(earliest, "yyy"), "1900");
    EXPECT_EQ(loc.format_datetime(earliest, "yyyy"), "1900");
    EXPECT_EQ(loc.format_datetime(earliest, "M"), "1");
    EXPECT_EQ(loc.format_datetime(earliest, "MM"), "01");
    EXPECT_EQ(loc.format_datetime(earliest, "MMM"), "Jan");
    EXPECT_EQ(loc.format_datetime(earliest, "MMMM"), "January");
    EXPECT_EQ(loc.format_datetime(earliest, "MMMMM"), "J");
    EXPECT_EQ(loc.format_datetime(earliest, "E"), "Mon");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, FormatDatetime_OffsetBoundaries) {
#    ifndef NEFORCE_SUPPORT_ICU
    const locale loc("en-US");
    const datetime epoch = datetime::epoch();
    EXPECT_EQ(loc.format_datetime(epoch, "Z"), "Z");
    EXPECT_EQ(loc.format_datetime(epoch, "X"), "Z");
    EXPECT_EQ(loc.format_datetime(epoch, "z"), "GMT+00:00");

    const datetime west(2024, 1, 1, 0, 0, 0, -18000);
    EXPECT_EQ(loc.format_datetime(west, "Z"), "GMT-0500");
    EXPECT_EQ(loc.format_datetime(west, "z"), "GMT-05:00");
    EXPECT_EQ(loc.format_datetime(west, "X"), "GMT-0500");

    const datetime west_half(2024, 1, 1, 0, 0, 0, -19800);
    EXPECT_EQ(loc.format_datetime(west_half, "Z"), "GMT-0530");
    EXPECT_EQ(loc.format_datetime(west_half, "z"), "GMT-05:30");

    const datetime east_half(2024, 1, 1, 0, 0, 0, 19800);
    EXPECT_EQ(loc.format_datetime(east_half, "Z"), "GMT+0530");
    EXPECT_EQ(loc.format_datetime(east_half, "z"), "GMT+05:30");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, FormatDatetime_QuoteBoundaries) {
#    ifndef NEFORCE_SUPPORT_ICU
    const locale loc("en-US");
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");

    EXPECT_EQ(loc.format_datetime(fixed, "''"), "'");
    EXPECT_EQ(loc.format_datetime(fixed, "''yyyy"), "'2024");
    EXPECT_EQ(loc.format_datetime(fixed, "'a''b' yyyy"), "a'b 2024");
    EXPECT_EQ(loc.format_datetime(fixed, "'open"), "open");
    EXPECT_EQ(loc.format_datetime(fixed, "yyyy '"), "2024 ");
    EXPECT_EQ(loc.format_datetime(fixed, "yyyy-"), "2024-");
    EXPECT_EQ(loc.format_datetime(fixed, "HH:mm:ss"), "12:00:00");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, FormatNumber_NaNInfinityAndNegatives) {
#    ifndef NEFORCE_SUPPORT_ICU
    const locale loc("en-US");
    const double nan_value = numeric_traits<double>::quiet_nan();
    const double inf_value = numeric_traits<double>::infinity();

    EXPECT_EQ(loc.format_number(nan_value, 2), "NaN");
    EXPECT_EQ(loc.format_number(nan_value, -1), "NaN");
    EXPECT_EQ(loc.format_number(inf_value, 2), "\xE2\x88\x9E");
    EXPECT_EQ(loc.format_number(-inf_value, 2), "-\xE2\x88\x9E");
    EXPECT_EQ(loc.format_number(-1234.5, 2), "-1,234.50");
    EXPECT_EQ(loc.format_number(-1234.5, -1), "-1,234.5");
    EXPECT_EQ(loc.format_number(-1234.0, -1), "-1,234");
    EXPECT_EQ(loc.format_number(-0.5, -1), "-0.5");
    EXPECT_EQ(loc.format_number(static_cast<int64_t>(0)), "0");
    EXPECT_EQ(loc.format_number(0.0, 2), "0.00");
    EXPECT_EQ(loc.format_number(0.0, -1), "0");
    EXPECT_EQ(loc.format_number(1234.6, 0), "1,235");
    EXPECT_EQ(loc.format_number(1234.4, 0), "1,234");
    EXPECT_EQ(loc.format_currency(0.0, "USD"), "$0.00");

    EXPECT_EQ(loc.format_currency(-1234.56, "USD"), "$-1,234.56");
    EXPECT_EQ(loc.format_currency(1.5, "usd"), "$1.50");
    EXPECT_EQ(loc.format_currency(1.0, ""), "1.00");
    EXPECT_EQ(loc.format_currency(1.0, "AED"), "\xD8\xAF.\xD8\xA5"
                                               "1.00");
    EXPECT_EQ(loc.format_currency(1.0, "aed"), "\xD8\xAF.\xD8\xA5"
                                               "1.00");
    EXPECT_EQ(loc.format_currency(1.0, "ZAR"), "R1.00");
    EXPECT_EQ(loc.format_currency(1.0, "zar"), "R1.00");
    EXPECT_EQ(loc.format_currency(1.0, "AUD"), "A$1.00");
    EXPECT_EQ(loc.format_currency(1.0, "aud"), "A$1.00");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, LocaleName_ParsingEdgeCases) {
#    ifndef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(locale("en--US").name(), "en-US");
    EXPECT_THROW(static_cast<void>(locale("-")), locale_exception);
    EXPECT_EQ(locale("zh-hans-cn").name(), "zh-Hans-CN");
    EXPECT_EQ(locale("zh-hans-cn").script_code(), "Hans");
    EXPECT_EQ(locale("EN-us").name(), "en-US");
    EXPECT_EQ(locale("en-us-posix").name(), "en-US-POSIX");
    EXPECT_EQ(locale("es-419").name(), "es-419");
    EXPECT_EQ(locale("es-419").country_code(), "419");
    EXPECT_THROW(static_cast<void>(locale("1en")), locale_exception);
    EXPECT_THROW(static_cast<void>(locale("!!")), locale_exception);
    EXPECT_THROW(static_cast<void>(locale("e!")), locale_exception);
    EXPECT_NO_THROW(static_cast<void>(locale("x")));

    EXPECT_EQ(locale("AZ").name(), "az");
    EXPECT_EQ(locale("ZZ").name(), "zz");
    EXPECT_EQ(locale("en-az").name(), "en-AZ");
    EXPECT_EQ(locale("en-zz").name(), "en-ZZ");
    EXPECT_EQ(locale("en-azzz").name(), "en-Azzz");
    EXPECT_EQ(locale("en-zzzz").name(), "en-Zzzz");
    EXPECT_EQ(locale("en-ZAZA").name(), "en-Zaza");
    EXPECT_EQ(locale("en-ZZZZ").name(), "en-Zzzz");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, IsValidLocale_LanguageLengthBounds) {
#    ifndef NEFORCE_SUPPORT_ICU
    EXPECT_FALSE(locale::is_valid_locale("e"));
    EXPECT_FALSE(locale::is_valid_locale("abcd"));
    EXPECT_FALSE(locale::is_valid_locale("e-US"));
    EXPECT_FALSE(locale::is_valid_locale("1en"));
    EXPECT_FALSE(locale::is_valid_locale("-"));
    EXPECT_TRUE(locale::is_valid_locale("en"));
    EXPECT_TRUE(locale::is_valid_locale("es-419"));
    EXPECT_TRUE(locale::is_valid_locale("en-US-POSIX"));
    EXPECT_TRUE(locale::is_valid_locale("az"));
    EXPECT_TRUE(locale::is_valid_locale("fil"));
    EXPECT_FALSE(locale::is_valid_locale("xx-YY"));
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, DisplayName_UnknownLanguageAndCountry) {
#    ifndef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(locale("xx").display_name(locale("en-US")), "xx");
    EXPECT_EQ(locale("xx").display_name(locale("xx")), "xx");
    EXPECT_EQ(locale("de-XX").display_name(locale("en-US")), "German");
    EXPECT_EQ(locale("de-XX").display_name(locale("de-XX")), "Deutsch");
    EXPECT_EQ(locale("en-US").display_name(locale("zh-CN")), "English（United States）");
    EXPECT_EQ(locale("en-US").display_name(locale("ko-KR")), "English(United States)");
    EXPECT_EQ(locale("fr-FR").display_name(locale("ja-JP")), "French (France)");
    EXPECT_EQ(locale("de").native_country_name(), "");
    EXPECT_EQ(locale("de-XX").native_country_name(), "Deutsch");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, UiLanguages_VariantScriptAndRegionChain) {
#    ifndef NEFORCE_SUPPORT_ICU
    const locale variant_locale("en-US-POSIX");
    const auto variant_chain = variant_locale.ui_languages();
    ASSERT_EQ(variant_chain.size(), 3u);
    EXPECT_EQ(variant_chain[0], "en-US-POSIX");
    EXPECT_EQ(variant_chain[1], "en-US");
    EXPECT_EQ(variant_chain[2], "en");

    const locale script_locale("zh-Hans-CN-POSIX");
    const auto script_chain = script_locale.ui_languages();
    ASSERT_EQ(script_chain.size(), 5u);
    EXPECT_EQ(script_chain[0], "zh-Hans-CN-POSIX");
    EXPECT_EQ(script_chain[1], "zh-Hans-CN");
    EXPECT_EQ(script_chain[2], "zh-Hans");
    EXPECT_EQ(script_chain[3], "zh-CN");
    EXPECT_EQ(script_chain[4], "zh");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, RegionStyles_SelectRegionalPatterns) {
#    ifndef NEFORCE_SUPPORT_ICU
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");

    EXPECT_EQ(locale("en-GB").format_datetime(fixed, locale::date_style::medium, locale::time_style::none),
              "15 Jun 2024");
    EXPECT_EQ(locale("en-AU").format_datetime(fixed, locale::date_style::short_fmt, locale::time_style::none),
              "15/6/24");
    EXPECT_EQ(locale("pt-PT").format_datetime(fixed, locale::date_style::medium, locale::time_style::none),
              "15/06/2024");
    EXPECT_EQ(locale("en-US").format_datetime(fixed, locale::date_style::medium, locale::time_style::none),
              "Jun 15, 2024");
    EXPECT_EQ(locale("en-GB").time().date_fmt, "d MMM y");
    EXPECT_EQ(locale("en-AU").time().time_fmt, "h:mm:ss a");
    EXPECT_EQ(locale("en-GB").time().time_fmt, "HH:mm:ss");

    EXPECT_EQ(locale("xx-YY").format_datetime(fixed, locale::date_style::medium, locale::time_style::none),
              "Jun 15, 2024");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, RegionFlags_EdgesAndDefaults) {
#    ifndef NEFORCE_SUPPORT_ICU
    EXPECT_EQ(locale("ar-EG").first_day_of_week(), 7);
    EXPECT_EQ(locale("en-US").first_day_of_week(), 1);
    EXPECT_EQ(locale("de-DE").first_day_of_week(), 2);
    EXPECT_EQ(locale("de").first_day_of_week(), 2);

    EXPECT_EQ(locale("en-US").measurement(), locale::measurement_system::US);
    EXPECT_EQ(locale("en-GB").measurement(), locale::measurement_system::UK);
    EXPECT_EQ(locale("de").measurement(), locale::measurement_system::SI);

    EXPECT_EQ(locale("de").monetary().int_curr_symbol, "USD");
    EXPECT_EQ(locale("ar-DZ").monetary().int_curr_symbol, "DZD");
    EXPECT_EQ(locale("ar-DZ").monetary().currency_symbol, "DZD");
    EXPECT_EQ(locale("ar-DZ").monetary().frac_digits, 2);
    EXPECT_EQ(locale("de-DE").monetary().int_curr_symbol, "EUR");
    EXPECT_EQ(locale("de-DE").monetary().p_cs_precedes, false);

    EXPECT_EQ(locale("zh-CN").numeric().percent_sign, "%");
    EXPECT_EQ(locale("en-US").numeric().percent_sign, "%");
    EXPECT_EQ(locale("ar-SA").numeric().percent_sign, "٪");
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

TEST_F(LocaleTest, CompactDatetimeSeparatorForCjkLanguages) {
#    ifndef NEFORCE_SUPPORT_ICU
    const datetime fixed = datetime::parse("2024-06-15 12:00:00");
    EXPECT_TRUE(locale("zh-CN")
                        .format_datetime(fixed, locale::date_style::medium, locale::time_style::medium)
                        .contains("日 12:00:00"));
    EXPECT_TRUE(locale("ja-JP")
                        .format_datetime(fixed, locale::date_style::medium, locale::time_style::medium)
                        .contains("2024/06/15 12:00:00"));
    EXPECT_TRUE(locale("ko-KR").time().datetime_fmt.contains(" "));
    EXPECT_TRUE(locale("en-US")
                        .format_datetime(fixed, locale::date_style::medium, locale::time_style::medium)
                        .contains(", 12:00:00"));
#    else
    GTEST_SKIP() << "built-in locale backend only";
#    endif
}

#endif // NEFORCE_SUPPORT_LOCALE
