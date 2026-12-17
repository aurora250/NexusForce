#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/duration.hpp>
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

TEST(CoreCallOnceTest, ConcurrentWaiterWaitsForRunningCallAndRetriesAfterFailure) {
    once_flag flag;
    atomic<int> started{0};
    int calls = 0;
    thread worker([&] {
        call_once(flag, [&] {
            started.store(1);
            this_thread::sleep_for(milliseconds(20));
            ++calls;
        });
    });
    while (started.load() == 0) {
        this_thread::yield();
    }
    call_once(flag, [&] { calls += 1000; });
    worker.join();
    EXPECT_EQ(calls, 1);

    once_flag failing_flag;
    atomic<int> failures{0};
    int succeed_calls = 0;
    thread first([&] {
        try {
            call_once(failing_flag, [&] {
                ++failures;
                this_thread::sleep_for(milliseconds(10));
                throw value_exception("initializer failed");
            });
        } catch (const exception&) {
        }
    });
    while (failures.load() == 0) {
        this_thread::yield();
    }
    call_once(failing_flag, [&] { ++succeed_calls; });
    first.join();
    EXPECT_EQ(succeed_calls, 1);
    EXPECT_EQ(failures.load(), 1);
}
