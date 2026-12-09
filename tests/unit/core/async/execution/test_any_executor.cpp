#include <NeForce/core/async/execution/any_executor.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AnyExecutorTest, InlineRunsImmediately) {
    int calls = 0;
    any_executor ex(make_inline_executor());
    EXPECT_TRUE(ex.execute([&] { ++calls; }));
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(ex.running_in_this_thread());
    EXPECT_EQ(ex.context(), nullptr);
}

TEST(AnyExecutorTest, ReactorExecutor) {
    reactor ctx;
    any_executor ex(ctx.get_executor());
    int calls = 0;
    EXPECT_TRUE(ex.execute([&] { ++calls; }));
    EXPECT_EQ(ctx.poll(), 1u);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(ex.context(), &ctx);
    EXPECT_TRUE(ex == any_executor(ctx.get_executor()));
}

TEST(AnyExecutorTest, InlineDoesNotSupportScheduleAt) {
    any_executor ex(make_inline_executor());
    EXPECT_FALSE(ex.schedule_at(steady_clock::now() + milliseconds(1), [] {}));
}
