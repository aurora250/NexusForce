#include <NeForce/core/time/duration.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(DurationTest, ConversionTruncatesTowardZeroAndHandlesNonIntegralPeriods) {
    using thirds = duration<int, ratio<1, 3>>;
    using fifths = duration<int, ratio<1, 5>>;
    static_assert(time_cast<seconds>(milliseconds(1999)).count() == 1);
    static_assert(time_cast<seconds>(milliseconds(-1999)).count() == -1);
    static_assert(time_cast<milliseconds>(seconds(-3)).count() == -3000);
    EXPECT_EQ(time_cast<fifths>(thirds(2)).count(), 3);
    EXPECT_EQ(time_cast<fifths>(thirds(-2)).count(), -3);
}

TEST(DurationTest, FloorAndCeilHandleBothSidesOfZero) {
    EXPECT_EQ(floor<seconds>(milliseconds(-1)).count(), -1);
    EXPECT_EQ(ceil<seconds>(milliseconds(-1)).count(), 0);
    EXPECT_EQ(floor<seconds>(milliseconds(1)).count(), 0);
    EXPECT_EQ(ceil<seconds>(milliseconds(1)).count(), 1);
    EXPECT_EQ(floor<seconds>(milliseconds(-2000)).count(), -2);
    EXPECT_EQ(ceil<seconds>(milliseconds(2000)).count(), 2);
}

TEST(DurationTest, MixedPeriodsKeepTheFinerResolution) {
    EXPECT_EQ((seconds(2) + milliseconds(1)).count(), 2001);
    EXPECT_EQ((milliseconds(1) - seconds(2)).count(), -1999);
    EXPECT_EQ(seconds(3) / milliseconds(700), 4);
    EXPECT_EQ((seconds(-3) % milliseconds(700)).count(), -200);
    EXPECT_TRUE(milliseconds(-1001) < seconds(-1));
    EXPECT_TRUE(milliseconds(1000) == seconds(1));
    EXPECT_TRUE(milliseconds(1001) > seconds(1));
}

TEST(DurationTest, MinZeroAndMaxRespectRepresentation) {
    using ticks = duration<int32_t>;
    EXPECT_EQ(ticks::min().count(), numeric_traits<int32_t>::lowest());
    EXPECT_EQ(ticks::max().count(), numeric_traits<int32_t>::max());
    EXPECT_EQ(ticks::zero().count(), 0);
    auto current = ticks::min();
    EXPECT_EQ((current++).count(), ticks::min().count());
    EXPECT_GT(current.count(), ticks::min().count());
    current = ticks::max();
    EXPECT_EQ((current--).count(), ticks::max().count());
    EXPECT_LT(current.count(), ticks::max().count());
}
