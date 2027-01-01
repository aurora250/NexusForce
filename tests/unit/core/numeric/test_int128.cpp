#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/numeric/int128.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Uint128ConstructionTest, DefaultConstructor) {
    uint128_t a;
    EXPECT_EQ(a.lo, 0u);
    EXPECT_EQ(a.hi, 0u);
}

TEST(Uint128ConstructionTest, Int32ConstructorPositive) {
    uint128_t a(42);
    EXPECT_EQ(a.lo, 42u);
    EXPECT_EQ(a.hi, 0u);
}

TEST(Uint128ConstructionTest, Int32ConstructorNegative) {
    uint128_t a(-1);
    EXPECT_EQ(a.lo, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(a.hi, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Uint128ConstructionTest, Uint32Constructor) {
    uint128_t a(100u);
    EXPECT_EQ(a.lo, 100u);
    EXPECT_EQ(a.hi, 0u);
}

TEST(Uint128ConstructionTest, Uint64Constructor) {
    uint64_t val = 0x123456789ABCDEF0ULL;
    uint128_t a(val);
    EXPECT_EQ(a.lo, val);
    EXPECT_EQ(a.hi, 0u);
}

TEST(Uint128ConstructionTest, HighLowConstructor) {
    uint128_t a(0xDEADBEEFULL, 0xCAFEBABEULL);
    EXPECT_EQ(a.hi, 0xDEADBEEFULL);
    EXPECT_EQ(a.lo, 0xCAFEBABEULL);
}

TEST(Uint128ConstructionTest, CopyConstructor) {
    uint128_t a(0xAAAAAAAAULL, 0xBBBBBBBBULL);
    uint128_t b(a);
    EXPECT_EQ(b.hi, a.hi);
    EXPECT_EQ(b.lo, a.lo);
}

TEST(Uint128ConstructionTest, MoveConstructor) {
    uint128_t a(1, 2);
    uint128_t b(move(a));
    EXPECT_EQ(b.hi, 1u);
    EXPECT_EQ(b.lo, 2u);
}

TEST(Uint128ConstructionTest, CopyAssignment) {
    uint128_t a(3, 4);
    uint128_t b;
    b = a;
    EXPECT_EQ(b.hi, 3u);
    EXPECT_EQ(b.lo, 4u);
}

TEST(Uint128ConstructionTest, MoveAssignment) {
    uint128_t a(5, 6);
    uint128_t b;
    b = move(a);
    EXPECT_EQ(b.hi, 5u);
    EXPECT_EQ(b.lo, 6u);
}

TEST(Uint128ConstructionTest, StringConstructorDecimal) {
    uint128_t a = to_uint128("123456789012345678901234567890");
    EXPECT_EQ(uinteger128::to_string(a), "123456789012345678901234567890");
}

TEST(Uint128ConstructionTest, StringConstructorHex) {
    uint128_t a = to_uint128("0x1A2B3C4D5E6F7890", nullptr, 0);
    EXPECT_EQ(a, uint128_t(0x1A2B3C4D5E6F7890ULL));
}

TEST(Uint128ConstructionTest, StringViewConstructor) {
    string_view s = "99999999999999999999";
    uint128_t a = to_uint128(s);
    EXPECT_EQ(uinteger128::to_string(a), s);
}

TEST(Uint128ConversionTest, ToBool) {
    uint128_t zero;
    EXPECT_FALSE(static_cast<bool>(zero));
    uint128_t one(1);
    EXPECT_TRUE(static_cast<bool>(one));
}

TEST(Uint128ConversionTest, ToChar) {
    uint128_t a(65);
    EXPECT_EQ(static_cast<char>(a), 'A');
}

TEST(Uint128ConversionTest, ToInt8) {
    uint128_t a(127);
    EXPECT_EQ(static_cast<int8_t>(a), 127);
}

TEST(Uint128ConversionTest, ToUint8) {
    uint128_t a(255);
    EXPECT_EQ(static_cast<uint8_t>(a), 255);
}

TEST(Uint128ConversionTest, ToUint16) {
    uint128_t a(65535);
    EXPECT_EQ(static_cast<uint16_t>(a), 65535);
}

TEST(Uint128ConversionTest, ToUint32) {
    uint128_t a(0xFFFFFFFFULL);
    EXPECT_EQ(static_cast<uint32_t>(a), 0xFFFFFFFFU);
}

TEST(Uint128ConversionTest, ToUint64) {
    uint128_t a(0x123456789ABCDEF0ULL);
    EXPECT_EQ(static_cast<uint64_t>(a), 0x123456789ABCDEF0ULL);
}

TEST(Uint128ConversionTest, ToInt128) {
    uint128_t a(0x8000000000000000ULL, 0x1234ULL);
    int128_t b = static_cast<int128_t>(a);
    EXPECT_EQ(b.hi, a.hi);
    EXPECT_EQ(b.lo, a.lo);
}

TEST(Uint128ConversionTest, ToInt128Method) {
    uint128_t a(0x7FFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    int128_t b = a.to_int128();
    EXPECT_EQ(b.hi, a.hi);
    EXPECT_EQ(b.lo, a.lo);
}

TEST(Uint128ComparisonTest, Equal) {
    uint128_t a(1, 2);
    uint128_t b(1, 2);
    uint128_t c(1, 3);
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
}

TEST(Uint128ComparisonTest, NotEqual) {
    uint128_t a(1, 2);
    uint128_t b(1, 3);
    EXPECT_TRUE(a != b);
    EXPECT_FALSE(a != a);
}

TEST(Uint128ComparisonTest, Less) {
    uint128_t a(0ULL, 5ULL);
    uint128_t b(0ULL, 10ULL);
    EXPECT_TRUE(a < b);
    EXPECT_FALSE(b < a);
    uint128_t c(1, 0);
    uint128_t d(0, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_TRUE(d < c);
    EXPECT_FALSE(c < d);
}

TEST(Uint128ComparisonTest, Greater) {
    uint128_t a(10, 20);
    uint128_t b(10, 15);
    EXPECT_TRUE(a > b);
    EXPECT_FALSE(b > a);
}

TEST(Uint128ComparisonTest, LessOrEqual) {
    uint128_t a(0ULL, 0ULL);
    uint128_t b(0ULL, 0ULL);
    uint128_t c(0ULL, 1ULL);
    EXPECT_TRUE(a <= b);
    EXPECT_TRUE(a <= c);
    EXPECT_FALSE(c <= a);
}

TEST(Uint128ComparisonTest, GreaterOrEqual) {
    uint128_t a(1, 5);
    uint128_t b(1, 5);
    uint128_t c(1, 3);
    EXPECT_TRUE(a >= b);
    EXPECT_TRUE(a >= c);
    EXPECT_FALSE(c >= a);
}

TEST(Uint128UnaryOperatorsTest, Negate) {
    uint128_t a(0ULL, 1ULL);
    uint128_t b = a.negation();
    EXPECT_EQ(b.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFFULL);
    uint128_t c(0ULL, 0ULL);
    uint128_t d = c.negation();
    EXPECT_EQ(d.hi, 0u);
    EXPECT_EQ(d.lo, 0u);
}

TEST(Uint128UnaryOperatorsTest, BitwiseNot) {
    uint128_t a(0xF0F0F0F0F0F0F0F0ULL, 0x0F0F0F0F0F0F0F0FULL);
    uint128_t b = ~a;
    EXPECT_EQ(b.hi, 0x0F0F0F0F0F0F0F0FULL);
    EXPECT_EQ(b.lo, 0xF0F0F0F0F0F0F0F0ULL);
}

TEST(Uint128UnaryOperatorsTest, PreIncrement) {
    uint128_t a(0ULL, 10ULL);
    ++a;
    EXPECT_EQ(a.lo, 11u);
    EXPECT_EQ(a.hi, 0u);
    uint128_t b(0, 0xFFFFFFFFFFFFFFFFULL);
    ++b;
    EXPECT_EQ(b.lo, 0u);
    EXPECT_EQ(b.hi, 1u);
}

TEST(Uint128UnaryOperatorsTest, PreDecrement) {
    uint128_t a(0ULL, 10ULL);
    --a;
    EXPECT_EQ(a.lo, 9u);
    uint128_t b(1, 0);
    --b;
    EXPECT_EQ(b.hi, 0u);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Uint128ArithmeticTest, AddAssign) {
    uint128_t a(0ULL, 100ULL);
    a += uint128_t(0ULL, 50ULL);
    EXPECT_EQ(a.lo, 150u);
    uint128_t b(0, 0xFFFFFFFFFFFFFFFFULL);
    b += uint128_t(0ULL, 1ULL);
    EXPECT_EQ(b.hi, 1u);
    EXPECT_EQ(b.lo, 0u);
}

TEST(Uint128ArithmeticTest, SubAssign) {
    uint128_t a(0ULL, 100ULL);
    a -= uint128_t(0ULL, 30ULL);
    EXPECT_EQ(a.lo, 70u);
    uint128_t b(0ULL, 0ULL);
    b -= uint128_t(0ULL, 1ULL);
    EXPECT_EQ(b.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Uint128ArithmeticTest, MulAssign) {
    uint128_t a(0ULL, 2ULL);
    a *= uint128_t(0ULL, 3ULL);
    EXPECT_EQ(a, uint128_t(6));
    uint128_t b(0, 0xFFFFFFFFFFFFFFFFULL);
    b *= uint128_t(0ULL, 2ULL);
    EXPECT_EQ(b.hi, 1u);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFEULL);
}

TEST(Uint128ArithmeticTest, DivAssign) {
    uint128_t a(0ULL, 100ULL);
    a /= uint128_t(0ULL, 3ULL);
    EXPECT_EQ(a.lo, 33u);
}

TEST(Uint128ArithmeticTest, ModAssign) {
    uint128_t a(0ULL, 100ULL);
    a %= uint128_t(0ULL, 7ULL);
    EXPECT_EQ(a.lo, 2u);
}

TEST(Uint128ArithmeticTest, SubtractFreeFunction) {
    uint128_t a(0ULL, 50ULL);
    uint128_t b(0ULL, 20ULL);
    uint128_t c = a - b;
    EXPECT_EQ(c.lo, 30u);
    uint128_t d = b - a;
    EXPECT_EQ(d.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(d.lo, 0xFFFFFFFFFFFFFFFFULL - 29u);
}

TEST(Uint128ArithmeticTest, AddCarryLarge) {
    uint128_t a(0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    uint128_t b(1, 0);
    a += b;
    EXPECT_EQ(a.hi, 0u);
    EXPECT_EQ(a.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Uint128BitwiseTest, AndAssign) {
    uint128_t a(0xFF00FF00FF00FF00ULL, 0x0FF00FF00FF00FF0ULL);
    uint128_t b(0xF0F0F0F0F0F0F0F0ULL, 0xFFFF0000FFFF0000ULL);
    a &= b;
    EXPECT_EQ(a.hi, 0xF000F000F000F000ULL);
    EXPECT_EQ(a.lo, 0x0FF000000FF00000ULL);
}

TEST(Uint128BitwiseTest, OrAssign) {
    uint128_t a(0x00FF00FF00FF00FFULL, 0x0000FFFF0000FFFFULL);
    uint128_t b(0xFF00FF00FF00FF00ULL, 0xFFFF0000FFFF0000ULL);
    a |= b;
    EXPECT_EQ(a.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(a.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Uint128BitwiseTest, XorAssign) {
    uint128_t a(0xAAAAAAAAAAAAAAAAULL, 0x5555555555555555ULL);
    a ^= uint128_t(0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(a.hi, 0x5555555555555555ULL);
    EXPECT_EQ(a.lo, 0xAAAAAAAAAAAAAAAAULL);
}

TEST(Uint128BitwiseTest, LeftShiftAssign) {
    uint128_t a(0ULL, 1ULL);
    a <<= 64;
    EXPECT_EQ(a.hi, 1u);
    EXPECT_EQ(a.lo, 0u);
    uint128_t b(0x1234567890ABCDEFULL, 0x0FEDCBA987654321ULL);
    b <<= 128;
    EXPECT_EQ(b.hi, 0u);
    EXPECT_EQ(b.lo, 0u);
}

TEST(Uint128BitwiseTest, RightShiftAssign) {
    uint128_t a(1, 0);
    a >>= 64;
    EXPECT_EQ(a.hi, 0u);
    EXPECT_EQ(a.lo, 1u);
    uint128_t b(0xABCD, 0xEF01);
    b >>= 128;
    EXPECT_EQ(b.hi, 0u);
    EXPECT_EQ(b.lo, 0u);
}

TEST(Uint128StaticMethodsTest, Mul64) {
    auto prod = uint128_t::mul64(0xFFFFFFFFFFFFFFFFULL, 2);
    EXPECT_EQ(prod.hi, 1u);
    EXPECT_EQ(prod.lo, 0xFFFFFFFFFFFFFFFEULL);
}

TEST(Uint128StaticMethodsTest, Div64) {
    uint128_t a(0ULL, 100ULL);
    uint64_t rem = 0;
    uint64_t q = a.div64(3, &rem);
    EXPECT_EQ(q, 33u);
    EXPECT_EQ(rem, 1u);
}

TEST(Uint128StaticMethodsTest, Div64Large) {
    uint128_t a(0x123456789ABCDEF0ULL, 0x0FEDCBA987654321ULL);
    uint64_t q = a.div64(0x100000000ULL, nullptr);
    EXPECT_NE(q, 0u);
}

TEST(Uint128StaticMethodsTest, MinMax) {
    EXPECT_EQ(uint128_t::min(), uint128_t(0));
    EXPECT_EQ(uint128_t::max(), uint128_t(0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL));
}

TEST(Uint128StaticMethodsTest, Parse) {
    auto a = uinteger128::parse("12345678901234567890");
    EXPECT_EQ(a.to_string(), "12345678901234567890");
}

TEST(Uint128StaticMethodsTest, ToString) {
    uint128_t a(0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL);
    string s = uinteger128::to_string(a);
    EXPECT_FALSE(s.empty());
    uint128_t b = to_uint128(s.view());
    EXPECT_EQ(a, b);
}

TEST(Uint128StaticMethodsTest, ToHash) {
    uint128_t a(1, 2);
    size_t h = a.to_hash();
    EXPECT_NE(h, 0u);
    uint128_t b(1, 2);
    EXPECT_EQ(a.to_hash(), b.to_hash());
}

TEST(Uint128LiteralTest, Uint128Literal) {
    auto a = 123_u128;
    EXPECT_EQ(a, uint128_t(123));
}

TEST(Uint128LiteralTest, Uint128StringLiteral) {
    auto a = "340282366920938463463374607431768211455"_u128;
    EXPECT_EQ(a, uint128_t::max());
}

TEST(Uint128ExceptionTest, DivisionByZero) {
    uint128_t a(10);
    EXPECT_THROW(a /= uint128_t(0), math_exception);
    EXPECT_THROW(a %= uint128_t(0), math_exception);
}

TEST(Uint128ExceptionTest, InvalidString) { EXPECT_THROW(uinteger128("not_a_number"_s), typecast_exception); }

TEST(Int128ConstructionTest, DefaultConstructor) {
    int128_t a;
    EXPECT_EQ(a.lo, 0u);
    EXPECT_EQ(a.hi, 0u);
}

TEST(Int128ConstructionTest, Int32Constructor) {
    int128_t a(42);
    EXPECT_EQ(a.lo, 42u);
    EXPECT_EQ(a.hi, 0u);
    int128_t b(-5);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFBULL);
    EXPECT_EQ(b.hi, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Int128ConstructionTest, Int64Constructor) {
    int128_t a(0x7FFFFFFFFFFFFFFFLL);
    EXPECT_EQ(a.lo, 0x7FFFFFFFFFFFFFFFULL);
    EXPECT_EQ(a.hi, 0u);
    int128_t b(-1);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(b.hi, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Int128ConstructionTest, LowBoolConstructor) {
    int128_t a(100, false);
    EXPECT_FALSE(a.is_negative());
    int128_t b(-100, true);
    EXPECT_TRUE(b.is_negative());
}

TEST(Int128ConstructionTest, HighLowConstructor) {
    int128_t a(0x8000000000000000ULL, static_cast<uint64_t>(0ULL));
    int128_t b(0x7FFFFFFFFFFFFFFFULL, static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFULL));
    EXPECT_EQ(a.hi, 0x8000000000000000ULL);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Int128ConstructionTest, CopyConstructor) {
    int128_t a(-100);
    int128_t b(a);
    EXPECT_EQ(a, b);
}

TEST(Int128ConstructionTest, MoveConstructor) {
    int128_t a(123);
    int128_t b(move(a));
    EXPECT_EQ(b, int128_t(123));
}

TEST(Int128ConstructionTest, AssignmentFromUint128) {
    uint128_t u(0x7FFF, 0x8000);
    int128_t a;
    a = u;
    EXPECT_EQ(a.hi, 0x7FFFu);
    EXPECT_EQ(a.lo, 0x8000u);
}

TEST(Int128ConstructionTest, StringConstructor) {
    integer128 a("-12345678901234567890"_s);
    string s = a.to_string();
    EXPECT_EQ(s, "-12345678901234567890"_s);
}

TEST(Int128ConversionTest, ToBool) {
    int128_t zero;
    EXPECT_FALSE(static_cast<bool>(zero));
    int128_t one(1);
    EXPECT_TRUE(static_cast<bool>(one));
}

TEST(Int128ConversionTest, NarrowingConversions) {
    int128_t a(65);
    EXPECT_EQ(static_cast<char>(a), 'A');
    EXPECT_EQ(static_cast<int8_t>(a), 65);
    int128_t b(-1);
    EXPECT_EQ(static_cast<int8_t>(b), -1);
    EXPECT_EQ(static_cast<int16_t>(b), -1);
    EXPECT_EQ(static_cast<int32_t>(b), -1);
    EXPECT_EQ(static_cast<int64_t>(b), -1);
    EXPECT_EQ(static_cast<uint8_t>(b), 0xFFu);
}

TEST(Int128ConversionTest, ToUint128) {
    int128_t a(-1);
    uint128_t u = a.to_uint128();
    EXPECT_EQ(u.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(u.lo, 0xFFFFFFFFFFFFFFFFULL);
}

TEST(Int128ConversionTest, IsNegative) {
    int128_t a(0);
    EXPECT_FALSE(a.is_negative());
    int128_t b(-1);
    EXPECT_TRUE(b.is_negative());
}

TEST(Int128ComparisonTest, Equal) {
    int128_t a(10);
    int128_t b(10);
    int128_t c(-10);
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
}

TEST(Int128ComparisonTest, NotEqual) {
    int128_t a(5);
    int128_t b(6);
    EXPECT_TRUE(a != b);
}

TEST(Int128ComparisonTest, Less) {
    int128_t a(-5);
    int128_t b(5);
    EXPECT_TRUE(a < b);
    int128_t c(10);
    int128_t d(20);
    EXPECT_TRUE(c < d);
    EXPECT_FALSE(d < c);
}

TEST(Int128ComparisonTest, Greater) {
    int128_t a(100);
    int128_t b(0);
    EXPECT_TRUE(a > b);
    EXPECT_FALSE(b > a);
}

TEST(Int128ComparisonTest, LessOrEqual) {
    int128_t a(-1);
    int128_t b(0);
    EXPECT_TRUE(a <= b);
    EXPECT_TRUE(b <= b);
}

TEST(Int128ComparisonTest, GreaterOrEqual) {
    int128_t a(300);
    int128_t b(300);
    EXPECT_TRUE(a >= b);
    EXPECT_TRUE(a >= int128_t(200));
}

TEST(Int128UnaryOperatorsTest, Negate) {
    int128_t a(50);
    int128_t b = a.negation();
    EXPECT_EQ(b, int128_t(-50));
    int128_t c(-0x7FFFFFFFFFFFFFFFLL);
    int128_t d = c.negation();
    EXPECT_EQ(d.lo, 0x7FFFFFFFFFFFFFFFULL);
    EXPECT_EQ(d.hi, 0u);
}

TEST(Int128UnaryOperatorsTest, BitwiseNot) {
    int128_t a(0ULL, static_cast<uint64_t>(0xF0F0ULL));
    int128_t b = ~a;
    EXPECT_EQ(b.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(b.lo, 0xFFFFFFFFFFFF0F0FULL);
}

TEST(Int128UnaryOperatorsTest, PreIncrement) {
    int128_t a(5);
    ++a;
    EXPECT_EQ(a, int128_t(6));
    int128_t b(-1);
    ++b;
    EXPECT_EQ(b, int128_t(0));
}

TEST(Int128UnaryOperatorsTest, PreDecrement) {
    int128_t a(10);
    --a;
    EXPECT_EQ(a, int128_t(9));
    int128_t b(0);
    --b;
    EXPECT_EQ(b, int128_t(-1));
}

TEST(Int128ArithmeticTest, AddAssign) {
    int128_t a(100);
    a += int128_t(50);
    EXPECT_EQ(a, int128_t(150));
    int128_t b(-10);
    b += int128_t(5);
    EXPECT_EQ(b, int128_t(-5));
}

TEST(Int128ArithmeticTest, SubAssign) {
    int128_t a(100);
    a -= int128_t(30);
    EXPECT_EQ(a, int128_t(70));
    int128_t b(-5);
    b -= int128_t(-5);
    EXPECT_EQ(b, int128_t(0));
}

TEST(Int128ArithmeticTest, MulAssign) {
    int128_t a(6);
    a *= int128_t(-7);
    EXPECT_EQ(a, int128_t(-42));
    int128_t b(-2);
    b *= int128_t(-3);
    EXPECT_EQ(b, int128_t(6));
}

TEST(Int128ArithmeticTest, DivAssign) {
    int128_t a(100);
    a /= int128_t(3);
    EXPECT_EQ(a, int128_t(33));
    int128_t b(-100);
    b /= int128_t(3);
    EXPECT_EQ(b, int128_t(-33));
    int128_t c(-100);
    c /= int128_t(-3);
    EXPECT_EQ(c, int128_t(33));
}

TEST(Int128ArithmeticTest, ModAssign) {
    int128_t a(100);
    a %= int128_t(7);
    EXPECT_EQ(a, int128_t(2));
    int128_t b(-100);
    b %= int128_t(7);
    EXPECT_EQ(b, int128_t(-2));
}

TEST(Int128ArithmeticTest, SubtractFreeFunction) {
    int128_t a(10);
    int128_t b(20);
    EXPECT_EQ(a - b, int128_t(-10));
}

TEST(Int128BitwiseTest, AndAssign) {
    int128_t a(0xFFFF0000ULL, static_cast<uint64_t>(0x0000FFFFULL));
    int128_t b(0x00FF00FFULL, static_cast<uint64_t>(0xFF00FF00ULL));
    a &= b;
    EXPECT_EQ(a.hi, 0x00FF0000u);
    EXPECT_EQ(a.lo, 0x0000FF00u);
}

TEST(Int128BitwiseTest, OrAssign) {
    int128_t a(0x0F0F0F0FULL, static_cast<uint64_t>(0xF0F0F0F0ULL));
    int128_t b(0xF0F0F0F0ULL, static_cast<uint64_t>(0x0F0F0F0FULL));
    a |= b;
    EXPECT_EQ(a.hi, 0xFFFFFFFFu);
    EXPECT_EQ(a.lo, 0xFFFFFFFFu);
}

TEST(Int128BitwiseTest, XorAssign) {
    int128_t a(0xAAAAAAAAAAAAAAAAULL, static_cast<uint64_t>(0x5555555555555555ULL));
    a ^= int128_t(0xFFFFFFFFFFFFFFFFULL, static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFULL));
    EXPECT_EQ(a.hi, 0x5555555555555555ULL);
    EXPECT_EQ(a.lo, 0xAAAAAAAAAAAAAAAAULL);
}

TEST(Int128BitwiseTest, LeftShiftAssign) {
    int128_t a(0ULL, static_cast<uint64_t>(1ULL));
    a <<= 64;
    EXPECT_EQ(a.hi, 1u);
    EXPECT_EQ(a.lo, 0u);
}

TEST(Int128BitwiseTest, ArithmeticRightShiftAssign) {
    int128_t pos(0x7FFFFFFFFFFFFFFFULL, static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFULL));
    pos >>= 64;
    EXPECT_EQ(pos.hi, 0u);
    EXPECT_EQ(pos.lo, 0x7FFFFFFFFFFFFFFFULL);
    int128_t neg(-1);
    neg >>= 64;
    EXPECT_EQ(neg.hi, 0xFFFFFFFFFFFFFFFFULL);
    EXPECT_EQ(neg.lo, 0xFFFFFFFFFFFFFFFFULL);
    int128_t smallNeg(-100);
    smallNeg >>= 2;
    EXPECT_EQ(smallNeg, int128_t(-25));
}

TEST(Int128BitwiseTest, ShiftMoreThan128) {
    int128_t a(-1);
    a >>= 128;
    EXPECT_EQ(a, int128_t(-1));
    int128_t b(1);
    b <<= 128;
    EXPECT_EQ(b, int128_t(0));
}

TEST(Int128StaticMethodsTest, MinMax) {
    EXPECT_EQ(int128_t::min(), int128_t(0x8000000000000000ULL, static_cast<uint64_t>(0ULL)));
    EXPECT_EQ(int128_t::max(), int128_t(0x7FFFFFFFFFFFFFFFULL, static_cast<uint64_t>(0xFFFFFFFFFFFFFFFFULL)));
}

TEST(Int128StaticMethodsTest, Parse) {
    auto a = integer128::parse("-12345");
    EXPECT_EQ(a, integer128(int128_t(-12345)));
}

TEST(Int128StaticMethodsTest, ToString) {
    int128_t a = int128_t::min();
    string s = integer128::to_string(a);
    EXPECT_FALSE(s.empty());
    int128_t b = to_int128(s.view());
    EXPECT_EQ(a, b);
}

TEST(Int128StaticMethodsTest, ToHash) {
    int128_t a(-123);
    size_t h = a.to_hash();
    EXPECT_NE(h, 0u);
    int128_t b(-123);
    EXPECT_EQ(a.to_hash(), b.to_hash());
}

TEST(Int128LiteralTest, Int128Literal) {
    auto a = 42_i128;
    EXPECT_EQ(a, int128_t(42));
}

TEST(Int128LiteralTest, Int128StringLiteral) {
    auto a = "-170141183460469231731687303715884105728"_i128;
    EXPECT_EQ(a, int128_t::min());
}

TEST(Int128ExceptionTest, DivisionByZero) {
    int128_t a(10);
    EXPECT_THROW(a /= int128_t(0), math_exception);
    EXPECT_THROW(a %= int128_t(0), math_exception);
}

TEST(Int128ExceptionTest, InvalidString) { EXPECT_THROW(integer128("abc"_s), typecast_exception); }

TEST(GlobalConvertersTest, ToUint128) {
    auto val = to_uint128("42");
    EXPECT_EQ(val, uint128_t(42));
    size_t idx = 0;
    ignore = to_uint128("1010", &idx, 2);
    EXPECT_EQ(idx, 4u);
}

TEST(GlobalConvertersTest, ToInt128) {
    auto val = to_int128("-123");
    EXPECT_EQ(val, int128_t(-123));
    size_t idx = 0;
    ignore = to_int128("-FF", &idx, 16);
    EXPECT_EQ(idx, 3u);
}

#ifdef NEFORCE_COMPILER_GCC
#    define __NEFORCE_I128_EQ_PROP(trait_prop, std_prop, T, BT) \
        EXPECT_EQ(numeric_traits<T>::trait_prop, std::numeric_limits<BT>::std_prop)

class Int128BuiltinComparisonTest : public ::testing::Test {};

TEST_F(Int128BuiltinComparisonTest, Min) {
    const auto builtin = std::numeric_limits<__int128>::min();
    const auto custom = numeric_traits<int128_t>::min();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(static_cast<unsigned __int128>(builtin) >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Int128BuiltinComparisonTest, Max) {
    const auto builtin = std::numeric_limits<__int128>::max();
    const auto custom = numeric_traits<int128_t>::max();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(static_cast<unsigned __int128>(builtin) >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Int128BuiltinComparisonTest, Lowest) {
    const auto builtin = std::numeric_limits<__int128>::lowest();
    const auto custom = numeric_traits<int128_t>::lowest();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(static_cast<unsigned __int128>(builtin) >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Int128BuiltinComparisonTest, Epsilon) { EXPECT_EQ(numeric_traits<int128_t>::epsilon(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, RoundError) { EXPECT_EQ(numeric_traits<int128_t>::round_error(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, Infinity) { EXPECT_EQ(numeric_traits<int128_t>::infinity(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, QuietNaN) { EXPECT_EQ(numeric_traits<int128_t>::quiet_nan(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, SignalingNaN) { EXPECT_EQ(numeric_traits<int128_t>::signaling_nan(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, DenormMin) { EXPECT_EQ(numeric_traits<int128_t>::denorm_min(), int128_t(0)); }

TEST_F(Int128BuiltinComparisonTest, StaticProperties) {
    __NEFORCE_I128_EQ_PROP(is_specialized, is_specialized, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_signed, is_signed, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_integer, is_integer, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_exact, is_exact, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_bounded, is_bounded, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_modulo, is_modulo, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(radix, radix, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(digits, digits, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(digits10, digits10, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(max_digits10, max_digits10, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(min_exponent, min_exponent, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(min_exponent10, min_exponent10, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(max_exponent, max_exponent, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(max_exponent10, max_exponent10, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(has_infinity, has_infinity, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(has_quiet_nan, has_quiet_NaN, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(has_signaling_nan, has_signaling_NaN, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(is_iec559, is_iec559, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(traps, traps, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(has_denorm_loss, has_denorm_loss, int128_t, __int128);
    __NEFORCE_I128_EQ_PROP(tinyness_before, tinyness_before, int128_t, __int128);
    EXPECT_EQ(static_cast<int>(numeric_traits<int128_t>::has_denorm),
              static_cast<int>(std::numeric_limits<__int128>::has_denorm));
    EXPECT_EQ(static_cast<int>(numeric_traits<int128_t>::round_style),
              static_cast<int>(std::numeric_limits<__int128>::round_style));
}

class Uint128BuiltinComparisonTest : public ::testing::Test {};

TEST_F(Uint128BuiltinComparisonTest, Min) {
    const auto builtin = std::numeric_limits<unsigned __int128>::min();
    const auto custom = numeric_traits<uint128_t>::min();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(builtin >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Uint128BuiltinComparisonTest, Max) {
    const auto builtin = std::numeric_limits<unsigned __int128>::max();
    const auto custom = numeric_traits<uint128_t>::max();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(builtin >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Uint128BuiltinComparisonTest, Lowest) {
    const auto builtin = std::numeric_limits<unsigned __int128>::lowest();
    const auto custom = numeric_traits<uint128_t>::lowest();
    EXPECT_EQ(custom.hi, static_cast<uint64_t>(builtin >> 64));
    EXPECT_EQ(custom.lo, static_cast<uint64_t>(builtin));
}

TEST_F(Uint128BuiltinComparisonTest, Epsilon) { EXPECT_EQ(numeric_traits<uint128_t>::epsilon(), uint128_t(0ULL)); }

TEST_F(Uint128BuiltinComparisonTest, RoundError) {
    EXPECT_EQ(numeric_traits<uint128_t>::round_error(), uint128_t(0ULL));
}

TEST_F(Uint128BuiltinComparisonTest, Infinity) { EXPECT_EQ(numeric_traits<uint128_t>::infinity(), uint128_t(0ULL)); }

TEST_F(Uint128BuiltinComparisonTest, QuietNaN) { EXPECT_EQ(numeric_traits<uint128_t>::quiet_nan(), uint128_t(0ULL)); }

TEST_F(Uint128BuiltinComparisonTest, SignalingNaN) {
    EXPECT_EQ(numeric_traits<uint128_t>::signaling_nan(), uint128_t(0ULL));
}

TEST_F(Uint128BuiltinComparisonTest, DenormMin) { EXPECT_EQ(numeric_traits<uint128_t>::denorm_min(), uint128_t(0ULL)); }

TEST_F(Uint128BuiltinComparisonTest, StaticProperties) {
    __NEFORCE_I128_EQ_PROP(is_specialized, is_specialized, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_signed, is_signed, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_integer, is_integer, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_exact, is_exact, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_bounded, is_bounded, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_modulo, is_modulo, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(radix, radix, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(digits, digits, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(digits10, digits10, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(max_digits10, max_digits10, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(min_exponent, min_exponent, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(min_exponent10, min_exponent10, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(max_exponent, max_exponent, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(max_exponent10, max_exponent10, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(has_infinity, has_infinity, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(has_quiet_nan, has_quiet_NaN, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(has_signaling_nan, has_signaling_NaN, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(is_iec559, is_iec559, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(traps, traps, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(has_denorm_loss, has_denorm_loss, uint128_t, unsigned __int128);
    __NEFORCE_I128_EQ_PROP(tinyness_before, tinyness_before, uint128_t, unsigned __int128);
    EXPECT_EQ(static_cast<int>(numeric_traits<uint128_t>::has_denorm),
              static_cast<int>(std::numeric_limits<unsigned __int128>::has_denorm));
    EXPECT_EQ(static_cast<int>(numeric_traits<uint128_t>::round_style),
              static_cast<int>(std::numeric_limits<unsigned __int128>::round_style));
}

#    undef __NEFORCE_I128_EQ_PROP
#endif // NEFORCE_COMPILER_GCC

TEST(Uint128ExtraTest, ShiftZeroHighAmountsAndDiv64Remainder) {
    uint128_t value(UINT64_C(0x0123456789ABCDEF), UINT64_C(0xFEDCBA9876543210));
    uint128_t copy = value;
    copy <<= 0;
    EXPECT_EQ(copy, value);
    copy = value;
    copy >>= 0;
    EXPECT_EQ(copy, value);
    copy = value;
    copy <<= 64;
    EXPECT_EQ(copy.hi, value.lo);
    EXPECT_EQ(copy.lo, 0u);
    copy = value;
    copy >>= 64;
    EXPECT_EQ(copy.lo, value.hi);
    EXPECT_EQ(copy.hi, 0u);
    copy = value;
    copy <<= 200;
    EXPECT_EQ(copy.hi, 0u);
    EXPECT_EQ(copy.lo, 0u);
    copy = value;
    copy >>= 200;
    EXPECT_EQ(copy.hi, 0u);
    EXPECT_EQ(copy.lo, 0u);
    copy = value;
    copy <<= 5;
    EXPECT_EQ(copy.lo, value.lo << 5);
    EXPECT_EQ(copy.hi, (value.hi << 5) | (value.lo >> 59));
    copy = value;
    copy >>= 5;
    EXPECT_EQ(copy.lo, (value.lo >> 5) | (value.hi << 59));
    EXPECT_EQ(copy.hi, value.hi >> 5);

    uint64_t remainder = 0;
    uint128_t low_only(0, 100);
    EXPECT_EQ(low_only.div64(7, &remainder), 14u);
    EXPECT_EQ(remainder, 2u);
    EXPECT_EQ(low_only.div64(7), 14u);
    uint128_t high_part(1, 0);
    remainder = 99;
    EXPECT_EQ(high_part.div64(2, &remainder), UINT64_C(0x8000000000000000));
    EXPECT_EQ(remainder, 0u);
    uint128_t high_rem(3, 10);
    remainder = 0;
    EXPECT_EQ(high_rem.div64(5, &remainder), UINT64_C(0x999999999999999B));
    EXPECT_EQ(remainder, 3u);
}

TEST(Int128ExtraTest, ArithmeticShiftAndSignedDivisionModes) {
    int128_t value(-8);
    value >>= 0;
    EXPECT_EQ(value, int128_t(-8));
    value >>= 1;
    EXPECT_EQ(value, int128_t(-4));
    value = int128_t(8);
    value >>= 1;
    EXPECT_EQ(value, int128_t(4));
    value = int128_t(-1);
    value >>= 200;
    EXPECT_EQ(value, int128_t(-1));
    value = int128_t(1);
    value >>= 200;
    EXPECT_EQ(value, int128_t(0));
    value = int128_t(-1024);
    value >>= 70;
    EXPECT_EQ(value, int128_t(-1));
    value = int128_t(1024);
    value >>= 70;
    EXPECT_EQ(value, int128_t(0));
    value = int128_t(-1);
    value <<= 0;
    EXPECT_EQ(value, int128_t(-1));
    value <<= 4;
    EXPECT_EQ(value, int128_t(-16));

    EXPECT_EQ(int128_t(-7) / int128_t(2), int128_t(-3));
    EXPECT_EQ(int128_t(-7) % int128_t(2), int128_t(-1));
    EXPECT_EQ(int128_t(7) / int128_t(-2), int128_t(-3));
    EXPECT_EQ(int128_t(7) % int128_t(-2), int128_t(1));
    EXPECT_EQ(int128_t(-7) / int128_t(-2), int128_t(3));
    EXPECT_EQ(int128_t(-7) % int128_t(-2), int128_t(-1));
    EXPECT_EQ(int128_t(7) / int128_t(2), int128_t(3));
    EXPECT_EQ(int128_t(7) % int128_t(2), int128_t(1));
}

TEST(Int128BitwiseTest, PositiveShiftBy128BecomesZero) {
    int128_t value(1);
    value >>= 128;
    EXPECT_EQ(value, int128_t(0));
}

TEST(Int128BitwiseTest, MinimumShiftsBy128ToAllOnes) {
    int128_t value(0x8000000000000000ULL, static_cast<uint64_t>(0ULL));
    value >>= 128;
    EXPECT_EQ(value, int128_t(-1));
}
