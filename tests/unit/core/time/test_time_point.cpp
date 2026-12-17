#include <NeForce/core/sync/futex.hpp>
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

TEST(TimePointTest, WideningConstructionAndComparisonOperators) {
    const time_point<system_clock, milliseconds> fine(milliseconds(3000));
    EXPECT_EQ(fine.to_sec().since_epoch().count(), 3);
    EXPECT_EQ(fine.to_milli().since_epoch().count(), 3000);
    EXPECT_EQ(fine.to_micro().since_epoch().count(), 3000000);
    EXPECT_EQ(fine.to_nano().since_epoch().count(), 3000000000LL);
    EXPECT_EQ(fine.to_minu().since_epoch().count(), 0);
    EXPECT_EQ(fine.to_hour().since_epoch().count(), 0);
    EXPECT_EQ(fine.to_day().since_epoch().count(), 0);
    EXPECT_EQ(fine.to_week().since_epoch().count(), 0);
    EXPECT_EQ(fine.to_year().since_epoch().count(), 0);
    EXPECT_EQ(fine.to_month().since_epoch().count(), 0);
    const time_point<system_clock, milliseconds> later(seconds(4));
    EXPECT_TRUE(fine < later);
    EXPECT_TRUE(fine <= later);
    EXPECT_TRUE(later > fine);
    EXPECT_TRUE(later >= fine);
    EXPECT_TRUE(fine != later);
    EXPECT_FALSE(fine == later);
    EXPECT_EQ((later - fine).count(), 1000);
    auto mutated = fine;
    mutated += seconds(1);
    EXPECT_EQ(mutated.since_epoch().count(), 4000);
    mutated -= milliseconds(500);
    EXPECT_EQ(mutated.since_epoch().count(), 3500);
    EXPECT_EQ((mutated++).since_epoch().count(), 3500);
    EXPECT_EQ((++mutated).since_epoch().count(), 3502);
    EXPECT_EQ((mutated--).since_epoch().count(), 3502);
    EXPECT_EQ((--mutated).since_epoch().count(), 3500);
}

TEST(ClocksTest, RelativeTimeConversionBoundaries) {
    using namespace neforce;
    const milliseconds immediate = relative_time(-10, 0, false);
    EXPECT_EQ(immediate.count(), 0);
    const milliseconds monotonic_immediate = relative_time(-10, 0, true);
    EXPECT_EQ(monotonic_immediate.count(), 0);
    const milliseconds tiny = relative_time(0, 1, false);
    EXPECT_GE(tiny.count(), 0);
    const auto steady_now_s = steady_clock::now().since_epoch().to_sec();
    const milliseconds monotonic_future = relative_time(steady_now_s.count() + 100, 0, true);
    EXPECT_GT(monotonic_future.count(), 0);
    const seconds now_s = system_clock::to_seconds(system_clock::now());
    const milliseconds future = relative_time(now_s.count() + 100, 0, false);
    EXPECT_GT(future.count(), 0);
    EXPECT_LE(future.count(), 100000);
    const int64_t far_seconds = 60LL * 86400LL * 2LL;
    constexpr int64_t max_timeout = static_cast<int64_t>(numeric_traits<platform_wait_t>::max()) - 1;
    const milliseconds saturated = relative_time(now_s.count() + far_seconds, 0, false);
    EXPECT_EQ(saturated.count(), max_timeout);
    const milliseconds monotonic_saturated = relative_time(steady_now_s.count() + far_seconds, 0, true);
    EXPECT_EQ(monotonic_saturated.count(), max_timeout);
    EXPECT_EQ(steady_clock::to_system(steady_clock::now()).since_epoch().count() > 0, true);
}
