#include <NeForce/core/async/coroutine/select.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreSelectTest, ClosedBranchReportsItsErrorAndPreservesReadyLoser) {
    channel<int> closed(1);
    channel<int> ready(1);
    closed.close();
    ASSERT_TRUE(ready.try_write(10));
    auto choose = [&]() -> task<size_t> {
        auto selected = co_await select(closed.async_read(), ready.async_read());
        EXPECT_FALSE(selected.cancelled());
        EXPECT_EQ(selected.index(), 0u);
        if (selected.index() == 0) {
            EXPECT_FALSE(selected.get<0>());
        }
        co_return selected.index();
    };
    EXPECT_EQ(sync_wait(choose()), 0u);
    int remaining = 0;
    ASSERT_TRUE(ready.try_read(remaining));
    EXPECT_EQ(remaining, 10);
}

TEST(CoreSelectTest, EmptySelectResultHasNoWinner) {
    channel<int> source(1);
    select_result<decltype(source.async_read())> selected;
    EXPECT_TRUE(selected.cancelled());
    EXPECT_EQ(selected.index(), static_cast<size_t>(-1));
    EXPECT_FALSE(selected.at<0>());
}
