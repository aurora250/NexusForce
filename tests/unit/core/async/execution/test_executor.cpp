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
