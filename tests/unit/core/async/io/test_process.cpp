#include <NeForce/core/async/execution/thread_pool.hpp>
#include <NeForce/core/async/io/process.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    void start_exiting_process(process& child) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        child.start("cmd.exe", {"/d", "/c", "exit", "7"});
#else
        child.start("/bin/sh", {"-c", "exit 7"});
#endif
    }
} // namespace


TEST(WatchProcess, ReportsExitCode) {
    thread_pool pool;
    pool.start(1);
    process p;
    start_exiting_process(p);
    auto hot = spawn(any_executor(pool.get_executor()), watch_process(p, milliseconds(5)));
    auto code = sync_wait(_NEFORCE move(hot));
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 7);
    pool.stop();
}

TEST(WatchProcess, UnstartedProcessReturnsAnErrorAndCanBeStartedLater) {
    process child;
    auto result = sync_wait(watch_process(child, milliseconds(0)));
    EXPECT_FALSE(result.has_value());
    EXPECT_FALSE(child.is_running());

    start_exiting_process(child);
    ASSERT_EQ(child.wait(5000), 7);
    auto completed = sync_wait(watch_process(child, milliseconds(0)));
    ASSERT_TRUE(completed.has_value());
    EXPECT_EQ(*completed, 7);
}

TEST(WatchProcess, RepeatedObservationPreservesAnAlreadyReapedExitCode) {
    process child;
    start_exiting_process(child);
    ASSERT_EQ(child.wait(5000), 7);
    ASSERT_FALSE(child.is_running());
    for (int observation = 0; observation < 2; ++observation) {
        auto result = sync_wait(watch_process(child, seconds(5)));
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(*result, 7);
    }
}
