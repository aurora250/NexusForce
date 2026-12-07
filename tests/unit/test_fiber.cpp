#include <NeForce/core/async/coroutine/fiber/context.hpp>
#include <NeForce/core/async/coroutine/fiber/fiber_frame.hpp>
#include <NeForce/core/async/coroutine/fiber/stack.hpp>
#include <NeForce/core/async/coroutine/fiber/task.hpp>
#include <NeForce/core/exception/exception_ptr.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct ready_awaiter {
        bool await_ready() const noexcept { return true; }

        bool await_suspend(fiber::handle) { return true; }

        int await_resume() const noexcept { return 7; }
    };

    struct inline_awaiter {
        bool await_ready() const noexcept { return false; }

        bool await_suspend(fiber::handle) { return false; }

        int await_resume() const noexcept { return 11; }
    };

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

TEST(FiberContext, RunsEntryOnce) {
    int calls = 0;
    fiber::context ctx = fiber::context::make([&] { ++calls; });

    ASSERT_TRUE(ctx.valid());
    EXPECT_FALSE(ctx.started());
    EXPECT_EQ(ctx.stack_size(), fiber::default_stack_size);

    ctx.resume();
    EXPECT_TRUE(ctx.started());
    EXPECT_TRUE(ctx.finished());
    EXPECT_EQ(calls, 1);

    ctx.resume();
    EXPECT_EQ(calls, 1);
}

TEST(FiberContext, SuspendAndResume) {
    int steps = 0;
    fiber::context ctx = fiber::context::make([&] {
        ++steps;
        fiber::context::suspend();
        ++steps;
    });

    ctx.resume();
    EXPECT_EQ(steps, 1);
    EXPECT_FALSE(ctx.finished());

    ctx.resume();
    EXPECT_EQ(steps, 2);
    EXPECT_TRUE(ctx.finished());
}

TEST(FiberContext, CapturesEntryException) {
    fiber::context ctx = fiber::context::make(
            [] { throw system_exception(make_error_code(errc::invalid_argument)); });

    ctx.resume();
    EXPECT_TRUE(ctx.finished());
    ASSERT_TRUE(static_cast<bool>(ctx.exception()));
    EXPECT_THROW(rethrow_exception(ctx.exception()), exception);
}

TEST(FiberContext, UnwindsOnRequest) {
    bool unwound = false;
    fiber::context ctx = fiber::context::make([&] {
        try {
            fiber::context::suspend();
        } catch (const fiber::forced_unwind&) {
            unwound = true;
        }
    });

    ctx.resume();
    EXPECT_FALSE(ctx.finished());

    ctx.request_unwind();
    ctx.resume();
    EXPECT_TRUE(unwound);
    EXPECT_TRUE(ctx.finished());
}

TEST(FiberContext, MoveTransfersOwnership) {
    int calls = 0;
    fiber::context first = fiber::context::make([&] { ++calls; });
    fiber::context second = move(first);

    EXPECT_FALSE(first.valid());
    ASSERT_TRUE(second.valid());

    second.resume();
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(second.finished());
}

TEST(FiberStack, AllocatesAndReleases) {
    fiber::virtual_stack_allocator allocator;
    const fiber::stack_block block = allocator.allocate(64UL * 1024UL);

    ASSERT_NE(block.base, nullptr);
    EXPECT_GE(block.size, 64UL * 1024UL);
    EXPECT_GE(block.allocation_size, block.size);

    allocator.release(block);
}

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

TEST(FiberAwait, ReadyAwaiterReturnsImmediately) {
    fiber::task<int> task = fiber::run<int>([] { return fiber::fiber_await(ready_awaiter{}); });

    EXPECT_EQ(fiber::sync_wait(move(task)), 7);
}

TEST(FiberAwait, SynchronousAwaiterDoesNotSuspend) {
    fiber::task<int> task = fiber::run<int>([] { return fiber::fiber_await(inline_awaiter{}); });

    EXPECT_EQ(fiber::sync_wait(move(task)), 11);
}

TEST(FiberAwait, SuspendsUntilResumed) {
    deferred_awaiter awaiter;
    int value = 0;
    fiber::task<void> task = fiber::run<void>([&] { value = fiber::fiber_await(awaiter); });

    fiber::detach(move(task));
    EXPECT_EQ(value, 0);
    ASSERT_TRUE(static_cast<bool>(awaiter.parent));

    awaiter.parent.resume();
    EXPECT_EQ(value, 21);
}

TEST(FiberAwait, ThrowsOutsideCoroutine) {
    inline_awaiter awaiter;

    EXPECT_THROW(fiber::fiber_await(awaiter), system_exception);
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
