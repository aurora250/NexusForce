#include <NeForce/core/async/future/async.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/thread/this_thread.hpp>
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

TEST(Async, DeferredPollDoesNotInvokeOrConsumeTheCallable) {
    int calls = 0;
    auto future = async(launch::deferred, [&calls] { return ++calls; });
    EXPECT_EQ(future.wait_for(milliseconds(0)), future_status::deferred);
    EXPECT_EQ(future.wait_for(milliseconds(5)), future_status::deferred);
    EXPECT_EQ(calls, 0);
    future.wait();
    EXPECT_EQ(future.wait_for(milliseconds(0)), future_status::ready);
    EXPECT_EQ(future.get(), 1);
    EXPECT_EQ(calls, 1);
}

TEST(Async, AcceptsMoveOnlyArgumentsAndRunsOnAnotherThread) {
    const auto caller = this_thread::id();
    auto future = async(
            launch::async, [caller](unique_ptr<int> value) { return this_thread::id() == caller ? -1 : *value; },
            make_unique<int>(42));
    EXPECT_EQ(future.get(), 42);
}

TEST(Async, DeferredExceptionIsDeliveredWhenResultIsRetrieved) {
    int calls = 0;
    auto future = async(launch::deferred, [&calls]() -> int {
        ++calls;
        throw value_exception("deferred failure");
    });
    EXPECT_EQ(calls, 0);
    EXPECT_THROW((void) future.get(), value_exception);
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(future.valid());
}
