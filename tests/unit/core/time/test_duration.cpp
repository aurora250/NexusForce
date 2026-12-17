#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/time/clocks.hpp>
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

TEST(DurationTest, ZeroAndNegativeSleepForReturnImmediately) {
    const auto start = steady_clock::now();
    this_thread::sleep_for(seconds(0));
    this_thread::sleep_for(milliseconds(-10));
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    EXPECT_GE(elapsed.count(), 0);
    EXPECT_LT(elapsed.count(), 1000);
}

TEST(DurationTest, ArithmeticIncrementAndScalarOperators) {
    milliseconds value(100);
    EXPECT_EQ((+value).count(), 100);
    EXPECT_EQ((-value).count(), -100);
    EXPECT_EQ((value * 3).count(), 300);
    EXPECT_EQ((3 * value).count(), 300);
    EXPECT_EQ((value / 4).count(), 25);
    EXPECT_EQ((value % 30).count(), 10);
    EXPECT_EQ((value++).count(), 100);
    EXPECT_EQ(value.count(), 101);
    EXPECT_EQ((value--).count(), 101);
    EXPECT_EQ((++value).count(), 101);
    EXPECT_EQ((--value).count(), 100);
    EXPECT_TRUE(value <= milliseconds(100));
    EXPECT_TRUE(value >= milliseconds(100));
    EXPECT_FALSE(value != milliseconds(100));
    EXPECT_TRUE(milliseconds(100) != milliseconds(101));
    const milliseconds widened = seconds(2);
    EXPECT_EQ(widened.count(), 2000);
    EXPECT_EQ(floor<seconds>(milliseconds(2000)).count(), 2);
    EXPECT_EQ(ceil<seconds>(milliseconds(2000)).count(), 2);
    EXPECT_EQ(floor<seconds>(milliseconds(0)).count(), 0);
    EXPECT_EQ(ceil<seconds>(milliseconds(0)).count(), 0);
}
