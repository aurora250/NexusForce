#include <NeForce/core/memory/bounded_queue.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BoundedQueueTest, ZeroCapacityIsBothEmptyAndFull) {
    bounded_queue<int> queue(0);
    EXPECT_TRUE(queue.empty());
    EXPECT_TRUE(queue.full());
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_EQ(queue.capacity(), 0u);
}

TEST(BoundedQueueTest, WraparoundRetainsFifoOrderAndFrontCanBeModified) {
    bounded_queue<int> queue(3);
    for (int value = 0; value < 3; ++value) {
        queue.push(int(value));
    }
    ASSERT_TRUE(queue.full());
    queue.front() = -1;
    EXPECT_EQ(queue.pop(), -1);
    queue.push(3);
    ASSERT_TRUE(queue.full());
    for (int expected = 1; expected <= 3; ++expected) {
        ASSERT_FALSE(queue.empty());
        EXPECT_EQ(queue.pop(), expected);
    }
    EXPECT_TRUE(queue.empty());
    EXPECT_FALSE(queue.full());
}

TEST(BoundedQueueTest, SingleSlotTransfersMoveOnlyOwnershipAcrossReuse) {
    bounded_queue<unique_ptr<int>> queue(1);
    for (int value: {0, -1, 42}) {
        queue.push(make_unique<int>(value));
        ASSERT_TRUE(queue.full());
        auto taken = queue.pop();
        ASSERT_TRUE(taken);
        EXPECT_EQ(*taken, value);
        EXPECT_TRUE(queue.empty());
    }
}

TEST(BoundedQueueTest, MoveAssignmentTransfersQueuedElements) {
    bounded_queue<int> source(3);
    source.push(1);
    source.push(2);
    bounded_queue<int> target(2);
    target.push(9);
    target = _NEFORCE move(source);
    ASSERT_EQ(target.size(), 2u);
    EXPECT_EQ(target.capacity(), 3u);
    EXPECT_EQ(target.pop(), 1);
    EXPECT_EQ(target.pop(), 2);
    EXPECT_TRUE(target.empty());
}
