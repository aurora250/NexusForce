#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/async/execution/runtime.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(RuntimeTest, ExecutesOnWorker) {
    runtime rt;
    atomic<int> calls{0};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.execute([&] { calls.fetch_add(1); }));
    const auto deadline = steady_clock::now() + seconds(5);
    while (calls.load() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    rt.stop();
    EXPECT_EQ(calls.load(), 1);
}

TEST(RuntimeTest, ScheduleAtRunsOnWorker) {
    runtime rt;
    atomic<bool> fired{false};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.schedule_at(steady_clock::now() + milliseconds(20), [&] { fired.store(true); }));
    rt.run_for(milliseconds(300));
    EXPECT_TRUE(fired.load());
}

TEST(RuntimeTest, SyncWaitWithRuntimeOptions) {
    auto operation = make_task([]() -> task<int> {
        co_await sleep_for(milliseconds(10));
        co_return 33;
    });
    runtime::options opts;
    opts.worker_threads = 2;
    EXPECT_EQ(sync_wait(_NEFORCE move(operation), opts), 33);
}

TEST(RuntimeTest, WorkerPoolDefaultsIoThreadsAndNegativeRunFor) {
    runtime::options opts;
    opts.worker_threads = 0;
    opts.io_threads = 2;
    runtime rt(opts);
    atomic<int> calls{0};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.execute([&] { calls.fetch_add(1); }));
    const auto deadline = steady_clock::now() + seconds(5);
    while (calls.load() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    EXPECT_EQ(calls.load(), 1);
    EXPECT_TRUE(rt.run_for(milliseconds(-1)));
    rt.stop();
    rt.stop();
}

TEST(RuntimeTest, ScheduleAtPastTimeFiresAndDefaultRuntimeConfigures) {
    runtime rt;
    atomic<int> fired{0};
    auto ex = rt.get_executor();
    EXPECT_TRUE(ex.schedule_at(steady_clock::now() - milliseconds(1), [&] { fired.fetch_add(1); }));
    rt.run_for(milliseconds(150));
    const auto deadline = steady_clock::now() + seconds(5);
    while (fired.load() == 0 && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    EXPECT_EQ(fired.load(), 1);
    rt.stop();

    runtime::options opts;
    opts.worker_threads = 1;
    opts.io_threads = 1;
    configure_default_runtime(opts);
    atomic<int> default_calls{0};
    auto default_ex = default_runtime().get_executor();
    EXPECT_TRUE(default_ex.execute([&] { default_calls.fetch_add(1); }));
    const auto wait_deadline = steady_clock::now() + seconds(5);
    while (default_calls.load() == 0 && steady_clock::now() < wait_deadline) {
        this_thread::sleep_for(milliseconds(1));
    }
    EXPECT_EQ(default_calls.load(), 1);
    default_runtime().stop();
}
