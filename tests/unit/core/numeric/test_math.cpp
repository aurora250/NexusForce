#include <NeForce/core/numeric/math.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    void verify_safe_truncate_limits() {
        constexpr T upper = static_cast<T>(9223372036854775808.0L);
        constexpr T lower = static_cast<T>(-9223372036854775808.0L);
        EXPECT_EQ(safe_truncate(upper), 0);
        EXPECT_EQ(safe_truncate(lower), numeric_traits<int64_t>::min());
    }

    template <typename T>
    void verify_absolute_negative_zero() {
        EXPECT_FALSE(neforce::signbit(absolute(-T(0))));
        EXPECT_FALSE(neforce::signbit(absolute(T(0))));
    }

    template <typename T>
    void verify_rounding_boundaries() {
        const T zero = T(0);
        const T negative_zero = -T(0);
        EXPECT_FALSE(neforce::signbit(neforce::floor(zero)));
        EXPECT_FALSE(neforce::signbit(neforce::floor(negative_zero)));
        EXPECT_FALSE(neforce::signbit(neforce::ceil(zero)));
        EXPECT_FALSE(neforce::signbit(neforce::ceil(negative_zero)));
        EXPECT_FALSE(neforce::signbit(round_bit(zero, 0)));

        const T two_pow_64 = static_cast<T>(numeric_traits<uint64_t>::max());
        EXPECT_EQ(neforce::floor(two_pow_64), two_pow_64);
        EXPECT_EQ(neforce::floor(-two_pow_64), -two_pow_64);
        EXPECT_EQ(neforce::ceil(two_pow_64), two_pow_64);
        EXPECT_EQ(neforce::ceil(-two_pow_64), -two_pow_64);

        const T epsilon = constants::machine_epsilon_v<T>;
        EXPECT_EQ(neforce::floor(-epsilon), T(-1));
        EXPECT_EQ(neforce::ceil(epsilon), T(1));
        EXPECT_FALSE(is_even_integer(T(2) * epsilon));
    }

    template <typename T>
    void verify_nonfinite_rounding() {
        const T nan = numeric_traits<T>::quiet_nan();
        const T infinity = numeric_traits<T>::infinity();
        EXPECT_TRUE(is_nan(neforce::floor(nan)));
        EXPECT_TRUE(is_infinity(neforce::floor(infinity)));
        EXPECT_TRUE(is_infinity(neforce::floor(-infinity)));
        EXPECT_TRUE(is_nan(neforce::ceil(nan)));
        EXPECT_TRUE(is_infinity(neforce::ceil(infinity)));
        EXPECT_TRUE(is_infinity(neforce::ceil(-infinity)));
        EXPECT_TRUE(is_nan(neforce::round(nan)));
        EXPECT_TRUE(is_infinity(neforce::round(infinity)));
        EXPECT_TRUE(is_infinity(neforce::round(-infinity)));
        EXPECT_TRUE(is_nan(truncate(nan)));
        EXPECT_TRUE(is_infinity(truncate(infinity)));
        EXPECT_TRUE(is_infinity(truncate(-infinity)));
    }

    template <typename T>
    void verify_nonfinite_remainders() {
        const T nan = numeric_traits<T>::quiet_nan();
        const T infinity = numeric_traits<T>::infinity();
        EXPECT_TRUE(is_nan(neforce::mod(infinity, T(2))));
        EXPECT_TRUE(is_nan(neforce::mod(T(2), infinity)));
        EXPECT_TRUE(is_nan(neforce::mod(infinity, infinity)));
        EXPECT_TRUE(is_nan(neforce::remainder(infinity, T(2))));
        EXPECT_TRUE(is_nan(neforce::remainder(T(2), infinity)));
        EXPECT_TRUE(is_nan(neforce::remainder(T(2), nan)));
    }

    template <typename T>
    void verify_log_factorial_table_boundary() {
        EXPECT_EQ(logarithm_factorial<T>(32), constants::logarithm_factorial_table<T>::value[32]);
    }
} // namespace


TEST(SafeTruncTest, NormalValues) {
    EXPECT_EQ(safe_truncate(0.0L), 0);
    EXPECT_EQ(safe_truncate(42.9L), 42);
    EXPECT_EQ(safe_truncate(-42.9L), -42);
    EXPECT_EQ(safe_truncate(1.0L), 1);
    EXPECT_EQ(safe_truncate(-1.0L), -1);
}

TEST(SafeTruncTest, SpecialFloats) {
    EXPECT_EQ(safe_truncate(numeric_traits<decimal_t>::quiet_nan()), 0);
    EXPECT_EQ(safe_truncate(numeric_traits<decimal_t>::infinity()), 0);
    EXPECT_EQ(safe_truncate(-numeric_traits<decimal_t>::infinity()), 0);
}

TEST(SafeDecimalToUint64Test, NormalValues) {
    EXPECT_EQ(safe_decimal_to_uint64(0.0L), 0ULL);
    EXPECT_EQ(safe_decimal_to_uint64(42.0L), 42ULL);
    EXPECT_EQ(safe_decimal_to_uint64(1e18L), 1000000000000000000ULL);
}

TEST(SafeDecimalToUint64Test, BoundaryValues) {
    constexpr decimal_t TWO_POW_63 = 9223372036854775808.0L;
    EXPECT_EQ(safe_decimal_to_uint64(TWO_POW_63), 9223372036854775808ULL);
}

TEST(FibonacciTest, PrecomputedValues) {
    EXPECT_EQ(fibonacci(0), 0);
    EXPECT_EQ(fibonacci(1), 1);
    EXPECT_EQ(fibonacci(2), 1);
    EXPECT_EQ(fibonacci(3), 2);
    EXPECT_EQ(fibonacci(4), 3);
    EXPECT_EQ(fibonacci(5), 5);
    EXPECT_EQ(fibonacci(10), 55);
    EXPECT_EQ(fibonacci(20), 6765);
}

