#include <NeForce/core/sync/condition_variable.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct manual_wait_clock {
        using duration = steady_clock::duration;
        using rep = duration::rep;
        using period = duration::period;
        using time_point = neforce::time_point<manual_wait_clock>;

        static time_point& current() noexcept {
            static time_point value{};
            return value;
        }
        static time_point now() noexcept { return current(); }
    };
} // namespace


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

TEST(CoreConditionVariableTest, SystemAndCustomClockWaitAndNotifyPaths) {
    mutex mtx;
    condition_variable cv;
    EXPECT_NE(cv.native_handle(), nullptr);
    cv.notify_one();
    cv.notify_all();

    {
        unique_lock<mutex> held(mtx);
        EXPECT_EQ(cv.wait_until(held, system_clock::now() - seconds(1)), cv_status::timeout);
        EXPECT_TRUE(held.owns_lock());
    }
    {
        unique_lock<mutex> held(mtx);
        thread notifier([&] {
            this_thread::sleep_for(milliseconds(10));
            cv.notify_one();
        });
        EXPECT_EQ(cv.wait_until(held, system_clock::now() + seconds(5)), cv_status::success);
        notifier.join();
        EXPECT_TRUE(held.owns_lock());
    }
    {
        manual_wait_clock::current() = manual_wait_clock::now();
        unique_lock<mutex> held(mtx);
        const auto base = manual_wait_clock::now();
        EXPECT_EQ(cv.wait_until(held, base - seconds(1)), cv_status::timeout);
    }
    {
        manual_wait_clock::current() = manual_wait_clock::now();
        unique_lock<mutex> held(mtx);
        const auto base = manual_wait_clock::now();
        thread notifier([&] {
            this_thread::sleep_for(milliseconds(10));
            cv.notify_one();
        });
        EXPECT_EQ(cv.wait_until(held, base + seconds(5)), cv_status::success);
        notifier.join();
    }
    {
        unique_lock<mutex> held(mtx);
        bool ready = false;
        thread producer([&] {
            this_thread::sleep_for(milliseconds(10));
            {
                unique_lock<mutex> lock(mtx);
                ready = true;
            }
            cv.notify_one();
        });
        cv.wait(held, [&] { return ready; });
        producer.join();
        EXPECT_TRUE(ready);
        EXPECT_TRUE(held.owns_lock());
    }
    {
        unique_lock<mutex> held(mtx);
        bool ready = false;
        thread producer([&] {
            this_thread::sleep_for(milliseconds(10));
            {
                unique_lock<mutex> lock(mtx);
                ready = true;
            }
            cv.notify_all();
        });
        ASSERT_TRUE(cv.wait_for(held, seconds(5), [&] { return ready; }));
        producer.join();
    }
    {
        unique_lock<mutex> held(mtx);
        thread notifier([&] {
            this_thread::sleep_for(milliseconds(5));
            cv.notify_one();
        });
        EXPECT_EQ(cv.wait_for(held, seconds(5)), cv_status::success);
        notifier.join();
    }
    {
        unique_lock<mutex> held(mtx);
        thread notifier([&] {
            this_thread::sleep_for(milliseconds(5));
            cv.notify_one();
        });
        cv.wait(held);
        notifier.join();
        EXPECT_TRUE(held.owns_lock());
    }
    {
        unique_lock<mutex> held(mtx);
        EXPECT_EQ(cv.wait_until(held, steady_clock::now() - seconds(1)), cv_status::timeout);
        EXPECT_FALSE(cv.wait_until(held, steady_clock::now() - seconds(1), [] { return false; }));
        EXPECT_TRUE(cv.wait_until(held, steady_clock::now() + seconds(1), [] { return true; }));
    }
}
