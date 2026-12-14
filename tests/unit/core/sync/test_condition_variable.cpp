#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreConditionVariableTest, ExpiredWaitReturnsWithLockHeld) {
    mutex mtx;
    condition_variable cv;
    unique_lock<mutex> held(mtx);
    EXPECT_EQ(cv.wait_until(held, steady_clock::now() - seconds(1)), cv_status::timeout);
    EXPECT_TRUE(held.owns_lock());
    EXPECT_FALSE(cv.wait_for(held, milliseconds(0), [] { return false; }));
    EXPECT_TRUE(held.owns_lock());
    EXPECT_TRUE(cv.wait_for(held, milliseconds(0), [] { return true; }));
}

TEST(CoreConditionVariableTest, PredicateWaitPublishesProtectedState) {
    mutex mtx;
    condition_variable cv;
    int value = 0;
    bool observed = false;
    thread consumer([&] {
        unique_lock<mutex> held(mtx);
        observed = cv.wait_for(held, seconds(5), [&] { return value == 42; });
    });
    {
        unique_lock<mutex> held(mtx);
        value = 42;
    }
    cv.notify_one();
    consumer.join();
    EXPECT_TRUE(observed);
}