TEST(FibonacciTest, BeyondPrecomputed) {
    uint64_t f49 = fibonacci(49);
    uint64_t f50 = fibonacci(50);
    uint64_t f51 = fibonacci(51);
    EXPECT_EQ(f51, f49 + f50);
    EXPECT_EQ(fibonacci(52), f50 + f51);
}

TEST(LeonardoTest, Values) {
    EXPECT_EQ(leonardo(0), 2 * fibonacci(1) - 1);
    EXPECT_EQ(leonardo(1), 2 * fibonacci(2) - 1);
    EXPECT_EQ(leonardo(2), 2 * fibonacci(3) - 1);
    EXPECT_EQ(leonardo(10), 2 * fibonacci(11) - 1);
}

TEST(Angular2RadianTest, Conversion) {
    EXPECT_DOUBLE_EQ(static_cast<double>(angular2radian(180.0L)), 3.14159265358979323846);
    EXPECT_DOUBLE_EQ(static_cast<double>(angular2radian(0.0L)), 0.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(angular2radian(90.0L)), 1.57079632679489661923);
}

TEST(Radian2AngularTest, Conversion) {
    EXPECT_DOUBLE_EQ(static_cast<double>(radian2angular(constants::pi)), 180.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(radian2angular(0.0L)), 0.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(radian2angular(constants::pi / 2)), 90.0);
}

TEST(AbsoluteTest, Signed) {
    EXPECT_EQ(absolute(-5), 5);
    EXPECT_EQ(absolute(5), 5);
    EXPECT_EQ(absolute(0), 0);
    EXPECT_EQ(absolute(-0.5L), 0.5L);
    EXPECT_EQ(absolute(0.5L), 0.5L);
}

TEST(AbsoluteTest, Unsigned) {
    EXPECT_EQ(absolute(5u), 5u);
    EXPECT_EQ(absolute(0u), 0u);
}

TEST(SumTest, SingleArgument) {
    EXPECT_EQ(sum(42), 42);
    EXPECT_EQ(sum(3.14L), 3.14L);
}

TEST(SumTest, MultipleArguments) {
    EXPECT_EQ(sum(1, 2, 3, 4), 10);
    EXPECT_EQ(sum(1.5, 2.5, 3.0), 7.0);
}

TEST(AverageTest, MultipleArguments) {
    EXPECT_DOUBLE_EQ(static_cast<double>(average(1.0L, 2.0L, 3.0L)), 2.0);
    EXPECT_EQ(average(2, 4, 6, 8), 5);
}

TEST(SignTest, Values) {
    EXPECT_EQ(sign(10), 1);
    EXPECT_EQ(sign(-10), -1);
    EXPECT_EQ(sign(0), 0);
    EXPECT_EQ(sign(0.0L), 0);
    EXPECT_EQ(sign(-0.5L), -1);
}

TEST(GcdTest, PositiveNumbers) {
    EXPECT_EQ(gcd(48, 18), 6);
    EXPECT_EQ(gcd(101, 103), 1);
    EXPECT_EQ(gcd(0, 5), 5);
    EXPECT_EQ(gcd(5, 0), 5);
}

TEST(GcdTest, NegativeNumbers) {
    EXPECT_EQ(gcd(-48, 18), 6);
    EXPECT_EQ(gcd(48, -18), 6);
    EXPECT_EQ(gcd(-48, -18), 6);
}

TEST(LcmTest, Basic) {
    EXPECT_EQ(lcm(4, 6), 12);
    EXPECT_EQ(lcm(21, 6), 42);
    EXPECT_EQ(lcm(1, 5), 5);
}

TEST(LcmTest, ZeroInput) {
    EXPECT_EQ(lcm(0, 5), 0);
    EXPECT_EQ(lcm(5, 0), 0);
}


TEST(ModTest, FloatingPoint) {
    EXPECT_DOUBLE_EQ(mod(5.5, 2.0), 1.5);
    EXPECT_DOUBLE_EQ(mod(5.0, 2.0), 1.0);
    EXPECT_THROW(ignore = mod<float64_t>(1.0, 0.0), math_exception);
    EXPECT_TRUE(is_nan(mod<float64_t>(numeric_traits<float64_t>::quiet_nan(), 1.0)));
    EXPECT_TRUE(is_nan(mod<float64_t>(1.0, numeric_traits<float64_t>::quiet_nan())));
    EXPECT_TRUE(is_nan(mod<float64_t>(numeric_traits<float64_t>::infinity(), 1.0)));
}

TEST(ModTest, Integral) {
    EXPECT_EQ(mod(7, 3), 1);
    EXPECT_EQ(mod(-7, 3), -1);
    EXPECT_THROW(ignore = mod(1, 0), math_exception);
}

TEST(PowerTest, IntegerBase) {
    EXPECT_EQ(power(2, 0), 1);
    EXPECT_EQ(power(2, 1), 2);
    EXPECT_EQ(power(2, 10), 1024);
    EXPECT_EQ(power(3, 5), 243);
}

TEST(PowerTest, FloatingBase) {
    EXPECT_DOUBLE_EQ(static_cast<double>(power(2.0L, 10)), 1024.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(power(0.5L, 2)), 0.25);
}

TEST(ExponentialTest, IntegerExponents) {
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential(0)), 1.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential(1)), static_cast<double>(constants::e));
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential(2)), static_cast<double>(constants::e * constants::e));
}

TEST(LogarithmETest, SpecialValues) {
    EXPECT_DOUBLE_EQ(static_cast<double>(logarithm_e(1.0L)), 0.0);
    EXPECT_TRUE(is_nan(logarithm_e(-1.0L)));
    EXPECT_TRUE(is_infinity(logarithm_e(0.0L)) && logarithm_e(0.0L) < 0);
    EXPECT_TRUE(is_nan(logarithm_e(numeric_traits<decimal_t>::quiet_nan())));
}

