#include <NeForce/core/async/execution/reactor.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ExecutorTest, FromIoContext) {
    reactor ctx;
    auto exec = ctx.get_executor();
    int count = 0;
    exec.execute([&] { ++count; });
    ctx.poll();
    EXPECT_EQ(count, 1);
}

TEST(ExecutorTest, Equality) {
    reactor ctx;
    auto e1 = ctx.get_executor();
    auto e2 = ctx.get_executor();
    EXPECT_TRUE(e1 == e2);
}

TEST(ExecutorTest, CallbackRunsOnlyOnItsOwnReactor) {
    reactor first;
    reactor second;
    const auto exec = first.get_executor();
    EXPECT_NE(exec, second.get_executor());
    EXPECT_EQ(&exec.context(), &first);
    bool ran_inside = false;
    EXPECT_FALSE(exec.running_in_this_thread());
    EXPECT_TRUE(exec.execute([&] { ran_inside = exec.running_in_this_thread(); }));
    EXPECT_EQ(second.poll(), 0u);
    EXPECT_FALSE(ran_inside);
    EXPECT_EQ(first.poll(), 1u);
    EXPECT_TRUE(ran_inside);
    EXPECT_FALSE(exec.running_in_this_thread());
}
