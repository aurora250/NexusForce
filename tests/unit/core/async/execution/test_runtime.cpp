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