TEST(LogarithmETest, KnownValues) {
    decimal_t e = constants::e;
    EXPECT_NEAR(static_cast<double>(logarithm_e(e)), 1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm_e(e * e)), 2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm_e(2.0L)), 0.6931471805599453094, 1e-12);
}

TEST(LogarithmTest, Base10) {
    EXPECT_NEAR(static_cast<double>(logarithm(100.0L, 10)), 2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm(1000.0L, 10)), 3.0, 1e-12);
}

TEST(LogarithmTest, Base2) {
    EXPECT_NEAR(static_cast<double>(logarithm_2(8.0L)), 3.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm_2(1.0L)), 0.0, 1e-12);
}

TEST(LogarithmTest, Base10Wrapper) {
    EXPECT_NEAR(static_cast<double>(logarithm_10(100.0L)), 2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm_10(1.0L)), 0.0, 1e-12);
}

TEST(SquareRootTest, Normal) {
    EXPECT_NEAR(static_cast<double>(square_root(4.0L)), 2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(square_root(2.0L)), 1.4142135623730950488, 1e-12);
}

TEST(SquareRootTest, EdgeCases) {
    EXPECT_EQ(square_root(0.0L), 0.0L);
    EXPECT_TRUE(is_nan(square_root(-1.0L)));
    EXPECT_TRUE(is_nan(square_root(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_infinity(square_root(numeric_traits<decimal_t>::infinity())));
}

TEST(SquareRootTest, AccuracyAcrossMagnitudes) {
    const decimal_t values[] = {1e-300L, 1e-10L, 0.5L, 2.0L, 3.0L, 1e10L, 1e300L};
    for (const decimal_t value: values) {
        const decimal_t root = square_root(value);
        EXPECT_NEAR(static_cast<double>(root * root) / static_cast<double>(value), 1.0, 1e-14);
    }
    EXPECT_NEAR(static_cast<double>(square_root(1e-300L) * square_root(1e300L)), 1.0, 1e-12);
}

TEST(SquareRootTest, HonoursPreciseArgument) {
    EXPECT_NEAR(static_cast<double>(square_root(2.0L, constants::loose_tolerance)), 1.4142135623730950488, 1e-8);
}

TEST(PowerOfTwoTest, IntegerExponents) {
    EXPECT_DOUBLE_EQ(static_cast<double>(power2(0)), 1.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(power2(10)), 1024.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(power2(52)), 4503599627370496.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(power2(-10)), 1.0 / 1024.0);
    EXPECT_GT(power2(20000), 1e300L);
    EXPECT_DOUBLE_EQ(static_cast<double>(power2(-20000)), 0.0);
}

TEST(NormalizePowerOfTwoTest, RoundTrip) {
    const decimal_t samples[] = {1.0L, 1.5L, 2.0L, 3.0L, 0.001L, 1234.5678L, 1e30L, 1e-30L};
    for (const decimal_t sample: samples) {
        decimal_t value = sample;
        const int64_t exponent = normalize_power2(value);

        EXPECT_GE(static_cast<double>(value), 1.0);
        EXPECT_LT(static_cast<double>(value), 2.0);
        EXPECT_NEAR(static_cast<double>(value * power2(exponent)) / static_cast<double>(sample), 1.0, 1e-14);
    }
}

TEST(ExponentialETest, ReferenceValues) {
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential_e(0.0L)), 1.0);
    EXPECT_NEAR(static_cast<double>(exponential_e(1.0L)), 2.7182818284590452354, 1e-15);
    EXPECT_NEAR(static_cast<double>(exponential_e(2.0L)), 7.3890560989306502272, 1e-15);
    EXPECT_NEAR(static_cast<double>(exponential_e(10.0L)), 22026.465794806716517, 1e-10);
    EXPECT_NEAR(static_cast<double>(exponential_e(-10.0L)), 4.5399929762484851536e-5, 1e-19);
}

TEST(ExponentialETest, InverseOfLogarithm) {
    for (int i = 1; i <= 40; ++i) {
        for (const decimal_t sign: {1.0L, -1.0L}) {
            const decimal_t value = sign * static_cast<decimal_t>(i) / 4.0L;
            EXPECT_NEAR(static_cast<double>(logarithm_e(exponential_e(value))), static_cast<double>(value), 1e-13);
        }
    }
}

TEST(ExponentialETest, EdgeCases) {
    EXPECT_TRUE(is_nan(exponential_e(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_infinity(exponential_e(numeric_traits<decimal_t>::infinity())));
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential_e(-numeric_traits<decimal_t>::infinity())), 0.0);
    EXPECT_TRUE(is_infinity(exponential_e(1e5L)));
    EXPECT_DOUBLE_EQ(static_cast<double>(exponential_e(-1e5L)), 0.0);
}

TEST(Logarithm1pTest, ReferenceValues) {
    EXPECT_DOUBLE_EQ(static_cast<double>(logarithm_1p(0.0L)), 0.0);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(0.5L)), 0.40546510810816438198, 1e-15);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(-0.5L)), -0.69314718055994530942, 1e-15);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(1.0L)), 0.69314718055994530942, 1e-15);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(1e-15L)) / 1e-15, 1.0, 1e-13);
}

TEST(Logarithm1pTest, EdgeCases) {
    EXPECT_TRUE(is_nan(logarithm_1p(-2.0L)));
    EXPECT_TRUE(is_nan(logarithm_1p(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_infinity(logarithm_1p(-1.0L)) && logarithm_1p(-1.0L) < 0);
    EXPECT_TRUE(is_infinity(logarithm_1p(numeric_traits<decimal_t>::infinity())));
}

TEST(LogarithmFactorialTest, ReferenceValues) {
    EXPECT_DOUBLE_EQ(static_cast<double>(logarithm_factorial(0)), 0.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(logarithm_factorial(1)), 0.0);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial(10)), 15.1044125730755153, 1e-13);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial(32)), 81.5579594561150372, 1e-13);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial(33)), 85.0544670175815174, 1e-13);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial(100)), 363.73937555556349, 1e-12);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial(1000)), 5912.12817848816335, 1e-11);
}

