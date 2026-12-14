#include <NeForce/core/thread/thread_tracker.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/sync/notification.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreThreadTrackerTest, CountsWorkerOnlyWhileItRuns) {
    const int before = thread_count();
    EXPECT_GE(before, 1);
    EXPECT_EQ(is_single_threaded(), before == 1);
    notification entered;
    notification finish;
    thread worker([&] {
        entered.notify();
        (void) finish.wait_for(seconds(5));
    });
    const bool started = entered.wait_for(seconds(5));
    EXPECT_TRUE(started);
    if (started) {
        EXPECT_EQ(thread_count(), before + 1);
        EXPECT_FALSE(is_single_threaded());
    }
    finish.notify();
    worker.join();
    EXPECT_EQ(thread_count(), before);
}
