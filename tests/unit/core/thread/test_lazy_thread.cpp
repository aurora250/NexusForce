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

TEST(LazyThreadTest, MoveAssignmentJoinsRunningThreadBeforeTakingNewTask) {
    int first = 0;
    int second = 0;
    lazy_thread worker([&first] { first = 7; });
    worker.start();
    lazy_thread next([&second] { second = 9; });
    ASSERT_TRUE(worker.joinable());
    worker = neforce::move(next);
    EXPECT_EQ(first, 7);
    EXPECT_FALSE(next.joinable());
    EXPECT_THROW(next.start(), thread_exception);
    EXPECT_FALSE(worker.joinable());
    worker.start();
    worker.join();
    EXPECT_EQ(second, 9);
}

TEST(LazyThreadTest, SelfMoveAssignmentKeepsPendingTask) {
    int value = 0;
    lazy_thread worker([&value] { value = 5; });
    lazy_thread& alias = worker;
    worker = neforce::move(alias);
    EXPECT_FALSE(worker.joinable());
    worker.start();
    worker.join();
    EXPECT_EQ(value, 5);
}

TEST(LazyThreadTest, MovingEmptyThreadClearsPendingCallable) {
    lazy_thread empty;
    lazy_thread moved(neforce::move(empty));
    EXPECT_FALSE(moved.joinable());
    EXPECT_THROW(moved.start(), thread_exception);
    EXPECT_THROW(empty.start(), thread_exception);

    int value = 0;
    lazy_thread pending([&value] { value = 3; });
    lazy_thread target([&value] { value = 4; });
    target = neforce::move(empty);
    EXPECT_THROW(target.start(), thread_exception);
    pending.start();
    pending.join();
    EXPECT_EQ(value, 3);
}