TEST(LogarithmETest, AccuracyAcrossMagnitudes) {
    const decimal_t values[] = {1e-300L, 1e-10L, 0.5L, 1.5L, 2.0L, 10.0L, 1e10L, 1e300L};
    for (const decimal_t value: values) {
        EXPECT_NEAR(static_cast<double>(exponential_e(logarithm_e(value))) / static_cast<double>(value), 1.0, 1e-13);
    }
}


TEST(CubeRootTest, Normal) {
    EXPECT_NEAR(static_cast<double>(cube_root(8.0L)), 2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cube_root(-8.0L)), -2.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cube_root(0.0L)), 0.0, 1e-12);
}

TEST(CubeRootTest, EdgeCases) {
    EXPECT_TRUE(is_nan(cube_root(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_infinity(cube_root(numeric_traits<decimal_t>::infinity())));
    EXPECT_TRUE(is_infinity(cube_root(-numeric_traits<decimal_t>::infinity())) &&
                cube_root(-numeric_traits<decimal_t>::infinity()) < 0);
}

TEST(CubeRootTest, AccuracyAcrossMagnitudes) {
    const decimal_t values[] = {1e-300L, 1e-30L, 1e-3L, 1.0L, 1e3L, 1e30L, 1e300L};
    for (const decimal_t value: values) {
        const decimal_t root = cube_root(value);
        EXPECT_NEAR(static_cast<double>(root * root * root) / static_cast<double>(value), 1.0, 1e-12);
        EXPECT_NEAR(static_cast<double>(cube_root(-value)), static_cast<double>(-root), 1e-12);
    }
}

TEST(FactorialTest, SmallValues) {
    EXPECT_EQ(factorial(0), 1);
    EXPECT_EQ(factorial(1), 1);
    EXPECT_EQ(factorial(5), 120);
    EXPECT_EQ(factorial(10), 3628800);
}

TEST(FloorTest, Normal) {
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::floor(3.7L)), 3.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::floor(-3.7L)), -4.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::floor(0.0L)), 0.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::floor(-0.1L)), -1.0);
}

TEST(FloorTest, LargeValues) { EXPECT_DOUBLE_EQ(static_cast<double>(neforce::floor(1e20L)), 1e20); }

TEST(FloorBitTest, Precision) {
    EXPECT_NEAR(static_cast<double>(floor_bit(3.14159L, 2)), 3.14, 1e-12);
    EXPECT_NEAR(static_cast<double>(floor_bit(-3.14159L, 2)), -3.15, 1e-12);
}

TEST(IsEvenIntegerTest, Values) {
    EXPECT_TRUE(is_even_integer(2.0L));
    EXPECT_FALSE(is_even_integer(3.0L));
    EXPECT_FALSE(is_even_integer(2.5L));
    EXPECT_TRUE(is_even_integer(-4.0L));
    EXPECT_FALSE(is_even_integer(-3.0L));
}

TEST(CeilTest, Normal) {
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::ceil(3.2L)), 4.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::ceil(-3.2L)), -3.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::ceil(0.0L)), 0.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::ceil(0.1L)), 1.0);
}

TEST(CeilBitTest, Precision) {
    EXPECT_NEAR(static_cast<double>(ceil_bit(3.14159L, 2)), 3.15, 1e-12);
    EXPECT_NEAR(static_cast<double>(ceil_bit(-3.14159L, 2)), -3.14, 1e-12);
}

TEST(RoundTest, Normal) {
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::round(3.4L)), 3.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::round(3.5L)), 4.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::round(2.5L)), 2.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::round(-3.5L)), -4.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(neforce::round(-2.5L)), -2.0);
}

TEST(RoundBitTest, Precision) {
    EXPECT_NEAR(static_cast<double>(round_bit(3.14159L, 2)), 3.14, 1e-12);
    EXPECT_NEAR(static_cast<double>(round_bit(2.5L, 0)), 3.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(round_bit(3.5L, 0)), 4.0, 1e-12);
}

TEST(TruncateBitTest, Precision) {
    EXPECT_NEAR(static_cast<double>(truncate_bit(3.14159L, 2)), 3.14, 1e-12);
    EXPECT_NEAR(static_cast<double>(truncate_bit(-3.14159L, 2)), -3.14, 1e-12);
}

TEST(TruncateTest, ToInteger) {
    EXPECT_DOUBLE_EQ(static_cast<double>(truncate(3.9L)), 3.0);
    EXPECT_DOUBLE_EQ(static_cast<double>(truncate(-3.9L)), -3.0);
}

TEST(TruncateTest, WithDecimalPlaces) {
    EXPECT_NEAR(static_cast<double>(truncate(3.14159L, 2)), 3.14, 1e-12);
    EXPECT_NEAR(static_cast<double>(truncate(-3.14159L, 2)), -3.14, 1e-12);
}

TEST(AroundMultipleTest, Basic) {
    EXPECT_TRUE(around_multiple(4.0L, 2.0L));
    EXPECT_TRUE(around_multiple(3.000000001L, 1.0L, 1e-6L));
    EXPECT_FALSE(around_multiple(3.5L, 1.0L));
}

TEST(AroundMultipleTest, ZeroAxis) { EXPECT_THROW(ignore = around_multiple(1.0L, 0.0L), math_exception); }

TEST(AroundPiTest, Basic) {
    EXPECT_TRUE(around_pi(constants::pi));
    EXPECT_TRUE(around_pi(2 * constants::pi));
    EXPECT_FALSE(around_pi(constants::pi / 2));
}

TEST(AroundZeroTest, Basic) {
    EXPECT_TRUE(around_zero(0.0L));
    EXPECT_TRUE(around_zero(1e-10L, 1e-9L));
    EXPECT_FALSE(around_zero(0.1L));
}

