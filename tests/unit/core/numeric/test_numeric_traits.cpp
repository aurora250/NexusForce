#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#include <limits>
using namespace neforce;

template <typename T>
class NumericTraitsConsistencyTest : public ::testing::Test {
protected:
    using Traits = numeric_traits<T>;
    using StdLimits = std::numeric_limits<T>;
};

using TestTypes = ::testing::Types<
#if defined(NEFORCE_STANDARD_20) && !defined(NEFORCE_PLATFORM_BSD_LIKE)
        char8_t,
#endif
        char16_t, char32_t, wchar_t, bool, char, int8_t, int16_t, int32_t, int64_t, uint8_t, uint16_t, uint32_t,
        uint64_t, long long, unsigned long long, float32_t, float64_t, decimal_t>;

TYPED_TEST_SUITE(NumericTraitsConsistencyTest, TestTypes);

TYPED_TEST(NumericTraitsConsistencyTest, IsSpecialized) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_specialized == StdLimits::is_specialized, "is_specialized mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MinValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::min() == StdLimits::min(), "min mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MaxValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::max() == StdLimits::max(), "max mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, LowestValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::lowest() == StdLimits::lowest(), "lowest mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, EpsilonValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::epsilon() == StdLimits::epsilon(), "epsilon mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, RoundErrorValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::round_error() == StdLimits::round_error(), "round_error mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, DenormMinValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::denorm_min() == StdLimits::denorm_min(), "denorm_min mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, InfinityValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::infinity() == StdLimits::infinity(), "infinity mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, QuietNaNValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
#ifdef NEFORCE_STANDARD_17
    if constexpr (is_floating_point_v<TypeParam>) {
        static_assert(_NEFORCE is_nan(Traits::quiet_nan()) && _NEFORCE is_nan(StdLimits::quiet_NaN()),
                      "quiet_NaN mismatch");
    } else {
        static_assert(Traits::quiet_nan() == StdLimits::quiet_NaN(), "quiet_NaN mismatch");
    }
#else
    GTEST_SKIP() << "skip under C++17";
#endif
}

TYPED_TEST(NumericTraitsConsistencyTest, SignalingNaNValue) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
#ifdef NEFORCE_STANDARD_17
    if constexpr (is_floating_point_v<TypeParam>) {
        static_assert(_NEFORCE is_nan(Traits::quiet_nan()) && _NEFORCE is_nan(StdLimits::quiet_NaN()),
                      "signaling_NaN mismatch");
    } else {
        static_assert(Traits::quiet_nan() == StdLimits::quiet_NaN(), "signaling_NaN mismatch");
    }
#else
    GTEST_SKIP() << "skip under C++17";
#endif
}

TYPED_TEST(NumericTraitsConsistencyTest, IsInteger) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_integer == StdLimits::is_integer, "is_integer mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, IsSigned) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_signed == StdLimits::is_signed, "is_signed mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, IsExact) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_exact == StdLimits::is_exact, "is_exact mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, IsBounded) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_bounded == StdLimits::is_bounded, "is_bounded mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, IsModulo) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_modulo == StdLimits::is_modulo, "is_modulo mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, Radix) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::radix == StdLimits::radix, "radix mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, Digits) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::digits == StdLimits::digits, "digits mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, Digits10) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::digits10 == StdLimits::digits10, "digits10 mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MaxDigits10) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::max_digits10 == StdLimits::max_digits10, "max_digits10 mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MaxExponent) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::max_exponent == StdLimits::max_exponent, "max_exponent mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MaxExponent10) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::max_exponent10 == StdLimits::max_exponent10, "max_exponent10 mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MinExponent) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::min_exponent == StdLimits::min_exponent, "min_exponent mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, MinExponent10) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::min_exponent10 == StdLimits::min_exponent10, "min_exponent10 mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, HasInfinity) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::has_infinity == StdLimits::has_infinity, "has_infinity mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, HasQuietNaN) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::has_quiet_nan == StdLimits::has_quiet_NaN, "has_quiet_NaN mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, HasSignalingNaN) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::has_signaling_nan == StdLimits::has_signaling_NaN, "has_signaling_NaN mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, IsIec559) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::is_iec559 == StdLimits::is_iec559, "is_iec559 mismatch");
}

/// @warning traps is complex in different environment, ignored temp
// TYPED_TEST(NumericTraitsConsistencyTest, Traps) {
//     using Traits = typename TestFixture::Traits;
//     using StdLimits = typename TestFixture::StdLimits;
//     static_assert(Traits::traps == StdLimits::traps, "traps mismatch");
// }

