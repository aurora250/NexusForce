#include "../../../../src/core/time/hardware_counter_engine.hpp"
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/hardware_counter.hpp>
#include <NeForce/core/time/tsc.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    uint64_t read_steady_nanoseconds() noexcept {
        return static_cast<uint64_t>(steady_clock::now().since_epoch().count());
    }

    uint64_t read_constant_ticks() noexcept { return 12345; }

    bool detect_true() noexcept { return true; }
    bool detect_false() noexcept { return false; }
} // namespace


TEST(HardwareCounterTest, BackendSupportMatchesTarget) {
#if defined(NEFORCE_ARCH_X86) ||                                                                                     \
        (defined(NEFORCE_ARCH_AARCH64) && (!defined(NEFORCE_PLATFORM_WINDOWS) || defined(NEFORCE_COMPILER_MSVC))) || \
        (defined(NEFORCE_ARCH_RISCV) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX)) ||         \
        (defined(NEFORCE_ARCH_LOONGARCH) && defined(NEFORCE_ARCH_BITS_64) && defined(NEFORCE_PLATFORM_LINUX))
    EXPECT_TRUE(hardware_counter::has_backend());
#else
    EXPECT_FALSE(hardware_counter::has_backend());
#endif
}

TEST(HardwareCounterTest, InitializeIsIdempotentAndReportsAvailability) {
    const bool first = hardware_counter::initialize();
    const bool second = hardware_counter::initialize();
    EXPECT_EQ(first, second);
    EXPECT_EQ(hardware_counter::is_available(), first);
    if (!hardware_counter::has_backend()) {
        EXPECT_FALSE(first);
        EXPECT_EQ(hardware_counter::read_serialized(), uint64_t(0));
        EXPECT_EQ(hardware_counter::read_relaxed(), uint64_t(0));
    }
    if (first) {
        EXPECT_GT(hardware_counter::ticks_per_second(), uint64_t(0));
    } else {
        EXPECT_EQ(hardware_counter::ticks_per_second(), uint64_t(0));
        EXPECT_EQ(hardware_counter::to_nanoseconds(1'000'000).count(), 0);
    }
}

TEST(HardwareCounterTest, UnsupportedBuildReturnsZero) {
    if (hardware_counter::has_backend()) {
        GTEST_SKIP() << "hardware counter backend is compiled in for this platform";
    }
    EXPECT_FALSE(hardware_counter::initialize());
    EXPECT_FALSE(hardware_counter::is_available());
    EXPECT_EQ(hardware_counter::ticks_per_second(), uint64_t(0));
    EXPECT_EQ(hardware_counter::to_nanoseconds(12345).count(), 0);
    EXPECT_EQ(hardware_counter::read_serialized(), uint64_t(0));
    EXPECT_EQ(hardware_counter::read_relaxed(), uint64_t(0));
}

