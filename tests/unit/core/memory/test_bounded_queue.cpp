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
