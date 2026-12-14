#include <NeForce/core/async/future/packaged_task.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(PackagedTask, Execute) {
    packaged_task<int(int)> task([](int x) { return x * 2; });
    future<int> f = task.get_future();
    task(10);
    EXPECT_EQ(f.get(), 20);
}

TEST(PackagedTask, Exception) {
    packaged_task<int()> task([]() -> int { throw value_exception(); });
    future<int> f = task.get_future();
    task();
    EXPECT_THROW(f.get(), exception);
}

TEST(PackagedTask, Move) {
    packaged_task<int()> task1([]() { return 1; });
    future<int> f = task1.get_future();
    packaged_task<int()> task2 = move(task1);
    EXPECT_FALSE(task1.valid());
    EXPECT_TRUE(task2.valid());
    task2();
    EXPECT_EQ(f.get(), 1);
}

TEST(PackagedTask, Reset) {
    packaged_task<int()> task([]() { return 5; });
    auto f1 = task.get_future();
    task();
    EXPECT_EQ(f1.get(), 5);
    task.reset();
    auto f2 = task.get_future();
    task();
    EXPECT_EQ(f2.get(), 5);
}

TEST(PackagedTask, MakeReadyAtThreadExit) {
    bool flag = false;
    packaged_task<void()> task([&flag]() { flag = true; });
    future<void> f = task.get_future();
    thread t([&task]() { task.make_ready_at_thread_exit(); });
    f.get();
    EXPECT_TRUE(flag);
    t.join();
}

TEST(PackagedTask, EmptyTaskRejectsOperations) {
    packaged_task<void()> task;
    EXPECT_FALSE(task.valid());
    EXPECT_THROW((void) task.get_future(), future_exception);
    EXPECT_THROW(task(), future_exception);
    EXPECT_THROW(task.reset(), future_exception);
    EXPECT_THROW(task.make_ready_at_thread_exit(), future_exception);
}

TEST(PackagedTask, RejectsDuplicateRetrievalAndInvocation) {
    packaged_task<int(int)> task([](int value) { return value; });
    auto result = task.get_future();
    EXPECT_THROW((void) task.get_future(), future_exception);
    EXPECT_EQ(result.wait_for(milliseconds(0)), future_status::timeout);
    task(17);
    EXPECT_THROW(task(29), future_exception);
    EXPECT_EQ(result.get(), 17);
}

TEST(PackagedTask, DestroyingUnrunTaskMakesItsPendingFutureReadyWithError) {
    future<void> result;
    {
        packaged_task<void()> task([] {});
        result = task.get_future();
        EXPECT_EQ(result.wait_for(milliseconds(0)), future_status::timeout);
    }
    ASSERT_EQ(result.wait_for(milliseconds(0)), future_status::ready);
    EXPECT_THROW(result.get(), future_exception);
}

TEST(PackagedTask, ResetKeepsPreviousResultAndCreatesIndependentFuture) {
    packaged_task<int(int)> task([](int value) { return value + 1; });
    auto first = task.get_future();
    task(8);
    task.reset();
    auto second = task.get_future();
    EXPECT_EQ(second.wait_for(milliseconds(0)), future_status::timeout);
    EXPECT_EQ(first.get(), 9);
    task(16);
    EXPECT_EQ(second.get(), 17);
}
