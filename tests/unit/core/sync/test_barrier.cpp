#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/sync/barrier.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Barrier, SingleThreadArriveAndWait) {
    barrier<> b(1);
    EXPECT_NO_THROW(b.arrive_and_wait());
}

TEST(Barrier, TwoThreadsArriveAndWait) {
    atomic<int> phase{0};
    barrier<> b(2);
    thread t([&]() {
        b.arrive_and_wait();
        phase.fetch_add(1);
    });
    b.arrive_and_wait();
    phase.fetch_add(1);
    t.join();
    EXPECT_EQ(phase.load(), 2);
}

TEST(Barrier, ThreeThreadsArriveAndWait) {
    atomic<int> counter{0};
    constexpr int N = 3;
    barrier<> b(N);
    auto work = [&]() {
        b.arrive_and_wait();
        counter.fetch_add(1);
    };
    thread t1(work);
    thread t2(work);
    work();
    t1.join();
    t2.join();
    EXPECT_EQ(counter.load(), N);
}

TEST(Barrier, ArriveThenWait) {
    barrier<> b(2);
    auto tok = b.arrive();
    atomic<bool> flag{false};
    thread t([&]() {
        flag.store(true);
        b.arrive_and_wait();
    });
    b.wait(move(tok));
    EXPECT_TRUE(flag.load());
    t.join();
}

TEST(Barrier, CompletionFunctionCalled) {
    atomic<int> completion_count{0};
    barrier b(2, [&]() noexcept { completion_count.fetch_add(1); });
    thread t([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();
    t.join();
    EXPECT_EQ(completion_count.load(), 1);
}

TEST(Barrier, CompletionFunctionCalledOncePerPhase) {
    atomic<int> completions{0};
    barrier b(2, [&]() noexcept { completions.fetch_add(1); });
    for (int i = 0; i < 3; ++i) {
        thread t([&]() { b.arrive_and_wait(); });
        b.arrive_and_wait();
        t.join();
    }
    EXPECT_EQ(completions.load(), 3);
}

TEST(Barrier, ArriveWithUpdate) {
    atomic<int> counter{0};
    barrier b(3, [&]() noexcept { counter.fetch_add(1); });

    thread t([&]() {
        auto tok = b.arrive(2);
        b.wait(move(tok));
    });

    auto tok = b.arrive(1);
    b.wait(move(tok));

    t.join();
    EXPECT_EQ(counter.load(), 1);
}

TEST(Barrier, ArriveWithUpdateSingleThread) {
    atomic<int> counter{0};
    barrier b(3, [&]() noexcept { counter.fetch_add(1); });
    auto tok = b.arrive(3);
    EXPECT_EQ(counter.load(), 1);
    b.wait(move(tok));
}

TEST(Barrier, ArriveAndDrop) {
    atomic<int> remaining{0};
    barrier b(3, [&]() noexcept { remaining.fetch_add(1); });

    thread t([&]() { b.arrive_and_drop(); });
    thread t1([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();

    t.join();
    t1.join();
    EXPECT_EQ(remaining.load(), 1);

    thread t2([&]() { b.arrive_and_wait(); });
    b.arrive_and_wait();
    t2.join();
    EXPECT_EQ(remaining.load(), 2);
}

TEST(Barrier, ArriveAndDropMultiplePhases) {
    atomic<int> rounds{0};
    atomic<bool> t1_dropped{false};
    barrier b(3, [&]() noexcept { rounds.fetch_add(1); });

    b.arrive_and_drop();

    thread t1([&]() {
        b.arrive_and_wait();
        b.arrive_and_drop();
        t1_dropped.store(true);
    });

    b.arrive_and_wait();
    t1.join();

    EXPECT_TRUE(t1_dropped.load());
    b.arrive_and_wait();

    EXPECT_EQ(rounds.load(), 2);
}

TEST(Barrier, MoveToken) {
    barrier<> b(2);
    auto tok1 = b.arrive();
    auto tok2 = move(tok1);
    thread t([&]() { b.arrive_and_wait(); });
    b.wait(move(tok2));
    t.join();
}

TEST(Barrier, MaxReturnsPositiveValue) { EXPECT_GT(barrier<>::max(), 0); }

TEST(Barrier, SingleThreadCompletionCalled) {
    atomic<int> count{0};
    barrier b(1, [&]() noexcept { count.fetch_add(1); });
    b.arrive_and_wait();
    EXPECT_EQ(count.load(), 1);
}

TEST(Barrier, MultipleRoundsSameThreads) {
    constexpr int THREADS = 4;
    constexpr int ROUNDS = 5;
    barrier b(THREADS, []() noexcept {});
    atomic<int> stage{0};
    auto work = [&](int id) {
        for (int r = 0; r < ROUNDS; ++r) {
            b.arrive_and_wait();
            if (id == 0) {
                stage.fetch_add(1);
            }
            b.arrive_and_wait();
        }
    };
    vector<thread> threads;
    for (int i = 0; i < THREADS; ++i) {
        threads.emplace_back(work, i);
    }
    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(stage.load(), ROUNDS);
}