TYPED_TEST(NumericTraitsConsistencyTest, HasDenorm) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(static_cast<int>(Traits::has_denorm) == static_cast<int>(StdLimits::has_denorm),
                  "has_denorm mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, RoundStyle) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(static_cast<int>(Traits::round_style) == static_cast<int>(StdLimits::round_style),
                  "round_style mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, HasDenormLoss) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::has_denorm_loss == StdLimits::has_denorm_loss, "has_denorm_loss mismatch");
}

TYPED_TEST(NumericTraitsConsistencyTest, TinynessBefore) {
    using Traits = typename TestFixture::Traits;
    using StdLimits = typename TestFixture::StdLimits;
    static_assert(Traits::tinyness_before == StdLimits::tinyness_before, "tinyness_before mismatch");
}

class Float32TraitsTest : public ::testing::Test {};
class Float64TraitsTest : public ::testing::Test {};

TEST_F(Float32TraitsTest, MaxDigits10) {
    static_assert(numeric_traits<float32_t>::max_digits10 == std::numeric_limits<float32_t>::max_digits10,
                  "max_digits10 mismatch");
}

TEST_F(Float32TraitsTest, MaxExponent) {
    static_assert(numeric_traits<float32_t>::max_exponent == std::numeric_limits<float32_t>::max_exponent,
                  "max_exponent mismatch");
}

TEST_F(Float32TraitsTest, MaxExponent10) {
    static_assert(numeric_traits<float32_t>::max_exponent10 == std::numeric_limits<float32_t>::max_exponent10,
                  "max_exponent10 mismatch");
}

TEST_F(Float32TraitsTest, MinExponent) {
    static_assert(numeric_traits<float32_t>::min_exponent == std::numeric_limits<float32_t>::min_exponent,
                  "min_exponent mismatch");
}

TEST_F(Float32TraitsTest, MinExponent10) {
    static_assert(numeric_traits<float32_t>::min_exponent10 == std::numeric_limits<float32_t>::min_exponent10,
                  "min_exponent10 mismatch");
}

TEST_F(Float32TraitsTest, HasDenorm) {
    static_assert(static_cast<int>(numeric_traits<float32_t>::has_denorm) ==
                          static_cast<int>(std::numeric_limits<float32_t>::has_denorm),
                  "has_denorm mismatch");
}

TEST_F(Float32TraitsTest, RoundStyle) {
    static_assert(static_cast<int>(numeric_traits<float32_t>::round_style) ==
                          static_cast<int>(std::numeric_limits<float32_t>::round_style),
                  "round_style mismatch");
}

TEST_F(Float32TraitsTest, HasDenormLoss) {
    static_assert(numeric_traits<float32_t>::has_denorm_loss == std::numeric_limits<float32_t>::has_denorm_loss,
                  "has_denorm_loss mismatch");
}

TEST_F(Float32TraitsTest, TinynessBefore) {
    static_assert(numeric_traits<float32_t>::tinyness_before == std::numeric_limits<float32_t>::tinyness_before,
                  "tinyness_before mismatch");
}

TEST_F(Float64TraitsTest, MaxDigits10) {
    static_assert(numeric_traits<float64_t>::max_digits10 == std::numeric_limits<float64_t>::max_digits10,
                  "max_digits10 mismatch");
}

TEST_F(Float64TraitsTest, MaxExponent) {
    static_assert(numeric_traits<float64_t>::max_exponent == std::numeric_limits<float64_t>::max_exponent,
                  "max_exponent mismatch");
}

TEST_F(Float64TraitsTest, MaxExponent10) {
    static_assert(numeric_traits<float64_t>::max_exponent10 == std::numeric_limits<float64_t>::max_exponent10,
                  "max_exponent10 mismatch");
}

TEST_F(Float64TraitsTest, MinExponent) {
    static_assert(numeric_traits<float64_t>::min_exponent == std::numeric_limits<float64_t>::min_exponent,
                  "min_exponent mismatch");
}

TEST_F(Float64TraitsTest, MinExponent10) {
    static_assert(numeric_traits<float64_t>::min_exponent10 == std::numeric_limits<float64_t>::min_exponent10,
                  "min_exponent10 mismatch");
}

TEST_F(Float64TraitsTest, HasDenorm) {
    static_assert(static_cast<int>(numeric_traits<float64_t>::has_denorm) ==
                          static_cast<int>(std::numeric_limits<float64_t>::has_denorm),
                  "has_denorm mismatch");
}

TEST_F(Float64TraitsTest, RoundStyle) {
    static_assert(static_cast<int>(numeric_traits<float64_t>::round_style) ==
                          static_cast<int>(std::numeric_limits<float64_t>::round_style),
                  "round_style mismatch");
}

TEST_F(Float64TraitsTest, HasDenormLoss) {
    static_assert(numeric_traits<float64_t>::has_denorm_loss == std::numeric_limits<float64_t>::has_denorm_loss,
                  "has_denorm_loss mismatch");
}

