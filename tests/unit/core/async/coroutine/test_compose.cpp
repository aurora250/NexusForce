#include <NeForce/core/async/coroutine/compose.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
#ifdef NEFORCE_STANDARD_20
    task<int> task_answer() { co_return 42; }

    task<int> task_double(int x) { co_return x * 2; }
#endif
} // namespace


TEST(WhenAll, TwoTasks) {
#ifdef NEFORCE_STANDARD_20
    auto t = when_all(task_answer(), task_double(3));
    auto [a, b] = t.get();
    EXPECT_EQ(a, 42);
    EXPECT_EQ(b, 6);
#else
    GTEST_SKIP() << "skip in non-C++20 environment";
#endif
}

TEST(WhenAll, ThreeTasks) {
#ifdef NEFORCE_STANDARD_20
    auto t = when_all(task_double(1), task_double(2), task_double(3));
    auto [a, b, c] = t.get();
    EXPECT_EQ(a, 2);
    EXPECT_EQ(b, 4);
    EXPECT_EQ(c, 6);
#else
    GTEST_SKIP() << "skip in non-C++20 environment";
#endif
}

TEST(ComposeWhenAll, RunsConcurrently) {
    thread_pool pool;
    pool.start(2);
    atomic<bool> overlapped{false};
    atomic<int> active{0};
    auto body = [&]() -> task<int> {
        const auto child = [&](const int value) -> task<int> {
            const int current = active.fetch_add(1) + 1;
            if (current >= 2) {
                overlapped.store(true);
            }
            co_await sleep_for(milliseconds(40));
            active.fetch_sub(1);
            co_return value;
        };
        auto children = co_await when_all(child(1), child(2));
        co_return _NEFORCE get<0>(children) + _NEFORCE get<1>(children);
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 3);
    EXPECT_TRUE(overlapped.load());
    pool.stop();
}

TEST(ComposeWhenAll, SupportsVoidChildren) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<int> {
        auto children = co_await when_all([]() -> task<void> { co_await sleep_for(milliseconds(5)); }(),
                                          []() -> task<void> { co_await sleep_for(milliseconds(5)); }());
        static_cast<void>(children);
        co_return 1;
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 1);
    static_cast<void>(pool.stop());
}

TEST(ComposeWhenAll, ExceptionPropagates) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<int> {
        auto children = co_await when_all(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(10));
                    throw value_exception("boom");
                    co_return 1;
                }(),
                []() -> task<int> {
                    co_await sleep_for(milliseconds(200));
                    co_return 2;
                }());
        co_return _NEFORCE get<0>(children);
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_THROW(sync_wait(_NEFORCE move(hot)), value_exception);
    pool.stop();
}

TEST(ComposeWhenAny, ReturnsFastestIndex) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<size_t> {
        co_return co_await when_any(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(150));
                    co_return 1;
                }(),
                []() -> task<int> {
                    co_await sleep_for(milliseconds(10));
                    co_return 2;
                }());
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    EXPECT_EQ(sync_wait(_NEFORCE move(hot)), 1u);
    this_thread::sleep_for(milliseconds(200));
    pool.stop();
}

TEST(ComposeTimeout, Expires) {
    thread_pool pool;
    pool.start(2);
    auto body = []() -> task<result<int>> {
        co_return co_await timeout(
                []() -> task<int> {
                    co_await sleep_for(milliseconds(200));
                    co_return 1;
                }(),
                milliseconds(20));
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    auto outcome = sync_wait(_NEFORCE move(hot));
    ASSERT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), errc::timed_out);
    this_thread::sleep_for(milliseconds(220));
    pool.stop();
}

TEST(ComposeTimeout, CompletesBeforeDeadline) {
    thread_pool pool;
    pool.start(1);
    auto body = []() -> task<result<int>> {
        co_return co_await timeout([]() -> task<int> { co_return 5; }(), milliseconds(100));
    };
    auto hot = spawn(any_executor(pool.get_executor()), body());
    auto outcome = sync_wait(_NEFORCE move(hot));
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(*outcome, 5);
    pool.stop();
}
