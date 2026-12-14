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
