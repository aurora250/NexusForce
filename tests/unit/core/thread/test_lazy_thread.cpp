#include <NeForce/core/thread/lazy_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(LazyThreadTest, EmptyAndAlreadyStartedCallablesCannotStart) {
    lazy_thread empty;
    EXPECT_FALSE(empty.joinable());
    EXPECT_THROW(empty.start(), thread_exception);
    int value = 0;
    lazy_thread worker([&value](int amount) { value += amount; }, 13);
    EXPECT_FALSE(worker.joinable());
    EXPECT_EQ(value, 0);
    worker.start();
    EXPECT_TRUE(worker.joinable());
    EXPECT_THROW(worker.start(), thread_exception);
    worker.join();
    EXPECT_FALSE(worker.joinable());
    EXPECT_EQ(value, 13);
    EXPECT_THROW(worker.start(), thread_exception);
}

TEST(LazyThreadTest, MoveTransfersPendingWorkAndDestructorJoins) {
    int value = 0;
    lazy_thread pending([&value] { value = 42; });
    {
        lazy_thread worker(neforce::move(pending));
        EXPECT_THROW(pending.start(), thread_exception);
        worker.start();
    }
    EXPECT_EQ(value, 42);
}

TEST(LazyThreadTest, SwapTransfersBothUnstartedCallables) {
    int value = 0;
    lazy_thread first([&value] { value += 1; });
    lazy_thread second([&value] { value *= 7; });
    first.swap(second);
    second.start();
    second.join();
    first.start();
    first.join();
    EXPECT_EQ(value, 7);
}
