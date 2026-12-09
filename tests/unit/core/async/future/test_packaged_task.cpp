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
