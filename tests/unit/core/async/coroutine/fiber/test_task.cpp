#include <NeForce/core/async/coroutine/fiber/fiber_frame.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct deferred_awaiter {
        fiber::handle parent{};

        bool await_ready() const noexcept { return false; }

        bool await_suspend(fiber::handle waiter) {
            parent = waiter;
            return true;
        }

        int await_resume() const noexcept { return 21; }
    };

    struct add_body : fiber::fiber_task_frame<add_body, int> {
        int left;
        int right;

        add_body(const int l, const int r) :
        left(l),
        right(r) {}

        int operator()() const { return left + right; }
    };

    struct counter_guard {
        int* count;
        ~counter_guard() { ++*count; }
    };
} // namespace


TEST(FiberTask, ReturnsValueFromNamedBody) {
    fiber::task<int> task = fiber::make_fiber_task(add_body{2, 3});

    ASSERT_TRUE(task.valid());
    EXPECT_FALSE(task.started());
    EXPECT_EQ(fiber::sync_wait(move(task)), 5);
}

TEST(FiberTask, RunsLambdaBody) {
    fiber::task<int> task = fiber::run<int>([] { return 42; });

    EXPECT_EQ(fiber::sync_wait(move(task)), 42);
}

TEST(FiberTask, RunsVoidBody) {
    int calls = 0;
    fiber::task<void> task = fiber::run<void>([&] { ++calls; });

    fiber::sync_wait(move(task));
    EXPECT_EQ(calls, 1);
}

TEST(FiberTask, KeepsStackLocals) {
    int destroyed = 0;
    fiber::task<int> task = fiber::run<int>([&] {
        counter_guard guard{&destroyed};
        return 7;
    });

    EXPECT_EQ(fiber::sync_wait(move(task)), 7);
    EXPECT_EQ(destroyed, 1);
}

TEST(FiberTask, AwaitsNestedTask) {
    fiber::task<int> inner = fiber::run<int>([] { return 5; });
    fiber::task<int> outer = fiber::run<int>([&] { return fiber::fiber_await(inner) + 1; });

    EXPECT_EQ(fiber::sync_wait(move(outer)), 6);
}


TEST(FiberTask, CancelWhileSuspended) {
    deferred_awaiter awaiter;
    fiber::task<int> task = fiber::run<int>([&] {
        fiber::fiber_await(awaiter);
        return 1;
    });

    task = fiber::spawn(any_executor(make_inline_executor()), move(task));
    ASSERT_TRUE(task.valid());
    EXPECT_FALSE(task.done());

    task.request_cancel();
    fiber::resume_ready();

    EXPECT_TRUE(task.done());
    EXPECT_THROW(task.take(), system_exception);
}
