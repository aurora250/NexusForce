#include <NeForce/core/time/click.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreClickTest, RequiresBothStartAndStopAndCanBeReset) {
    click timer;
    EXPECT_THROW((void) timer.during(), value_exception);
    EXPECT_EQ(timer.during_s().count(), 0);
    timer.stop();
    EXPECT_THROW((void) timer.during(), value_exception);
    timer.start();
    timer.update();
    EXPECT_FALSE(timer.stopped);
    EXPECT_THROW((void) timer.during(), value_exception);
    timer.stop();
    EXPECT_EQ(timer.during(), timer.last_time - timer.start_time);
    timer.reset();
    EXPECT_FALSE(timer.started);
    EXPECT_FALSE(timer.stopped);
    EXPECT_EQ(timer.start_time.since_epoch().count(), 0);
    EXPECT_EQ(timer.last_time.since_epoch().count(), 0);
}

TEST(CoreClickTest, SafeDurationClampsAnEarlierStop) {
    click timer;
    timer.started = true;
    timer.stopped = true;
    timer.start_time = click::time_point(nanoseconds(10));
    timer.last_time = click::time_point(nanoseconds(9));
    EXPECT_EQ(timer.during().count(), -1);
    EXPECT_EQ(timer.during_s().count(), 0);
}

TEST(CoreClickTest, ScopedGuardStopsDuringUnwinding) {
    click timer;
    EXPECT_THROW(([&] {
                     scoped_click guard(timer);
                     EXPECT_TRUE(timer.started);
                     EXPECT_FALSE(timer.stopped);
                     throw 1;
                 }()),
                 int);
    EXPECT_TRUE(timer.stopped);
    EXPECT_EQ(timer.during(), timer.last_time - timer.start_time);
}

TEST(CoreClickTest, DuringSafeCoversAllStateCombinations) {
    click timer;
    timer.start();
    timer.stopped = false;
    EXPECT_EQ(timer.during_s().count(), 0);
    timer.stopped = true;
    timer.last_time = timer.start_time + microseconds(10);
    EXPECT_EQ(timer.during_s().count(), 10000);
    timer.started = false;
    EXPECT_EQ(timer.during_s().count(), 0);
}

TEST(CoreClickTest, ScopedGuardRestartsAndStopsTimer) {
    click timer;
    {
        scoped_click guard(timer);
        EXPECT_TRUE(timer.started);
        EXPECT_FALSE(timer.stopped);
    }
    EXPECT_TRUE(timer.stopped);
    {
        scoped_click second(timer);
        EXPECT_TRUE(timer.started);
        EXPECT_FALSE(timer.stopped);
    }
    EXPECT_TRUE(timer.stopped);
    EXPECT_GE(timer.during_s().count(), 0);
}