TEST(RemainderTest, Normal) {
    EXPECT_NEAR(static_cast<double>(neforce::remainder(5.0L, 2.0L)), 1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(neforce::remainder(5.0L, 3.0L)), -1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(neforce::remainder(4.5L, 2.0L)), 0.5, 1e-12);
}

TEST(RemainderTest, EdgeCases) {
    EXPECT_TRUE(is_nan(neforce::remainder(1.0L, 0.0L)));
    EXPECT_TRUE(is_nan(neforce::remainder(numeric_traits<decimal_t>::quiet_nan(), 1.0L)));
}

TEST(FloatPartTest, Basic) {
    EXPECT_NEAR(static_cast<double>(float_part(3.1415L)), 0.1415, 1e-12);
    EXPECT_NEAR(static_cast<double>(float_part(-3.1415L)), -0.1415, 1e-12);
    EXPECT_NEAR(static_cast<double>(float_part(3.0L)), 0.0, 1e-12);
}

TEST(FloatApartTest, Basic) {
    int64_t int_part;
    decimal_t frac = float_apart(3.1415L, &int_part);
    EXPECT_EQ(int_part, 3);
    EXPECT_NEAR(static_cast<double>(frac), 0.1415, 1e-12);

    frac = float_apart(-3.1415L, &int_part);
    EXPECT_EQ(int_part, -3);
    EXPECT_NEAR(static_cast<double>(frac), -0.1415, 1e-12);
}