TEST(HardwareCounterTest, CalibratedRateConvertsTickDeltas) {
    if (!hardware_counter::initialize()) {
        GTEST_SKIP() << "hardware counter is unavailable";
    }
    const uint64_t rate = hardware_counter::ticks_per_second();
    ASSERT_GT(rate, uint64_t(0));
    EXPECT_EQ(hardware_counter::to_nanoseconds(0).count(), 0);
    EXPECT_EQ(hardware_counter::to_nanoseconds(rate).count(), 1'000'000'000LL);
    EXPECT_EQ(hardware_counter::to_nanoseconds(rate * 2).count(), 2'000'000'000LL);

    const int64_t half_nanoseconds = hardware_counter::to_nanoseconds(rate + rate / 2).count();
    const int64_t half_difference = half_nanoseconds > 1'500'000'000LL ? half_nanoseconds - 1'500'000'000LL
                                                                       : 1'500'000'000LL - half_nanoseconds;
    const int64_t half_tolerance = 2LL + static_cast<int64_t>(500'000'000ULL / rate);
    EXPECT_LE(half_difference, half_tolerance);

    EXPECT_GT(hardware_counter::to_nanoseconds(numeric_traits<uint64_t>::max()).count(), 0);
}

TEST(HardwareCounterTest, CalibratedElapsedMatchesSteadyClock) {
    if (!hardware_counter::initialize()) {
        GTEST_SKIP() << "hardware counter is unavailable";
    }
    const auto steady_start = steady_clock::now();
    const uint64_t ticks_start = hardware_counter::read_serialized();
    this_thread::sleep_for_ms(50);
    const uint64_t ticks_end = hardware_counter::read_serialized();
    const auto steady_end = steady_clock::now();

    const uint64_t ticks = ticks_end - ticks_start;
    ASSERT_GT(ticks, uint64_t(0));
    const int64_t counter_nanoseconds = hardware_counter::to_nanoseconds(ticks).count();
    const int64_t steady_nanoseconds = (steady_end - steady_start).count();
    const int64_t difference = counter_nanoseconds > steady_nanoseconds ? counter_nanoseconds - steady_nanoseconds
                                                                        : steady_nanoseconds - counter_nanoseconds;
    EXPECT_LE(difference, steady_nanoseconds / 50 + 2'000'000LL);
}

TEST(HardwareCounterTest, SerializedReadsAdvanceOnStableCore) {
    if (!hardware_counter::initialize()) {
        GTEST_SKIP() << "hardware counter is unavailable";
    }
    uint64_t previous = hardware_counter::read_serialized();
    int64_t cpu = this_thread::current_cpu();
    for (int sample = 0; sample < 4096; ++sample) {
        const uint64_t current = hardware_counter::read_serialized();
        const int64_t next_cpu = this_thread::current_cpu();
        if (cpu < 0 || next_cpu < 0 || next_cpu == cpu) {
            EXPECT_GE(current, previous);
        }
        previous = current;
        cpu = next_cpu;
    }
}

TEST(HardwareCounterTest, RelaxedReadsAdvanceOnStableCore) {
    if (!hardware_counter::initialize()) {
        GTEST_SKIP() << "hardware counter is unavailable";
    }
    uint64_t previous = hardware_counter::read_relaxed();
    int64_t cpu = this_thread::current_cpu();
    for (int sample = 0; sample < 4096; ++sample) {
        const uint64_t current = hardware_counter::read_relaxed();
        const int64_t next_cpu = this_thread::current_cpu();
        if (cpu < 0 || next_cpu < 0 || next_cpu == cpu) {
            EXPECT_GE(current, previous);
        }
        previous = current;
        cpu = next_cpu;
    }
}

TEST(HardwareCounterTest, CounterDetailValidatesSampleRates) {
    uint64_t rate = 0;
    EXPECT_FALSE(inner::counter_detail::make_sample_rate(0, 1000, 4'999'999, rate));
    EXPECT_TRUE(inner::counter_detail::make_sample_rate(0, 1000, 5'000'000, rate));
    EXPECT_EQ(rate, 200'000U);

    EXPECT_FALSE(inner::counter_detail::make_sample_rate(100, 100, 5'000'000, rate));
    EXPECT_FALSE(inner::counter_detail::make_sample_rate(100, 99, 5'000'000, rate));

    const uint64_t max_ticks = numeric_traits<uint64_t>::max() / 1'000'000'000ULL;
    EXPECT_FALSE(inner::counter_detail::make_sample_rate(0, max_ticks + 1, 5'000'000'000LL, rate));
    EXPECT_TRUE(inner::counter_detail::make_sample_rate(0, max_ticks, 5'000'000'000LL, rate));

    EXPECT_FALSE(inner::counter_detail::make_sample_rate(0, 999, 10'000'000, rate));
    EXPECT_TRUE(inner::counter_detail::make_sample_rate(0, 1000, 10'000'000, rate));
    EXPECT_EQ(rate, 100'000U);
    EXPECT_FALSE(inner::counter_detail::make_sample_rate(0, 100'000'001, 10'000'000, rate));
    EXPECT_TRUE(inner::counter_detail::make_sample_rate(0, 100'000'000, 10'000'000, rate));
    EXPECT_EQ(rate, 10'000'000'000ULL);
}

TEST(HardwareCounterTest, CounterDetailSummarizesSamples) {
    uint64_t rate = 0;
    uint64_t too_few[3] = {};
    EXPECT_FALSE(inner::counter_detail::summarize_samples(too_few, 2, rate));

    uint64_t unsorted[3] = {1000, 990, 1000};
    EXPECT_TRUE(inner::counter_detail::summarize_samples(unsorted, 3, rate));
    EXPECT_EQ(rate, 1000U);
    EXPECT_EQ(unsorted[0], 990U);
    EXPECT_EQ(unsorted[1], 1000U);
    EXPECT_EQ(unsorted[2], 1000U);

    uint64_t inconsistent[3] = {1000, 2000, 3000};
    EXPECT_FALSE(inner::counter_detail::summarize_samples(inconsistent, 3, rate));

    uint64_t boundary_ok[3] = {10'000, 9900, 10'000};
    EXPECT_TRUE(inner::counter_detail::summarize_samples(boundary_ok, 3, rate));
    EXPECT_EQ(rate, 10'000U);

    uint64_t boundary_fail[3] = {10'000, 9899, 10'000};
    EXPECT_FALSE(inner::counter_detail::summarize_samples(boundary_fail, 3, rate));

    uint64_t spread[4] = {10'000, 20'000, 30'000, 40'000};
    EXPECT_FALSE(inner::counter_detail::summarize_samples(spread, 4, rate));

    uint64_t five[5] = {10'100, 10'000, 9900, 10'000, 9999};
    EXPECT_TRUE(inner::counter_detail::summarize_samples(five, 5, rate));
    EXPECT_EQ(rate, 10'000U);

    uint64_t extra_sort[4] = {1000, 990, 1000, 0};
    EXPECT_TRUE(inner::counter_detail::summarize_samples(extra_sort, 3, rate));
    EXPECT_EQ(rate, 1000U);

    uint64_t extra_consistency[4] = {10'000, 9899, 10'000, 10'000};
    EXPECT_FALSE(inner::counter_detail::summarize_samples(extra_consistency, 3, rate));
}

TEST(HardwareCounterTest, CounterDetailConvertsTicksWithSaturation) {
    constexpr uint64_t max_nanoseconds = static_cast<uint64_t>(numeric_traits<int64_t>::max());
    constexpr uint64_t max_seconds = max_nanoseconds / 1'000'000'000ULL;

    EXPECT_EQ(inner::counter_detail::to_nanoseconds(123, 0).count(), 0);
    EXPECT_EQ(inner::counter_detail::to_nanoseconds(1'500'000'000ULL, 1'000'000'000ULL).count(), 1'500'000'000LL);

    EXPECT_EQ(inner::counter_detail::to_nanoseconds(max_seconds, 1).count(),
              static_cast<int64_t>(max_seconds * 1'000'000'000ULL));
    EXPECT_EQ(inner::counter_detail::to_nanoseconds(max_seconds + 1, 1).count(), numeric_traits<int64_t>::max());

    constexpr uint64_t ticks = 9'223'372'036ULL * 1'000'000'000ULL + 900'000'000ULL;
    EXPECT_EQ(inner::counter_detail::to_nanoseconds(ticks, 1'000'000'000ULL).count(), numeric_traits<int64_t>::max());

    constexpr uint64_t just_below = 9'223'372'036ULL * 1'000'000'000ULL + 854'775'806ULL;
    EXPECT_EQ(inner::counter_detail::to_nanoseconds(just_below, 1'000'000'000ULL).count(),
              numeric_traits<int64_t>::max() - 1);
}

TEST(HardwareCounterTest, CounterEngineHandlesSyntheticBackends) {
    inner::counter_engine no_detect;
    EXPECT_FALSE(no_detect.initialize(nullptr, &read_steady_nanoseconds));
    EXPECT_FALSE(no_detect.is_available());
    EXPECT_EQ(no_detect.ticks_per_second(), uint64_t(0));
    EXPECT_EQ(no_detect.to_nanoseconds(123).count(), 0);
    EXPECT_FALSE(no_detect.initialize(&detect_true, &read_steady_nanoseconds));

    inner::counter_engine no_read;
    EXPECT_FALSE(no_read.initialize(&detect_true, nullptr));

    inner::counter_engine detect_failed;
    EXPECT_FALSE(detect_failed.initialize(&detect_false, &read_steady_nanoseconds));

    inner::counter_engine calibration_failed;
    EXPECT_FALSE(calibration_failed.initialize(&detect_true, &read_constant_ticks));
    EXPECT_FALSE(calibration_failed.is_available());
    EXPECT_EQ(calibration_failed.ticks_per_second(), uint64_t(0));

    inner::counter_engine calibrated;
    EXPECT_TRUE(calibrated.initialize(&detect_true, &read_steady_nanoseconds));
    EXPECT_TRUE(calibrated.is_available());
    const uint64_t rate = calibrated.ticks_per_second();
    EXPECT_GE(rate, 900'000'000ULL);
    EXPECT_LE(rate, 1'100'000'000ULL);
    EXPECT_EQ(calibrated.to_nanoseconds(rate).count(), 1'000'000'000LL);
    EXPECT_TRUE(calibrated.initialize(&detect_false, &read_constant_ticks));
    EXPECT_EQ(calibrated.ticks_per_second(), rate);
}

TEST(HardwareCounterTest, X86BackendMatchesTscCounter) {
#ifdef NEFORCE_ARCH_X86
    const bool hardware_available = hardware_counter::initialize();
    const bool tsc_available = tsc_counter::initialize();
    EXPECT_EQ(hardware_available, tsc_available);
    EXPECT_EQ(hardware_counter::is_available(), tsc_counter::is_available());
    if (hardware_available) {
        EXPECT_EQ(hardware_counter::ticks_per_second(), tsc_counter::ticks_per_second());
        EXPECT_EQ(hardware_counter::to_nanoseconds(1'234'567).count(), tsc_counter::to_nanoseconds(1'234'567).count());
    }
#else
    GTEST_SKIP() << "skip in non-x86 platform";
#endif
}