TEST_F(Float64TraitsTest, TinynessBefore) {
    static_assert(numeric_traits<float64_t>::tinyness_before == std::numeric_limits<float64_t>::tinyness_before,
                  "tinyness_before mismatch");
}

class Float32PosiNegaTest : public ::testing::Test {};

TEST_F(Float32PosiNegaTest, MinPosiMatchesMin) {
    static_assert(numeric_traits<float32_t>::min_posi() == numeric_traits<float32_t>::min(), "min_posi mismatch");
}

TEST_F(Float32PosiNegaTest, MaxPosiMatchesMax) {
    static_assert(numeric_traits<float32_t>::max_posi() == numeric_traits<float32_t>::max(), "max_posi mismatch");
}

TEST_F(Float32PosiNegaTest, MinNegaMatchesLowest) {
    static_assert(numeric_traits<float32_t>::min_nega() == numeric_traits<float32_t>::lowest(), "min_nega mismatch");
}

TEST_F(Float32PosiNegaTest, MaxNegaIsNegativeSmall) {
    static_assert(numeric_traits<float32_t>::max_nega() <= 0.0F, "max_nega should be <= 0");
    static_assert(numeric_traits<float32_t>::max_nega() > -1.0F, "max_nega should be > -1");
}

class Float64PosiNegaTest : public ::testing::Test {};

TEST_F(Float64PosiNegaTest, MinPosiMatchesMin) {
    static_assert(numeric_traits<float64_t>::min_posi() == numeric_traits<float64_t>::min(), "min_posi mismatch");
}

TEST_F(Float64PosiNegaTest, MaxPosiMatchesMax) {
    static_assert(numeric_traits<float64_t>::max_posi() == numeric_traits<float64_t>::max(), "max_posi mismatch");
}

TEST_F(Float64PosiNegaTest, MinNegaMatchesLowest) {
    static_assert(numeric_traits<float64_t>::min_nega() == numeric_traits<float64_t>::lowest(), "min_nega mismatch");
}

TEST_F(Float64PosiNegaTest, MaxNegaIsNegativeSmall) {
    static_assert(numeric_traits<float64_t>::max_nega() <= 0.0, "max_nega should be <= 0");
    static_assert(numeric_traits<float64_t>::max_nega() > -1.0, "max_nega should be > -1");
}

class DecimalPosiNegaTest : public ::testing::Test {};

TEST_F(DecimalPosiNegaTest, MinPosiMatchesMin) {
    static_assert(static_cast<double>(numeric_traits<decimal_t>::min_posi()) ==
                          static_cast<double>(numeric_traits<decimal_t>::min()),
                  "min_posi mismatch");
}

TEST_F(DecimalPosiNegaTest, MaxPosiMatchesMax) {
    static_assert(static_cast<double>(numeric_traits<decimal_t>::max_posi()) ==
                          static_cast<double>(numeric_traits<decimal_t>::max()),
                  "max_posi mismatch");
}

TEST_F(DecimalPosiNegaTest, MinNegaMatchesLowest) {
    static_assert(static_cast<double>(numeric_traits<decimal_t>::min_nega()) ==
                          static_cast<double>(numeric_traits<decimal_t>::lowest()),
                  "min_nega mismatch");
}

TEST_F(DecimalPosiNegaTest, MaxNegaIsNegativeSmall) {
    static_assert(static_cast<double>(numeric_traits<decimal_t>::max_nega()) <= 0.0, "max_nega should be <= 0");
    static_assert(static_cast<double>(numeric_traits<decimal_t>::max_nega()) > -1.0, "max_nega should be > -1");
}

class LongLongConsistencyTest : public ::testing::Test {};

TEST_F(LongLongConsistencyTest, MatchesInt64) {
    static_assert(numeric_traits<long long>::min() == numeric_traits<int64_t>::min(), "min mismatch");
    static_assert(numeric_traits<long long>::max() == numeric_traits<int64_t>::max(), "max mismatch");
    static_assert(numeric_traits<long long>::digits == numeric_traits<int64_t>::digits, "digits mismatch");
    static_assert(numeric_traits<long long>::is_signed == numeric_traits<int64_t>::is_signed, "is_signed mismatch");
}

class UnsignedLongLongConsistencyTest : public ::testing::Test {};

TEST_F(UnsignedLongLongConsistencyTest, MatchesUint64) {
    static_assert(numeric_traits<unsigned long long>::min() == numeric_traits<uint64_t>::min(), "min mismatch");
    static_assert(numeric_traits<unsigned long long>::max() == numeric_traits<uint64_t>::max(), "max mismatch");
    static_assert(numeric_traits<unsigned long long>::digits == numeric_traits<uint64_t>::digits, "digits mismatch");
    static_assert(numeric_traits<unsigned long long>::is_signed == numeric_traits<uint64_t>::is_signed,
                  "is_signed mismatch");
}