TEST(SineTest, SpecialValues) {
    EXPECT_NEAR(static_cast<double>(sine(0.0L)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(sine(constants::pi / 2)), 1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(sine(constants::pi)), 0.0, 1e-10);
    EXPECT_NEAR(static_cast<double>(sine(3 * constants::pi / 2)), -1.0, 1e-10);
    EXPECT_NEAR(static_cast<double>(sine(2 * constants::pi)), 0.0, 1e-10);
    EXPECT_TRUE(is_nan(sine(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_nan(sine(numeric_traits<decimal_t>::infinity())));
}

TEST(CosineTest, SpecialValues) {
    EXPECT_NEAR(static_cast<double>(cosine(0.0L)), 1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cosine(constants::pi / 2)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cosine(constants::pi)), -1.0, 1e-10);
    EXPECT_NEAR(static_cast<double>(cosine(3 * constants::pi / 2)), 0.0, 1e-10);
    EXPECT_NEAR(static_cast<double>(cosine(2 * constants::pi)), 1.0, 1e-10);
    EXPECT_TRUE(is_nan(cosine(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_nan(cosine(numeric_traits<decimal_t>::infinity())));
}

TEST(TangentTest, SpecialValues) {
    EXPECT_NEAR(static_cast<double>(tangent(0.0L)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(tangent(constants::pi / 4)), 1.0, 1e-12);
    EXPECT_TRUE(is_nan(tangent(numeric_traits<decimal_t>::quiet_nan())));
    EXPECT_TRUE(is_nan(tangent(numeric_traits<decimal_t>::infinity())));
}

TEST(TangentTest, Asymptotic) {
    EXPECT_TRUE(is_infinity(tangent(constants::pi / 2)));
    EXPECT_GT(tangent(constants::pi / 2), 0.0L);
    EXPECT_TRUE(is_infinity(tangent(-constants::pi / 2)));
    EXPECT_LT(tangent(-constants::pi / 2), 0.0L);
}

TEST(CotangentTest, Basic) {
    EXPECT_NEAR(static_cast<double>(cotangent(constants::pi / 4)), 1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cotangent(constants::pi / 2)), 0.0, 1e-12);
}

TEST(ArctangentTest, SpecialValues) {
    EXPECT_NEAR(static_cast<double>(arctangent(0.0L)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(arctangent(1.0L)), static_cast<double>(constants::pi / 4), 1e-12);
    EXPECT_NEAR(static_cast<double>(arctangent(-1.0L)), static_cast<double>(-constants::pi / 4), 1e-12);
    EXPECT_NEAR(static_cast<double>(arctangent(numeric_traits<decimal_t>::infinity())),
                static_cast<double>(constants::pi / 2), 1e-12);
    EXPECT_NEAR(static_cast<double>(arctangent(-numeric_traits<decimal_t>::infinity())),
                static_cast<double>(-constants::pi / 2), 1e-12);
    EXPECT_TRUE(is_nan(arctangent(numeric_traits<decimal_t>::quiet_nan())));
}

TEST(ArcsineTest, DomainAndValues) {
    EXPECT_NEAR(static_cast<double>(arcsine(0.0L)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(arcsine(1.0L)), static_cast<double>(constants::pi / 2), 1e-12);
    EXPECT_NEAR(static_cast<double>(arcsine(-1.0L)), static_cast<double>(-constants::pi / 2), 1e-12);
    EXPECT_TRUE(is_nan(arcsine(2.0L)));
    EXPECT_TRUE(is_nan(arcsine(numeric_traits<decimal_t>::quiet_nan())));
}

TEST(ArccosineTest, DomainAndValues) {
    EXPECT_NEAR(static_cast<double>(arccosine(1.0L)), 0.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(arccosine(0.0L)), static_cast<double>(constants::pi / 2), 1e-12);
    EXPECT_NEAR(static_cast<double>(arccosine(-1.0L)), static_cast<double>(constants::pi), 1e-12);
    EXPECT_TRUE(is_nan(arccosine(2.0L)));
    EXPECT_TRUE(is_nan(arccosine(numeric_traits<decimal_t>::quiet_nan())));
}

TEST(TrigonometrySignTest, NegativeArguments) {
    constexpr decimal_t samples[] = {0.5L, 1.0L, 1.25L, 3.0L, 7.0L};
    for (const decimal_t x: samples) {
        EXPECT_NEAR(static_cast<double>(sine(-x)), static_cast<double>(-sine(x)), 1e-12);
        EXPECT_NEAR(static_cast<double>(cosine(-x)), static_cast<double>(cosine(x)), 1e-12);
        EXPECT_NEAR(static_cast<double>(tangent(-x)), static_cast<double>(-tangent(x)), 1e-12);
        EXPECT_NEAR(static_cast<double>(cotangent(-x)), static_cast<double>(-cotangent(x)), 1e-12);
    }
    EXPECT_NEAR(static_cast<double>(sine(-constants::pi / 2)), -1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(cosine(-constants::pi)), -1.0, 1e-12);
    EXPECT_NEAR(static_cast<double>(tangent(-constants::pi / 4)), -1.0, 1e-12);
    EXPECT_LT(sine(-1.0F), 0.0F);
    EXPECT_GT(cosine(-1.0F), 0.0F);
    EXPECT_LT(tangent(-1.0F), 0.0F);
}

TEST(MathPrecisionTest, ResultTypeFollowsArgumentType) {
    static_assert(is_same_v<decltype(exponential_e(1.0F)), float>, "exponential_e must keep float");
    static_assert(is_same_v<decltype(exponential_e(1.0)), double>, "exponential_e must keep double");
    static_assert(is_same_v<decltype(exponential_e(1.0L)), decimal_t>, "exponential_e must keep decimal_t");
    static_assert(is_same_v<decltype(logarithm_e(2.0F)), float>, "logarithm_e must keep float");
    static_assert(is_same_v<decltype(logarithm_1p(0.5)), double>, "logarithm_1p must keep double");
    static_assert(is_same_v<decltype(square_root(2.0F)), float>, "square_root must keep float");
    static_assert(is_same_v<decltype(cube_root(8.0)), double>, "cube_root must keep double");
    static_assert(is_same_v<decltype(sine(1.0F)), float>, "sine must keep float");
    static_assert(is_same_v<decltype(cosine(1.0)), double>, "cosine must keep double");
    static_assert(is_same_v<decltype(tangent(1.0L)), decimal_t>, "tangent must keep decimal_t");
    static_assert(is_same_v<decltype(cotangent(1.0F)), float>, "cotangent must keep float");
    static_assert(is_same_v<decltype(arctangent(1.0F)), float>, "arctangent must keep float");
    static_assert(is_same_v<decltype(arcsine(0.5F)), float>, "arcsine must keep float");
    static_assert(is_same_v<decltype(arccosine(0.5)), double>, "arccosine must keep double");
    static_assert(is_same_v<decltype(neforce::floor(1.5F)), float>, "floor must keep float");
    static_assert(is_same_v<decltype(neforce::ceil(1.5)), double>, "ceil must keep double");
    static_assert(is_same_v<decltype(neforce::round(1.5L)), decimal_t>, "round must keep decimal_t");
    static_assert(is_same_v<decltype(truncate(1.5F)), float>, "truncate must keep float");
    static_assert(is_same_v<decltype(neforce::remainder(5.5F, 2.0F)), float>, "remainder must keep float");
    static_assert(is_same_v<decltype(float_part(1.5)), double>, "float_part must keep double");
    static_assert(is_same_v<decltype(power(2.0F, 3U)), float>, "power must keep float");
    static_assert(is_same_v<decltype(angular2radian(90.0F)), float>, "angular2radian must keep float");
    static_assert(is_same_v<decltype(safe_truncate(1.5F)), int64_t>, "safe_trunc returns int64_t");
}

TEST(MathPrecisionTest, IntegerArgumentsUseDecimalDefault) {
    static_assert(is_same_v<decltype(exponential(3U)), decimal_t>, "exponential defaults to decimal_t");
    static_assert(is_same_v<decltype(power2(4)), decimal_t>, "power_of_two defaults to decimal_t");
    static_assert(is_same_v<decltype(logarithm_factorial(10U)), decimal_t>,
                  "logarithm_factorial defaults to decimal_t");
    static_assert(is_same_v<decltype(exponential<float>(3U)), float>, "exponential accepts explicit type");
    static_assert(is_same_v<decltype(power2<double>(4)), double>, "power_of_two accepts explicit type");

    EXPECT_NEAR(static_cast<double>(exponential<double>(3U)), 20.085536923187668, 1e-13);
    EXPECT_DOUBLE_EQ(static_cast<double>(power2<float>(10)), 1024.0);
    EXPECT_NEAR(logarithm_factorial<double>(10U), 15.1044125730755153, 1e-13);
    EXPECT_NEAR(static_cast<double>(logarithm_factorial<float>(10U)), 15.1044125730755153, 1e-5);
}

TEST(MathPrecisionTest, ToleranceConstants) {
    EXPECT_EQ(constants::machine_epsilon_v<float>, numeric_traits<float>::epsilon());
    EXPECT_EQ(constants::machine_epsilon_v<double>, numeric_traits<double>::epsilon());
    EXPECT_EQ(constants::machine_epsilon_v<decimal_t>, numeric_traits<decimal_t>::epsilon());
    EXPECT_EQ(constants::default_tolerance_v<decimal_t>, constants::default_tolerance);
    EXPECT_EQ(constants::loose_tolerance_v<decimal_t>, constants::loose_tolerance);
    EXPECT_GT(constants::default_tolerance_v<float>, constants::machine_epsilon_v<float>);
    EXPECT_GT(constants::default_tolerance_v<decimal_t>, constants::machine_epsilon_v<decimal_t>);
    EXPECT_GT(constants::loose_tolerance_v<float>, constants::default_tolerance_v<float>);
    EXPECT_GT(static_cast<double>(constants::default_tolerance_v<float>),
              static_cast<double>(constants::default_tolerance));
}

TEST(MathPrecisionTest, CoefficientTablesArePrecisionNative) {
    static_assert(constants::exponential_coefficients_table<float>::value[2] == 0.5F, "1/2! must be exact in float");
    static_assert(constants::exponential_coefficients_table<double>::value[3] == 1.0 / 6.0,
                  "1/3! must be exact in double");
    static_assert(constants::logarithm_coefficients_table<decimal_t>::value[0] == 1.0L / 3.0L, "1/3 must be exact");
    EXPECT_NEAR(constants::logarithm_factorial_table<double>::value[10], 15.1044125730755153, 1e-12);
    EXPECT_NEAR(constants::logarithm_factorial_table<float>::value[10], 15.1044125730755153, 1e-5);
}

TEST(MathPrecisionTest, FloatMatchesReference) {
    const double budget = 8.0 * static_cast<double>(numeric_traits<float>::epsilon());
    EXPECT_NEAR(static_cast<double>(exponential_e(1.0F)), 2.718281828459045, budget);
    EXPECT_NEAR(static_cast<double>(logarithm_e(2.0F)), 0.69314718055994531, budget);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(0.5F)), 0.40546510810816438, budget);
    EXPECT_NEAR(static_cast<double>(square_root(2.0F)), 1.4142135623730951, budget);
    EXPECT_NEAR(static_cast<double>(cube_root(2.0F)), 1.2599210498948732, budget);
    EXPECT_NEAR(static_cast<double>(sine(0.75F)), 0.6816387600233341, budget);
    EXPECT_NEAR(static_cast<double>(cosine(0.75F)), 0.7316888688738209, budget);
    EXPECT_NEAR(static_cast<double>(tangent(0.75F)), 0.9315964599440725, budget);
    EXPECT_NEAR(static_cast<double>(arctangent(0.75F)), 0.6435011087932844, budget);
    EXPECT_NEAR(static_cast<double>(arcsine(0.75F)), 0.8480620789814810, budget);
    EXPECT_NEAR(static_cast<double>(arccosine(0.75F)), 0.7227342478134157, budget);
}

TEST(MathPrecisionTest, DoubleMatchesReference) {
    EXPECT_NEAR(exponential_e(1.0), 2.718281828459045, 1e-15);
    EXPECT_NEAR(logarithm_e(10.0), 2.302585092994046, 1e-15);
    EXPECT_NEAR(logarithm_1p(1e-3), 0.0009995003330835331, 1e-17);
    EXPECT_NEAR(square_root(3.0), 1.7320508075688772, 1e-15);
    EXPECT_NEAR(cube_root(2.0), 1.2599210498948732, 1e-15);
    EXPECT_NEAR(sine(0.75), 0.6816387600233341, 1e-15);
    EXPECT_NEAR(cosine(0.75), 0.7316888688738209, 1e-15);
    EXPECT_NEAR(tangent(0.75), 0.9315964599440725, 1e-15);
    EXPECT_NEAR(arctangent(0.75), 0.6435011087932844, 1e-15);
    EXPECT_NEAR(arcsine(0.75), 0.8480620789814810, 1e-15);
    EXPECT_NEAR(arccosine(0.75), 0.7227342478134157, 1e-15);
}

TEST(MathPrecisionTest, CrossPrecisionConsistency) {
    const double budget = 8.0 * static_cast<double>(numeric_traits<float>::epsilon());
    const float samples[] = {-7.0F, -1.25F, -0.5F, 0.25F, 0.5F, 1.0F, 2.5F};
    for (const float x: samples) {
        const double exact = static_cast<double>(x);
        EXPECT_NEAR(static_cast<double>(sine(x)), sine(exact), budget);
        EXPECT_NEAR(static_cast<double>(cosine(x)), cosine(exact), budget);
        EXPECT_NEAR(static_cast<double>(arctangent(x)), arctangent(exact), budget);
        EXPECT_NEAR(static_cast<double>(exponential_e(x)) / exponential_e(exact), 1.0, budget);
        EXPECT_NEAR(static_cast<double>(logarithm_e(absolute(x))), logarithm_e(absolute(exact)), budget);
        EXPECT_NEAR(static_cast<double>(square_root(absolute(x))) / square_root(absolute(exact)), 1.0, budget);
    }
}

TEST(MathPrecisionTest, SpecialValuesPerType) {
    EXPECT_TRUE(is_nan(exponential_e(numeric_traits<float>::quiet_nan())));
    EXPECT_TRUE(is_infinity(exponential_e(numeric_traits<float>::infinity())));
    EXPECT_EQ(exponential_e(-numeric_traits<float>::infinity()), 0.0F);
    EXPECT_TRUE(is_nan(logarithm_e(-1.0F)));
    EXPECT_TRUE(is_infinity(logarithm_e(0.0F)));
    EXPECT_TRUE(is_nan(square_root(-1.0F)));
    EXPECT_TRUE(is_infinity(square_root(numeric_traits<float>::infinity())));
    EXPECT_TRUE(is_infinity(exponential_e(100.0F)));
    EXPECT_GT(exponential_e(-100.0F), 0.0F);
    EXPECT_EQ(exponential_e(-150.0F), 0.0F);
    EXPECT_TRUE(is_infinity(exponential_e(800.0)));
    EXPECT_EQ(exponential_e(-800.0), 0.0);
    EXPECT_TRUE(is_nan(arcsine(1.5F)));
    EXPECT_TRUE(is_nan(arccosine(-1.5F)));
}

TEST(MathPrecisionTest, RootSolversAcrossMagnitudes) {
    const float values[] = {1e-37F, 1e-20F, 1e-5F, 1.0F, 1e5F, 1e20F, 1e37F};
    for (const float value: values) {
        const float root = cube_root(value);
        EXPECT_NEAR(static_cast<double>(root * root * root) / static_cast<double>(value), 1.0, 1e-5);
        EXPECT_NEAR(static_cast<double>(square_root(value) * square_root(value)) / static_cast<double>(value), 1.0,
                    1e-5);
    }
    const double doubles[] = {1e-300, 1e-30, 1e-3, 1.0, 1e3, 1e30, 1e300};
    for (const double value: doubles) {
        const double root = cube_root(value);
        EXPECT_NEAR((root * root * root) / value, 1.0, 1e-15);
        EXPECT_NEAR((square_root(value) * square_root(value)) / value, 1.0, 1e-15);
    }
}

TEST(MathPrecisionTest, RoundingFamilyPerType) {
    EXPECT_EQ(neforce::floor(2.75F), 2.0F);
    EXPECT_EQ(neforce::ceil(2.25F), 3.0F);
    EXPECT_EQ(neforce::floor(-2.75F), -3.0F);
    EXPECT_EQ(neforce::ceil(-2.75F), -2.0F);
    EXPECT_EQ(neforce::round(2.5F), 2.0F);
    EXPECT_EQ(neforce::round(3.5F), 4.0F);
    EXPECT_EQ(neforce::round(-2.5F), -2.0F);
    EXPECT_EQ(truncate(-2.75F), -2.0F);
    EXPECT_EQ(truncate(2.75F), 2.0F);
    EXPECT_NEAR(static_cast<double>(float_part(-3.25F)), -0.25, 1e-6);
    int64_t int_part = 0;
    EXPECT_NEAR(static_cast<double>(float_apart(-3.25F, &int_part)), -0.25, 1e-6);
    EXPECT_EQ(int_part, -3);
}

TEST(SafeTruncTest, ExactLimitsAcrossTypes) {
    verify_safe_truncate_limits<float>();
    verify_safe_truncate_limits<double>();
    verify_safe_truncate_limits<decimal_t>();
}

TEST(SafeTruncTest, OutOfRangeValues) {
    EXPECT_EQ(safe_truncate(9223372036854775808.0L), 0);
    EXPECT_EQ(safe_truncate(-9223372036854775808.0L), numeric_traits<int64_t>::min());
}

TEST(AbsoluteTest, NegativeZeroSigns) {
    verify_absolute_negative_zero<float>();
    verify_absolute_negative_zero<double>();
    verify_absolute_negative_zero<decimal_t>();
}

TEST(FloorTest, ZeroAndThresholdBoundaries) {
    verify_rounding_boundaries<float>();
    verify_rounding_boundaries<double>();
    verify_rounding_boundaries<decimal_t>();
    EXPECT_EQ(neforce::floor(-1e20L), -1e20L);
}

TEST(FloorTest, NonFiniteValues) {
    verify_nonfinite_rounding<float>();
    verify_nonfinite_rounding<double>();
    verify_nonfinite_rounding<decimal_t>();
}

TEST(RoundTest, DoubleHalfwayValues) {
    EXPECT_EQ(neforce::round(2.5), 2.0);
    EXPECT_EQ(neforce::round(3.5), 4.0);
    EXPECT_EQ(neforce::round(-2.5), -2.0);
    EXPECT_EQ(neforce::round(-3.5), -4.0);
}

TEST(TrigonometryTest, ZeroArgumentSigns) {
    EXPECT_FALSE(neforce::signbit(sine(0.0F)));
    EXPECT_FALSE(neforce::signbit(sine(0.0)));
    EXPECT_FALSE(neforce::signbit(sine(0.0L)));
    EXPECT_FALSE(neforce::signbit(tangent(0.0F)));
    EXPECT_FALSE(neforce::signbit(tangent(0.0)));
    EXPECT_FALSE(neforce::signbit(tangent(0.0L)));
}

TEST(TrigonometryTest, ThirdQuadrantAsymptote) {
    constexpr decimal_t three_pi_over_two = 3 * constants::pi_v<decimal_t> / 2;
    EXPECT_TRUE(is_infinity(tangent(three_pi_over_two)));
}

TEST(TrigonometryTest, NegativeInfinitySquareRoot) {
    EXPECT_TRUE(is_nan(square_root(-numeric_traits<decimal_t>::infinity())));
}

TEST(LogarithmTest, ZeroBaseLogarithmThrows) { EXPECT_THROW(static_cast<void>(logarithm(10.0L, 1)), math_exception); }

TEST(LogarithmETest, PositiveInfinity) { EXPECT_TRUE(is_infinity(logarithm_e(numeric_traits<decimal_t>::infinity()))); }

TEST(LogarithmETest, SqrtTwoBoundary) {
    EXPECT_NEAR(static_cast<double>(logarithm_e(constants::sqrt2_v<decimal_t>)), 0.3465735902799726547, 1e-15);
}

TEST(Logarithm1pTest, BoundaryMagnitude) {
    EXPECT_NEAR(static_cast<double>(logarithm_1p(0.125L)), 0.1177830356563834557, 1e-15);
    EXPECT_NEAR(static_cast<double>(logarithm_1p(-0.125L)), -0.1335313926245226231, 1e-15);
}

TEST(LogarithmFactorialTest, TableBoundaryAcrossTypes) {
    verify_log_factorial_table_boundary<float>();
    verify_log_factorial_table_boundary<double>();
    verify_log_factorial_table_boundary<decimal_t>();
}

TEST(RemainderTest, NonFiniteInputs) {
    verify_nonfinite_remainders<float>();
    verify_nonfinite_remainders<double>();
    verify_nonfinite_remainders<decimal_t>();
}

TEST(AroundMultipleTest, ToleranceAndAxisBoundaries) {
    EXPECT_FALSE(around_multiple(1.0L, 1.0L, 0.0L));
    EXPECT_TRUE(around_multiple(0.0L, constants::machine_epsilon_v<decimal_t>));
}

TEST(AroundZeroTest, ZeroToleranceBoundary) {
    EXPECT_FALSE(around_zero(0.0F, 0.0F));
    EXPECT_FALSE(around_zero(0.0, 0.0));
    EXPECT_FALSE(around_zero(0.0L, 0.0L));
}

TEST(RoundTest, ZeroSigns) {
    EXPECT_FALSE(neforce::signbit(neforce::round(0.0F)));
    EXPECT_FALSE(neforce::signbit(neforce::round(0.0)));
    EXPECT_FALSE(neforce::signbit(neforce::round(0.0L)));
}
