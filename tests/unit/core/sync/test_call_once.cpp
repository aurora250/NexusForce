#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreCallOnceTest, ExceptionAllowsRetryAndSuccessPreventsFurtherCalls) {
    once_flag flag;
    int calls = 0;
    EXPECT_THROW(call_once(flag,
                           [&] {
                               ++calls;
                               throw 7;
                           }),
                 int);
    call_once(flag, [&](int amount) { calls += amount; }, 3);
    call_once(flag, [&] { calls += 100; });
    EXPECT_EQ(calls, 4);
}

TEST(CoreCallOnceTest, CompetingCallersAllObserveTheInitializedValue) {
    once_flag flag;
    int initialized = 0;
    int left = 0;
    int right = 0;
    auto call = [&](int& seen) {
        call_once(flag, [&] { initialized += 41; });
        seen = initialized;
    };
    thread a([&] { call(left); });
    thread b([&] { call(right); });
    a.join();
    b.join();
    EXPECT_EQ(left, 41);
    EXPECT_EQ(right, 41);
    EXPECT_EQ(initialized, 41);
}
