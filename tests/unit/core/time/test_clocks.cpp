#include <NeForce/core/sync/futex.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreClocksTest, SystemClockSecondsRoundTripAcrossEpoch) {
    for (auto value: {-2147483649LL, -1LL, 0LL, 1LL, 2147483648LL}) {
        const auto point = system_clock::from_seconds(seconds(value));
        EXPECT_EQ(system_clock::to_seconds(point).count(), value);
        EXPECT_EQ(point.since_epoch().count(), value * 1000000000LL);
    }
}

TEST(CoreClocksTest, SteadyClockDoesNotGoBackward) {
    auto previous = steady_clock::now();
    for (int sample = 0; sample < 100; ++sample) {
        const auto current = steady_clock::now();
        EXPECT_TRUE(previous <= current);
        previous = current;
    }
}

TEST(CoreClocksTest, RelativeTimeReturnsZeroForPastAndImmediateDeadlines) {
    EXPECT_EQ(relative_time(0, 0, false).count(), 0);
    const auto sys_now = system_clock::now();
    const auto sys_sec = system_clock::to_seconds(sys_now).count();
    const auto sys_ns = sys_now.since_epoch().count() - sys_sec * 1000000000LL;
    EXPECT_EQ(relative_time(sys_sec - 5, sys_ns, false).count(), 0);
    EXPECT_EQ(relative_time(sys_sec - 1, 0, false).count(), 0);
}

TEST(CoreClocksTest, RelativeTimeConvertsFutureSystemAndMonotonicDeadlines) {
    const auto sys_now = system_clock::now();
    const auto sys_future = sys_now + seconds(2) + milliseconds(250);
    const auto sys_sec = system_clock::to_seconds(sys_future).count();
    const auto sys_ns = sys_future.since_epoch().count() - sys_sec * 1000000000LL;
    const auto sys_ms = relative_time(sys_sec, sys_ns, false);
    EXPECT_GE(sys_ms.count(), 2000);
    EXPECT_LE(sys_ms.count(), 2400);

    const auto mono_now = steady_clock::now();
    const auto mono_future = mono_now + seconds(3) + milliseconds(100);
    const auto mono_sec = mono_future.since_epoch().to_sec().count();
    const auto mono_ns = mono_future.since_epoch().count() - mono_sec * 1000000000LL;
    const auto mono_ms = relative_time(mono_sec, mono_ns, true);
    EXPECT_GE(mono_ms.count(), 3000);
    EXPECT_LE(mono_ms.count(), 3300);
}

TEST(CoreClocksTest, RelativeTimeClampsFarFutureDeadlinesToMaximumTimeout) {
    const auto mono_now = steady_clock::now();
    const auto mono_sec = mono_now.since_epoch().to_sec().count() + 100000000LL;
    const auto clamped = relative_time(mono_sec, 0, true);
    EXPECT_EQ(clamped.count(), static_cast<int64_t>(numeric_traits<platform_wait_t>::max()) - 1);
    const auto sys_sec = system_clock::to_seconds(system_clock::now()).count() + 100000000LL;
    const auto clamped_sys = relative_time(sys_sec, 0, false);
    EXPECT_EQ(clamped_sys.count(), static_cast<int64_t>(numeric_traits<platform_wait_t>::max()) - 1);
}
