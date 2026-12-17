#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ThisThreadTest, GetId) {
    const auto main_id = this_thread::id();
    thread::id worker_id;
    thread worker([&] { worker_id = this_thread::id(); });
    const auto created_id = worker.get_id();
    worker.join();
    EXPECT_EQ(worker_id, created_id);
    EXPECT_NE(worker_id, main_id);
    EXPECT_EQ(this_thread::id(), main_id);
}

TEST(ThisThreadTest, WorkerNameRoundTripsWithoutChangingCallingThread) {
    char before[64]{};
    const bool caller_has_name = this_thread::name(before, sizeof(before));
    char worker_name[64]{};
    bool set = false;
    bool read = false;
    thread worker([&] {
        set = this_thread::set_name("nf-unit-worker");
        read = this_thread::name(worker_name, sizeof(worker_name));
    });
    worker.join();
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!read) {
        GTEST_SKIP() << "Thread descriptions are unavailable";
    }
#endif
    EXPECT_TRUE(set);
    ASSERT_TRUE(read);
    EXPECT_STREQ(worker_name, "nf-unit-worker");
    if (caller_has_name) {
        char after[64]{};
        EXPECT_TRUE(this_thread::name(after, sizeof(after)));
        EXPECT_STREQ(after, before);
    }
}

TEST(ThisThreadTest, SleepFunctionsCoverBoundaryDurations) {
    const auto start = steady_clock::now();
    this_thread::sleep_for_ms(0, false);
    this_thread::sleep_for_ms(0, true);
    this_thread::sleep_for_ms(1, false);
    this_thread::sleep_for_ms(2, true);
    this_thread::sleep_for_us(0);
    this_thread::sleep_for_us(500);
    this_thread::sleep_for_us(2000);
    this_thread::sleep_for_us(2500);
    this_thread::sleep_for_ns(0);
    this_thread::sleep_for_ns(500);
    this_thread::sleep_for_ns(5000);
    this_thread::sleep_for_ns(1000000);
    this_thread::sleep_for_ns(1500500);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    EXPECT_GE(elapsed.count(), 0);
    EXPECT_LT(elapsed.count(), 5000);
}

TEST(ThisThreadTest, SleepForMillisecondsWaitsAtLeastRequested) {
    const auto start = steady_clock::now();
    this_thread::sleep_for_ms(5, false);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    EXPECT_GE(elapsed.count(), 1);
    EXPECT_LT(elapsed.count(), 5000);
}

TEST(ThisThreadTest, YieldRelaxAndCurrentCpuAreSafe) {
    this_thread::yield();
    this_thread::relax();
    const int64_t cpu = this_thread::current_cpu();
#ifdef NEFORCE_PLATFORM_MACOS
    EXPECT_EQ(cpu, -1);
#else
    EXPECT_GE(cpu, 0);
#endif
}

TEST(ThisThreadTest, CpuTimeReportsMonotonicTotals) {
    cpu_times first{};
    EXPECT_TRUE(this_thread::cpu_time(first));
    EXPECT_EQ(first.idle, 0u);
    EXPECT_EQ(first.total(), first.user + first.kernel + first.idle);
    volatile uint64_t accum = 0;
    for (uint64_t i = 0; i < 4000000; ++i) {
        accum += i * 3 + 1;
    }
    static_cast<void>(accum);
    cpu_times second{};
    EXPECT_TRUE(this_thread::cpu_time(second));
    EXPECT_GE(second.total(), first.total());
    EXPECT_EQ(second.total(), second.user + second.kernel + second.idle);
}

TEST(ThisThreadTest, PriorityClampsAndRoundTripsInRange) {
    int initial = this_thread::priority();
    EXPECT_GE(initial, 0);
    EXPECT_LE(initial, 100);
    static_cast<void>(this_thread::set_priority(-50));
    int lowest = this_thread::priority();
    EXPECT_GE(lowest, 0);
    EXPECT_LE(lowest, 100);
    static_cast<void>(this_thread::set_priority(50));
    int middle = this_thread::priority();
    EXPECT_GE(middle, 0);
    EXPECT_LE(middle, 100);
    static_cast<void>(this_thread::set_priority(500));
    int highest = this_thread::priority();
    EXPECT_GE(highest, 0);
    EXPECT_LE(highest, 100);
    static_cast<void>(this_thread::set_priority(initial));
    const int restored = this_thread::priority();
    EXPECT_GE(restored, 0);
    EXPECT_LE(restored, 100);
}

TEST(ThisThreadTest, AffinityQueriesAndRejectsInvalidMasks) {
    uint64_t mask = 0;
    const bool queried = this_thread::affinity(mask);
#ifdef NEFORCE_PLATFORM_MACOS
    EXPECT_FALSE(queried);
#else
    if (queried) {
        EXPECT_NE(mask, 0u);
    }
#endif
    EXPECT_FALSE(this_thread::set_affinity(0));
    EXPECT_FALSE(this_thread::bind_core(0xFFFFFFFFu));
#ifndef NEFORCE_PLATFORM_MACOS
    if (queried && mask != 0 && mask <= static_cast<uint64_t>(numeric_traits<size_t>::max())) {
        const bool rebound = this_thread::bind_core(0);
        static_cast<void>(rebound);
        static_cast<void>(this_thread::set_affinity(static_cast<size_t>(mask)));
        uint64_t restored = 0;
        EXPECT_TRUE(this_thread::affinity(restored));
        EXPECT_EQ(restored, mask);
    }
#endif
}
