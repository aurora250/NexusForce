#include <NeForce/core/async/execution/heap_timer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(HeapTimer, DrainInDeadlineOrder) {
    heap_timer timers;
    const auto now = steady_clock::now();
    timers.insert(now + 30_ms, 3);
    timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    EXPECT_EQ(timers.size(), 3u);

    heap_timer::expired_entry out[8];
    const size_t count = timers.drain_expired(now + 100_ms, out, 8);
    ASSERT_EQ(count, 3u);
    EXPECT_EQ(out[0].payload, 1u);
    EXPECT_EQ(out[1].payload, 2u);
    EXPECT_EQ(out[2].payload, 3u);
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);
}

TEST(HeapTimer, DrainHonoursLimitAndNow) {
    heap_timer timers;
    const auto now = steady_clock::now();
    timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    timers.insert(now + 30_ms, 3);

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 15_ms, out, 8), 1u);
    EXPECT_EQ(out[0].payload, 1u);

    steady_clock::time_point next;
    ASSERT_TRUE(timers.next_deadline(next));
    EXPECT_EQ(next, now + 20_ms);

    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 1), 1u);
    EXPECT_EQ(out[0].payload, 2u);
    EXPECT_EQ(timers.size(), 1u);
}

TEST(HeapTimer, CancelIsLazy) {
    heap_timer timers;
    const auto now = steady_clock::now();
    const auto earliest = timers.insert(now + 10_ms, 1);
    timers.insert(now + 20_ms, 2);
    EXPECT_EQ(timers.size(), 2u);

    EXPECT_TRUE(timers.cancel(earliest));
    EXPECT_FALSE(timers.cancel(earliest));
    EXPECT_EQ(timers.size(), 1u);

    steady_clock::time_point next;
    ASSERT_TRUE(timers.next_deadline(next));
    EXPECT_EQ(next, now + 20_ms);
    EXPECT_GE(timers.next_deadline_ns(), (now + 20_ms).since_epoch().count());

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 8), 1u);
    EXPECT_EQ(out[0].payload, 2u);
    EXPECT_FALSE(timers.cancel(earliest));
}

TEST(HeapTimer, CancelAllAndClear) {
    heap_timer timers;
    const auto now = steady_clock::now();
    const auto first = timers.insert(now + 10_ms, 1);
    const auto second = timers.insert(now + 20_ms, 2);
    EXPECT_TRUE(timers.cancel(first));
    EXPECT_TRUE(timers.cancel(second));
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);

    timers.insert(now + 10_ms, 3);
    timers.clear();
    EXPECT_TRUE(timers.empty());
    EXPECT_EQ(timers.next_deadline_ns(), 0);

    heap_timer::expired_entry out[8];
    EXPECT_EQ(timers.drain_expired(now + 100_ms, out, 8), 0u);
}

TEST(HeapTimer, SameDeadlineKeepsInsertionOrder) {
    heap_timer timers;
    const auto deadline = steady_clock::now() + 10_ms;
    timers.insert(deadline, 1);
    timers.insert(deadline, 2);
    timers.insert(deadline, 3);

    heap_timer::expired_entry out[8];
    ASSERT_EQ(timers.drain_expired(deadline + 1_ms, out, 8), 3u);
    EXPECT_EQ(out[0].payload, 1u);
    EXPECT_EQ(out[1].payload, 2u);
    EXPECT_EQ(out[2].payload, 3u);
}
