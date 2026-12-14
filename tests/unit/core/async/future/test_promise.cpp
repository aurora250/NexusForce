#include <NeForce/core/async/future/promise.hpp>
#include <NeForce/core/sync/notification.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CorePromiseTest, MoveAssignmentBreaksPreviousStateAndKeepsIncomingState) {
    promise<int> destination;
    auto abandoned = destination.get_future();
    promise<int> source;
    auto retained = source.get_future();
    destination = neforce::move(source);
    EXPECT_THROW((void) abandoned.get(), future_exception);
    EXPECT_THROW(source.set_value(0), future_exception);
    destination.set_value(-7);
    EXPECT_THROW(destination.set_value(0), future_exception);
    EXPECT_EQ(retained.get(), -7);
}

TEST(CorePromiseTest, SwapKeepsReferenceIdentity) {
    promise<int&> first;
    promise<int&> second;
    auto original_first = first.get_future();
    auto original_second = second.get_future();
    int left = 1;
    int right = 2;
    first.swap(second);
    first.set_value(left);
    second.set_value(right);
    EXPECT_EQ(&original_first.get(), &right);
    original_second.get() = -4;
    EXPECT_EQ(left, -4);
}

TEST(CorePromiseTest, DelayedResultBecomesReadyAtThreadExit) {
    promise<int> producer;
    auto result = producer.get_future();
    notification assigned;
    notification may_exit;
    thread worker([&] {
        producer.set_value_at_thread_exit(27);
        assigned.notify();
        (void) may_exit.wait_for(seconds(5));
    });
    const bool staged = assigned.wait_for(seconds(5));
    EXPECT_TRUE(staged);
    if (staged) {
        EXPECT_EQ(result.wait_for(milliseconds(0)), future_status::timeout);
    }
    may_exit.notify();
    worker.join();
    EXPECT_EQ(result.wait_for(milliseconds(0)), future_status::ready);
    EXPECT_EQ(result.get(), 27);
}
