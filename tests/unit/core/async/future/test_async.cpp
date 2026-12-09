#include <NeForce/core/async/future/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(Async, LaunchAsync) {
    auto f = async(launch::async, []() { return 42; });
    EXPECT_EQ(f.get(), 42);
}

TEST(Async, LaunchDeferred) {
    int callCount = 0;
    auto func = [&callCount]() -> int {
        ++callCount;
        return 10;
    };
    auto f = async(launch::deferred, func);
    EXPECT_EQ(callCount, 0);
    EXPECT_EQ(f.get(), 10);
    EXPECT_EQ(callCount, 1);
}

TEST(Async, DefaultPolicy) {
    auto f = async([]() { return 7; });
    EXPECT_EQ(f.get(), 7);
}

TEST(Async, ExceptionPropagation) {
    auto f = async(launch::async, []() -> int { throw value_exception("out of range"); });
    EXPECT_THROW(f.get(), exception);
}

TEST(Async, VoidReturn) {
    bool called = false;
    auto f = async(launch::async, [&called]() { called = true; });
    f.get();
    EXPECT_TRUE(called);
}
