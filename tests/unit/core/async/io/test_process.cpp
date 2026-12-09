#include <NeForce/core/async/execution/thread_pool.hpp>
#include <NeForce/core/async/io/process.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifdef NEFORCE_PLATFORM_POSIX

TEST(WatchProcess, ReportsExitCode) {
    thread_pool pool;
    pool.start(1);
    process p;
    p.start("/bin/sh", vector<string>{"-c", "exit 7"});
    auto hot = spawn(any_executor(pool.get_executor()), watch_process(p, milliseconds(5)));
    auto code = sync_wait(_NEFORCE move(hot));
    ASSERT_TRUE(code.has_value());
    EXPECT_EQ(*code, 7);
    pool.stop();
}

#endif