class SignedInt32RangeTest : public ::testing::Test {};

TEST_F(SignedInt32RangeTest, MinBoundary) {
    static_assert(numeric_traits<int32_t>::min() == std::numeric_limits<int32_t>::min(), "min mismatch");
}

TEST_F(SignedInt32RangeTest, MaxBoundary) {
    static_assert(numeric_traits<int32_t>::max() == std::numeric_limits<int32_t>::max(), "max mismatch");
}

class UnsignedInt64RangeTest : public ::testing::Test {};

TEST_F(UnsignedInt64RangeTest, MinBoundary) {
    static_assert(numeric_traits<uint64_t>::min() == std::numeric_limits<uint64_t>::min(), "min mismatch");
}

TEST_F(UnsignedInt64RangeTest, MaxBoundary) {
    static_assert(numeric_traits<uint64_t>::max() == std::numeric_limits<uint64_t>::max(), "max mismatch");
}


TEST(NumericTraitsTest, Uint128Traits) {
    EXPECT_TRUE(numeric_traits<uint128_t>::is_specialized);
    EXPECT_FALSE(numeric_traits<uint128_t>::is_signed);
    EXPECT_TRUE(numeric_traits<uint128_t>::is_integer);
    EXPECT_EQ(numeric_traits<uint128_t>::min(), uint128_t(0));
    EXPECT_EQ(numeric_traits<uint128_t>::max(), uint128_t::max());
}

TEST(NumericTraitsTest, Int128Traits) {
    EXPECT_TRUE(numeric_traits<int128_t>::is_specialized);
    EXPECT_TRUE(numeric_traits<int128_t>::is_signed);
    EXPECT_TRUE(numeric_traits<int128_t>::is_integer);
    EXPECT_EQ(numeric_traits<int128_t>::min(), int128_t::min());
    EXPECT_EQ(numeric_traits<int128_t>::max(), int128_t::max());
    EXPECT_EQ(numeric_traits<int128_t>::lowest(), int128_t::min());
}


TEST(MakeSignedUnsignedTest, Transformations) {
    using s = make_signed<uint128_t>::type;
    using u = make_unsigned<int128_t>::type;
    EXPECT_TRUE((is_same_v<s, int128_t>) );
    EXPECT_TRUE((is_same_v<u, uint128_t>) );
}

TEST(CrossTypeTest, Uint128ToInt128Assignment) {
    uint128_t u(0x7FFFFFFF, 0x12345678);
    int128_t s;
    s = u;
    EXPECT_EQ(s.hi, u.hi);
    EXPECT_EQ(s.lo, u.lo);
}

TEST(CrossTypeTest, ArithmeticMixedSign) {
    int128_t a(-10);
    uint128_t b(5);
    int128_t c = a + b.to_int128();
    EXPECT_EQ(c, int128_t(-5));
}

class ConstVolatileSpecializationTest : public ::testing::Test {};

TEST_F(ConstVolatileSpecializationTest, ConstInt32Matches) {
    static_assert(numeric_traits<const int32_t>::max() == std::numeric_limits<int32_t>::max(), "max mismatch");
    static_assert(numeric_traits<const int32_t>::min() == std::numeric_limits<int32_t>::min(), "min mismatch");
}

TEST_F(ConstVolatileSpecializationTest, VolatileFloat64Matches) {
    static_assert(numeric_traits<volatile float64_t>::epsilon() == std::numeric_limits<float64_t>::epsilon(),
                  "epsilon mismatch");
}

TEST_F(ConstVolatileSpecializationTest, ConstVolatileUint16Matches) {
    static_assert(numeric_traits<const volatile uint16_t>::max() == std::numeric_limits<uint16_t>::max(),
                  "max mismatch");
}

class WCharTComparisonTest : public ::testing::Test {};

TEST_F(WCharTComparisonTest, MinMaxDigits) {
    static_assert(numeric_traits<wchar_t>::min() == std::numeric_limits<wchar_t>::min(), "min mismatch");
    static_assert(numeric_traits<wchar_t>::max() == std::numeric_limits<wchar_t>::max(), "max mismatch");
    static_assert(numeric_traits<wchar_t>::digits == std::numeric_limits<wchar_t>::digits, "digits mismatch");
}

class BoolTypeSpecialTest : public ::testing::Test {};

TEST_F(BoolTypeSpecialTest, BooleanTraitsConsistency) {
    static_assert(numeric_traits<bool>::is_signed == std::numeric_limits<bool>::is_signed, "is_signed mismatch");
    static_assert(numeric_traits<bool>::is_integer == std::numeric_limits<bool>::is_integer, "is_integer mismatch");
    static_assert(numeric_traits<bool>::is_exact == std::numeric_limits<bool>::is_exact, "is_exact mismatch");
}
