#include <NeForce/core/sync/notification.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreNotificationTest, AlreadyExpiredWaitDoesNotNotify) {
    notification event;
    EXPECT_FALSE(event.notified());
    EXPECT_FALSE(event.wait_for(milliseconds(0)));
    EXPECT_FALSE(event.wait_until(system_clock::now() - seconds(1)));
    EXPECT_FALSE(event.notified());
}

TEST(CoreNotificationTest, NotificationIsStickyForAllWaiters) {
    notification event;
    bool first_observed = false;
    bool second_observed = false;
    thread first([&] { first_observed = event.wait_for(seconds(5)); });
    thread second([&] { second_observed = event.wait_for(seconds(5)); });
    event.notify();
    first.join();
    second.join();
    EXPECT_TRUE(first_observed);
    EXPECT_TRUE(second_observed);
    EXPECT_TRUE(event.notified());
    EXPECT_TRUE(event.wait_for(milliseconds(0)));
}
