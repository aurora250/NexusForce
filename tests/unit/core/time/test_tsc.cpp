#include "../../../../src/core/time/tsc_detail.hpp"
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/tsc.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(TscCounterTest, CpuidFlagsDetermineInvariantSupport) {
    inner::tsc_detail::cpuid_info info;
    info.max_extended_leaf = 0x80000007U;
    info.leaf1_edx = 1U << 4;
    info.leaf7_edx = 1U << 8;
    EXPECT_TRUE(inner::tsc_detail::is_invariant_tsc_supported(info));

    info.max_extended_leaf = 0x80000006U;
    EXPECT_FALSE(inner::tsc_detail::is_invariant_tsc_supported(info));

    info.max_extended_leaf = 0x80000007U;
    info.leaf1_edx = 0;
    EXPECT_FALSE(inner::tsc_detail::is_invariant_tsc_supported(info));

    info.leaf1_edx = 1U << 4;
    info.leaf7_edx = 0;
    EXPECT_FALSE(inner::tsc_detail::is_invariant_tsc_supported(info));

    info.leaf7_edx = 1U << 8;
    EXPECT_TRUE(inner::tsc_detail::is_invariant_tsc_supported(info));
}

TEST(TscCounterTest, InitializeIsIdempotentAndReportsAvailability) {
    const bool first = tsc_counter::initialize();
    const bool second = tsc_counter::initialize();
    EXPECT_EQ(first, second);
    EXPECT_EQ(tsc_counter::is_available(), first);
    if (first) {
        EXPECT_GT(tsc_counter::ticks_per_second(), uint64_t(0));
    } else {
        EXPECT_EQ(tsc_counter::ticks_per_second(), uint64_t(0));
        EXPECT_EQ(tsc_counter::to_nanoseconds(1'000'000).count(), 0);
    }
#ifndef NEFORCE_ARCH_X86
    EXPECT_EQ(tsc_counter::read_serialized(), uint64_t(0));
    EXPECT_EQ(tsc_counter::read_relaxed(), uint64_t(0));
#endif
}

TEST(TscCounterTest, UnavailablePlatformReturnsZero) {
#ifdef NEFORCE_ARCH_X86
    GTEST_SKIP() << "x86 platform may provide TSC";
#else
    EXPECT_FALSE(tsc_counter::initialize());
    EXPECT_FALSE(tsc_counter::is_available());
    EXPECT_EQ(tsc_counter::ticks_per_second(), uint64_t(0));
    EXPECT_EQ(tsc_counter::to_nanoseconds(12345).count(), 0);
    EXPECT_EQ(tsc_counter::read_serialized(), uint64_t(0));
    EXPECT_EQ(tsc_counter::read_relaxed(), uint64_t(0));
#endif
}

TEST(TscCounterTest, CalibratedRateConvertsTickDeltas) {
    if (!tsc_counter::initialize()) {
        GTEST_SKIP() << "TSC is unavailable";
    }
    const uint64_t rate = tsc_counter::ticks_per_second();
    ASSERT_GT(rate, uint64_t(0));
    EXPECT_EQ(tsc_counter::to_nanoseconds(0).count(), 0);
    EXPECT_EQ(tsc_counter::to_nanoseconds(rate).count(), 1'000'000'000LL);
    EXPECT_EQ(tsc_counter::to_nanoseconds(rate * 2).count(), 2'000'000'000LL);

    const int64_t half_nanoseconds = tsc_counter::to_nanoseconds(rate + rate / 2).count();
    const int64_t half_difference = half_nanoseconds > 1'500'000'000LL ? half_nanoseconds - 1'500'000'000LL
                                                                       : 1'500'000'000LL - half_nanoseconds;
    EXPECT_LE(half_difference, 2LL);

    const int64_t maximum_nanoseconds = tsc_counter::to_nanoseconds(numeric_traits<uint64_t>::max()).count();
    EXPECT_GT(maximum_nanoseconds, 0);
}

TEST(TscCounterTest, CalibratedElapsedMatchesSteadyClock) {
    if (!tsc_counter::initialize()) {
        GTEST_SKIP() << "TSC is unavailable";
    }
    const auto steady_start = steady_clock::now();
    const uint64_t ticks_start = tsc_counter::read_serialized();
    this_thread::sleep_for_ms(50);
    const uint64_t ticks_end = tsc_counter::read_serialized();
    const auto steady_end = steady_clock::now();

    const uint64_t ticks = ticks_end - ticks_start;
    ASSERT_GT(ticks, uint64_t(0));
    const int64_t tsc_nanoseconds = tsc_counter::to_nanoseconds(ticks).count();
    const int64_t steady_nanoseconds = (steady_end - steady_start).count();
    const int64_t difference = tsc_nanoseconds > steady_nanoseconds ? tsc_nanoseconds - steady_nanoseconds
                                                                    : steady_nanoseconds - tsc_nanoseconds;
    EXPECT_LE(difference, steady_nanoseconds / 50 + 2'000'000LL);
}

TEST(TscCounterTest, SerializedReadsAdvanceOnStableCore) {
    if (!tsc_counter::initialize()) {
        GTEST_SKIP() << "TSC is unavailable";
    }
    uint64_t previous = tsc_counter::read_serialized();
    int64_t cpu = this_thread::current_cpu();
    for (int sample = 0; sample < 4096; ++sample) {
        const uint64_t current = tsc_counter::read_serialized();
        const int64_t next_cpu = this_thread::current_cpu();
        if (cpu < 0 || next_cpu < 0 || next_cpu == cpu) {
            EXPECT_GE(current, previous);
        }
        previous = current;
        cpu = next_cpu;
    }
}

TEST(TscCounterTest, RelaxedReadsAdvanceOnStableCore) {
    if (!tsc_counter::initialize()) {
        GTEST_SKIP() << "TSC is unavailable";
    }
    uint64_t previous = tsc_counter::read_relaxed();
    int64_t cpu = this_thread::current_cpu();
    for (int sample = 0; sample < 4096; ++sample) {
        const uint64_t current = tsc_counter::read_relaxed();
        const int64_t next_cpu = this_thread::current_cpu();
        if (cpu < 0 || next_cpu < 0 || next_cpu == cpu) {
            EXPECT_GE(current, previous);
        }
        previous = current;
        cpu = next_cpu;
    }
}
