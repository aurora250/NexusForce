#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/sync/latch.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/duration.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Latch, MaxReturnsPositive) { EXPECT_GT(latch::max(), 0); }

TEST(Latch, ConstructorInitializesCounter) {
    latch l(3);
    EXPECT_FALSE(l.try_wait());
}

TEST(Latch, CountDownDecrements) {
    latch l(2);
    l.count_down();
    EXPECT_FALSE(l.try_wait());
    l.count_down();
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, CountDownByUpdate) {
    latch l(5);
    l.count_down(3);
    EXPECT_FALSE(l.try_wait());
    l.count_down(2);
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, WaitBlocksUntilZero) {
    latch l(1);
    atomic<bool> reached{false};
    thread t([&]() {
        l.wait();
        reached.store(true);
    });
    this_thread::sleep_for(milliseconds(10));
    EXPECT_FALSE(reached.load());
    l.count_down();
    t.join();
    EXPECT_TRUE(reached.load());
}

TEST(Latch, WaitReturnsImmediatelyIfZero) {
    latch l(0);
    l.wait();
    SUCCEED();
}

TEST(Latch, ArriveAndWait) {
    latch l(2);
    atomic<bool> done{false};
    thread t([&]() {
        l.arrive_and_wait();
        done.store(true);
    });
    this_thread::sleep_for(milliseconds(10));
    EXPECT_FALSE(done.load());
    l.count_down();
    t.join();
    EXPECT_TRUE(done.load());
}

TEST(Latch, MultipleThreads) {
    constexpr int N = 5;
    latch l(N);
    atomic<int> counter{0};
    auto worker = [&]() {
        l.arrive_and_wait();
        counter.fetch_add(1);
    };
    vector<thread> threads;
    for (int i = 0; i < N; ++i) {
        threads.emplace_back(worker);
    }
    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(counter.load(), N);
}

TEST(Latch, ZeroConstructor) {
    latch l(0);
    EXPECT_TRUE(l.try_wait());
}

TEST(Latch, CountDownNotifiesAll) {
    latch l(3);
    atomic<int> woken{0};
    auto waiter = [&]() {
        l.wait();
        woken.fetch_add(1);
    };
    thread t1(waiter);
    thread t2(waiter);
    this_thread::sleep_for(milliseconds(10));
    l.count_down(3);
    t1.join();
    t2.join();
    EXPECT_EQ(woken.load(), 2);
}

TEST(Latch, ArriveAndWaitWithMultipleArrivals) {
    latch l(4);
    atomic<int> passed{0};
    auto worker = [&]() {
        l.arrive_and_wait(2);
        passed.fetch_add(1);
    };
    thread t1(worker);
    thread t2(worker);
    t1.join();
    t2.join();
    EXPECT_EQ(passed.load(), 2);
}
