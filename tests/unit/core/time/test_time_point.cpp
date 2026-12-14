#include <NeForce/core/time/time_point.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(TimePointTest, EpochAndRepresentableLimitsMatchDuration) {
    using point = time_point<system_clock, seconds>;
    EXPECT_EQ(point{}.since_epoch().count(), 0);
    EXPECT_EQ(point::min().since_epoch().count(), seconds::min().count());
    EXPECT_EQ(point::max().since_epoch().count(), seconds::max().count());
    EXPECT_TRUE(point::min() < point{});
    EXPECT_TRUE(point{} < point::max());
}

TEST(TimePointTest, MixedResolutionArithmeticCanCrossEpoch) {
    const time_point<system_clock, seconds> earlier(seconds(-2));
    const auto later = earlier + milliseconds(3500);
    EXPECT_EQ(later.since_epoch().count(), 1500);
    EXPECT_EQ((later - earlier).count(), 3500);
    EXPECT_EQ((earlier - later).count(), -3500);
    EXPECT_TRUE(earlier < later);
    EXPECT_TRUE(later - milliseconds(3500) == earlier);
}

TEST(TimePointTest, CastAndTickArithmeticHandleNegativeValues) {
    time_point<steady_clock, milliseconds> point(milliseconds(-1500));
    EXPECT_EQ(time_cast<seconds>(point).since_epoch().count(), -1);
    EXPECT_EQ((point++).since_epoch().count(), -1500);
    EXPECT_EQ((--point).since_epoch().count(), -1500);
    point += milliseconds(1500);
    EXPECT_EQ(point.since_epoch().count(), 0);
    point -= milliseconds(1);
    EXPECT_EQ(point.since_epoch().count(), -1);
}
