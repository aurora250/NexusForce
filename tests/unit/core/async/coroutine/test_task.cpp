#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/task.hpp>
#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/async/execution/runtime.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_STANDARD_20

namespace {
    task<int> task_answer() { co_return 42; }

    task<int> task_double(int x) { co_return x * 2; }

    task<void> task_noop() { co_return; }

    task<int> task_chain_add(int a, int b) {
        int va = co_await task_double(a);
        int vb = co_await task_double(b);
        co_return va + vb;
    }

    task<int> task_throw() {
        throw value_exception("task error");
        co_return 0;
    }

    task<int> task_rethrow() {
        int val = co_await task_throw();
        co_return val;
    }
} // namespace


TEST(TaskCancellation, BindSlotAndCancel) {
    cancellation_source src;
    auto factory = []() -> task<int> { co_return 7; };
    auto t = factory();
    t.set_cancellation_slot(src.signal().slot());
    EXPECT_FALSE(t.is_cancelled());
    src.cancel();
    EXPECT_TRUE(t.is_cancelled());
    EXPECT_EQ(t.cancellation_reason(), errc::operation_canceled);
    EXPECT_EQ(sync_wait(move(t)), 7);
}

TEST(TaskCancellation, AwaitedChildInheritsCancellation) {
    cancellation_source src;
    auto parent_body = [&]() -> task<int> {
        auto child = []() -> task<int> { co_return 3; };
        co_return co_await child();
    };
    auto parent = parent_body();
    parent.set_cancellation_slot(src.signal().slot());
    src.cancel();
    EXPECT_TRUE(parent.is_cancelled());
    EXPECT_EQ(sync_wait(move(parent)), 3);
}

TEST(TaskCancellation, AwaitedChildChainPropagatesCancel) {
    cancellation_source src;
    channel<int> gate(1);
    auto body = [&]() -> task<result<int>> {
        auto child = [&]() -> task<result<int>> { co_return co_await gate.async_read(); };
        auto grandchild = [&]() -> task<result<int>> { co_return co_await child(); };
        co_return co_await grandchild();
    };
    auto parent = body();
    parent.set_cancellation_slot(src.signal().slot());
    auto running = spawn(any_executor(make_inline_executor()), move(parent));
    src.cancel();
    const auto outcome = sync_wait(move(running));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), errc::operation_canceled);
}

TEST(TaskT, GetResult) {
    auto t = task_answer();
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, CoAwaitReturnsValue) {
    auto t = []() -> task<int> {
        int val = co_await task_answer();
        co_return val;
    }();
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, ChainCoAwait) {
    auto t = task_chain_add(3, 5);
    EXPECT_EQ(t.get(), 16);
}

TEST(TaskT, DoneAfterGet) {
    auto t = task_answer();
    EXPECT_FALSE(t.done());
    t.get();
    EXPECT_TRUE(t.done());
}

TEST(TaskT, ResumeAndDone) {
    auto t = task_answer();
    EXPECT_FALSE(t.done());
    t.resume();
    EXPECT_TRUE(t.done());
    EXPECT_EQ(t.get(), 42);
}

TEST(TaskT, MoveConstruct) {
    auto t1 = task_answer();
    auto t2 = move(t1);
    EXPECT_EQ(t2.get(), 42);
}

TEST(TaskT, MoveAssign) {
    auto t1 = task_answer();
    auto t2 = task_double(5);
    t2 = move(t1);
    EXPECT_EQ(t2.get(), 42);
}

TEST(TaskVoid, GetResult) {
    auto t = task_noop();
    EXPECT_NO_THROW(t.get());
    EXPECT_TRUE(t.done());
}

TEST(TaskVoid, CoAwaitCompletion) {
    bool completed = false;
    auto coro = [&completed]() -> task<void> {
        completed = true;
        co_return;
    };
    auto t = coro();
    t.get();
    EXPECT_TRUE(completed);
}

TEST(TaskException, DirectException) {
    auto t = task_throw();
    EXPECT_THROW(t.get(), value_exception);
}

TEST(TaskException, PropagationThroughCoAwait) {
    auto t = task_rethrow();
    EXPECT_THROW(t.get(), value_exception);
}

TEST(TaskCancellation, SlotMarksTaskCancelled) {
    cancellation_source source;
    cancellation_slot slot(source.signal());
    auto t = task_answer();
    t.set_cancellation_slot(slot);
    EXPECT_FALSE(t.is_cancelled());
    source.cancel();
    EXPECT_TRUE(t.is_cancelled());
}

TEST(TaskCancellation, WithoutSlotNeverCancelled) {
    auto t = task_answer();
    EXPECT_FALSE(t.is_cancelled());
}


TEST(Retry, SuccessFirstAttempt) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        co_return 42;
    };
    auto t = retry<int>(factory, 3);
    EXPECT_EQ(t.get(), 42);
    EXPECT_EQ(attempts, 1);
}

