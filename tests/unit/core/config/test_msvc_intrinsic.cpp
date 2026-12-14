#include <NeForce/core/config/msvc_intrinsic.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MsvcIntrinsicTest, AdditionCarriesAcrossBothWordBoundaries) {
    uint64_t result = 0;
    EXPECT_EQ(__addcarry_u64(0, 0, 0, &result), 0);
    EXPECT_EQ(result, 0U);
    EXPECT_EQ(__addcarry_u64(1, 0xffffffffULL, 0, &result), 0);
    EXPECT_EQ(result, 0x100000000ULL);
    EXPECT_EQ(__addcarry_u64(1, UINT64_MAX, UINT64_MAX, &result), 1);
    EXPECT_EQ(result, UINT64_MAX);
    EXPECT_EQ(__addcarry_u64(0, UINT64_MAX, 1, &result), 1);
    EXPECT_EQ(result, 0U);
}

TEST(MsvcIntrinsicTest, SubtractionBorrowsAcrossBothWordBoundaries) {
    uint64_t result = 0;
    EXPECT_EQ(__subborrow_u64(0, UINT64_MAX, UINT64_MAX, &result), 0);
    EXPECT_EQ(result, 0U);
    EXPECT_EQ(__subborrow_u64(1, 0x100000000ULL, 0, &result), 0);
    EXPECT_EQ(result, 0xffffffffULL);
    EXPECT_EQ(__subborrow_u64(1, 0, 0, &result), 1);
    EXPECT_EQ(result, UINT64_MAX);
    EXPECT_EQ(__subborrow_u64(1, 0, UINT64_MAX, &result), 1);
    EXPECT_EQ(result, 0U);
}

TEST(MsvcIntrinsicTest, MultiplicationPreservesBothHalves) {
    uint64_t high = UINT64_MAX;
    EXPECT_EQ(__umul128(0, UINT64_MAX, &high), 0U);
    EXPECT_EQ(high, 0U);
    EXPECT_EQ(__umul128(0x100000000ULL, 0x100000000ULL, &high), 0U);
    EXPECT_EQ(high, 1U);
    EXPECT_EQ(__umul128(UINT64_MAX, UINT64_MAX, &high), 1U);
    EXPECT_EQ(high, UINT64_MAX - 1);
    EXPECT_EQ(__umul128(0x100000001ULL, 0xffffffffULL, &high), UINT64_MAX);
    EXPECT_EQ(high, 0U);
}

TEST(MsvcIntrinsicTest, SingleWordDivisionHandlesZeroAndOptionalRemainder) {
    uint64_t remainder = UINT64_MAX;
    EXPECT_EQ(__udiv128(0, 0, UINT64_MAX, &remainder), 0U);
    EXPECT_EQ(remainder, 0U);
    EXPECT_EQ(__udiv128(0, UINT64_MAX - 1, UINT64_MAX, &remainder), 0U);
    EXPECT_EQ(remainder, UINT64_MAX - 1);
    EXPECT_EQ(__udiv128(0, UINT64_MAX, 1, nullptr), UINT64_MAX);
}

TEST(MsvcIntrinsicTest, DoubleWordDivisionWithNormalizedAndShiftedDivisors) {
    const struct {
        uint64_t high, low, divisor, quotient, remainder;
    } cases[] = {
            {1, 0, 3, 0x5555555555555555ULL, 1},
            {2, 0, 3, 0xaaaaaaaaaaaaaaaaULL, 2},
            {1, 3, 0x8000000000000000ULL, 2, 3},
            {0x7fffffffffffffffULL, UINT64_MAX, 0x8000000000000000ULL, UINT64_MAX, 0x7fffffffffffffffULL},
            {0x524144494fULL, 0x123456789abcdef0ULL, 0x147ae147ae147aULL, 0x4042fd5945c63ULL, 0xee983fa871bc2ULL},
            {0xabcdULL, 0x9876543210ULL, 0x10001ULL, 0xabcc5433ac64c9efULL, 0x6821ULL},
            {UINT64_MAX - 1, UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX - 1},
            {7, 29, 7, 4, 1},
    };
    for (const auto& item: cases) {
        SCOPED_TRACE(item.divisor);
        uint64_t remainder = UINT64_MAX;
        EXPECT_EQ(__udiv128(item.high, item.low, item.divisor, &remainder), item.quotient);
        EXPECT_EQ(remainder, item.remainder);
        EXPECT_EQ(__udiv128(item.high, item.low, item.divisor, nullptr), item.quotient);
    }
}