TEST(Retry, RetryThenSuccess) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        if (attempts < 3) {
            throw value_exception("failed");
        }
        co_return 7;
    };
    auto t = retry<int>(factory, 5);
    EXPECT_EQ(t.get(), 7);
    EXPECT_EQ(attempts, 3);
}

TEST(Retry, Exhaustion) {
    int attempts = 0;
    auto factory = [&attempts]() -> task<int> {
        ++attempts;
        throw value_exception("always fail");
        co_return 1;
    };
    auto t = retry<int>(factory, 3);
    EXPECT_THROW(t.get(), value_exception);
    EXPECT_EQ(attempts, 3);
}

TEST(TaskT, SyncWaitDrivesColdTask) {
    auto t = []() -> task<int> {
        int value = co_await task_answer();
        co_return value + 1;
    }();
    EXPECT_EQ(sync_wait(_NEFORCE move(t)), 43);
}

TEST(TaskT, SpawnThenSyncWait) {
    auto spawned = spawn(any_executor(make_inline_executor()), []() -> task<int> { co_return 7; }());
    EXPECT_EQ(sync_wait(_NEFORCE move(spawned)), 7);
}

TEST(TaskT, OnBindsExecutorForColdTask) {
    runtime rt;
    auto operation = make_task([&]() -> task<int> {
        co_await sleep_for(milliseconds(10));
        co_return 7;
    });
    auto bound = _NEFORCE move(operation).on(rt.get_executor());
    EXPECT_FALSE(bound.started());

    thread driver([&rt] { rt.run(); });
    EXPECT_EQ(sync_wait(_NEFORCE move(bound)), 7);
    rt.stop();
    driver.join();
}

TEST(TaskT, SyncWaitWithExplicitExecutorRunsTimers) {
    reactor ctx;
    auto operation = make_task([&]() -> task<int> {
        co_await sleep_for(milliseconds(10));
        co_return 9;
    });
    auto guard = ctx.get_executor().acquire_work();
    thread driver([&ctx] { ctx.run(); });
    EXPECT_EQ(sync_wait(_NEFORCE move(operation), ctx.get_executor()), 9);
    ctx.stop();
    driver.join();
}

TEST(TaskT, DestructorCancelsStartedTask) {
    reactor ctx;
    channel<int> gate;
    atomic<bool> cancelled{false};

    {
        auto operation = make_task([&]() -> task<void> {
            const auto value = co_await gate.async_read();
            cancelled.store(!value, memory_order_release);
        });
        auto running = spawn(any_executor(ctx.get_executor()), _NEFORCE move(operation));
        EXPECT_TRUE(running.started());
    }

    const auto deadline = steady_clock::now() + seconds(2);
    while (!cancelled.load(memory_order_acquire) && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    EXPECT_TRUE(cancelled.load(memory_order_acquire));
    ctx.stop();
}

TEST(TaskT, TrySyncWaitTimesOut) {
    channel<int> pending(1);
    auto t = make_task([&]() -> task<void> {
        co_await pending.async_read();
        co_return;
    });
    auto outcome = try_sync_wait(_NEFORCE move(t), milliseconds(20));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), errc::timed_out);
}

TEST(TaskT, SyncWaitRejectsExecutorThread) {
    reactor ctx;
    channel<int> gate(1);
    auto hot = spawn(any_executor(ctx.get_executor()), make_task([&gate]() -> task<int> {
                         co_await gate.async_read();
                         co_return 3;
                     }));

    atomic<int> observed{0};
    ctx.post([&] {
        try {
            sync_wait(move(hot));
            observed.store(1);
        } catch (const system_exception& e) {
            observed.store(e.code() == make_error_code(async_error::no_running_executor) ? 2 : -1);
        }
        static_cast<void>(gate.try_write(1));
    });
    ctx.run();
    EXPECT_EQ(observed.load(), 2);
}

TEST(TaskT, CoTryPropagatesError) {
    auto failing = []() -> task<result<int>> { co_return neforce::unexpected(errc::invalid_argument); };
    auto chained = [&]() -> task<result<int>> {
        NEFORCE_CO_TRY(auto value, co_await failing());
        co_return value;
    };
    auto outcome = chained().get();
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error(), errc::invalid_argument);
}

TEST(CoroutineFrameAlloc, FrameIsOverAligned) {
    constexpr size_t alignment = 64;
    const size_t sizes[] = {1, 32, 256, 4096};
    for (const size_t size: sizes) {
        void* frame = coroutine_frame_alloc::operator new(size);
        ASSERT_NE(frame, nullptr);
        EXPECT_EQ(reinterpret_cast<uintptr_t>(frame) % alignment, 0U);
        coroutine_frame_alloc::operator delete(frame, size);
    }
}

TEST(TaskT, LongStringCopyInsideFrame) {
    auto t = []() -> task<size_t> {
        string source(1024, 'x');
        string copy = source;
        co_return copy.size();
    }();
    EXPECT_EQ(t.get(), 1024U);
    EXPECT_TRUE(t.done());
}

#endif
