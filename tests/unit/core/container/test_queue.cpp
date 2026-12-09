#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/queue.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class QueueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(QueueTest, DefaultConstructor) {
    queue<int> q;
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0);
}

TEST_F(QueueTest, ConstructorWithSequence) {
    deque<int> dq = {1, 2, 3};
    queue<int> q(dq);
    EXPECT_EQ(q.size(), 3);
    EXPECT_EQ(q.front(), 1);
    EXPECT_EQ(q.back(), 3);
}

TEST_F(QueueTest, MoveConstructorWithSequence) {
    deque<int> dq = {1, 2, 3};
    queue<int> q(move(dq));
    EXPECT_EQ(q.size(), 3);
    EXPECT_EQ(q.front(), 1);
}

TEST_F(QueueTest, ConstructorWithList) {
    list<int> lst = {10, 20, 30};
    queue<int, list<int>> q(lst);
    EXPECT_EQ(q.size(), 3);
    EXPECT_EQ(q.front(), 10);
    EXPECT_EQ(q.back(), 30);
}

TEST_F(QueueTest, Empty) {
    queue<int> q;
    EXPECT_TRUE(q.empty());
    q.push(1);
    EXPECT_FALSE(q.empty());
}

TEST_F(QueueTest, Size) {
    queue<int> q;
    EXPECT_EQ(q.size(), 0);
    q.push(1);
    EXPECT_EQ(q.size(), 1);
    q.push(2);
    EXPECT_EQ(q.size(), 2);
    q.pop();
    EXPECT_EQ(q.size(), 1);
}

TEST_F(QueueTest, Front) {
    queue<int> q;
    q.push(10);
    q.push(20);
    q.push(30);
    EXPECT_EQ(q.front(), 10);
}

TEST_F(QueueTest, ConstFront) {
    deque<int> dq = {10, 20, 30};
    const queue<int> q(dq);
    EXPECT_EQ(q.front(), 10);
}

TEST_F(QueueTest, FrontReference) {
    queue<int> q;
    q.push(10);
    q.front() = 100;
    EXPECT_EQ(q.front(), 100);
}

TEST_F(QueueTest, Back) {
    queue<int> q;
    q.push(10);
    q.push(20);
    q.push(30);
    EXPECT_EQ(q.back(), 30);
}

TEST_F(QueueTest, ConstBack) {
    deque<int> dq = {10, 20, 30};
    const queue<int> q(dq);
    EXPECT_EQ(q.back(), 30);
}

TEST_F(QueueTest, BackReference) {
    queue<int> q;
    q.push(10);
    q.push(20);
    q.back() = 200;
    EXPECT_EQ(q.back(), 200);
}

TEST_F(QueueTest, PushCopy) {
    queue<int> q;
    int val = 42;
    q.push(val);
    EXPECT_EQ(q.front(), 42);
}

TEST_F(QueueTest, PushMove) {
    queue<string> q;
    string s = "hello";
    q.push(move(s));
    EXPECT_EQ(q.front(), "hello");
}

TEST_F(QueueTest, Pop) {
    queue<int> q;
    q.push(1);
    q.push(2);
    q.push(3);
    EXPECT_EQ(q.front(), 1);
    q.pop();
    EXPECT_EQ(q.front(), 2);
    q.pop();
    EXPECT_EQ(q.front(), 3);
    q.pop();
    EXPECT_TRUE(q.empty());
}

TEST_F(QueueTest, Emplace) {
    queue<string> q;
    q.emplace("hello");
    q.emplace("world");
    EXPECT_EQ(q.front(), "hello");
    EXPECT_EQ(q.back(), "world");
}

TEST_F(QueueTest, FifoOrder) {
    queue<int> q;
    for (int i = 0; i < 10; ++i) {
        q.push(i);
    }
    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(q.front(), i);
        q.pop();
    }
    EXPECT_TRUE(q.empty());
}

TEST_F(QueueTest, Swap) {
    queue<int> q1;
    q1.push(1);
    q1.push(2);
    q1.push(3);
    queue<int> q2;
    q2.push(10);
    q2.push(20);
    q1.swap(q2);
    EXPECT_EQ(q1.size(), 2);
    EXPECT_EQ(q1.front(), 10);
    EXPECT_EQ(q2.size(), 3);
    EXPECT_EQ(q2.front(), 1);
}

TEST_F(QueueTest, EqualTo) {
    queue<int> q1;
    q1.push(1);
    q1.push(2);
    q1.push(3);
    queue<int> q2;
    q2.push(1);
    q2.push(2);
    q2.push(3);
    queue<int> q3;
    q3.push(4);
    q3.push(5);
    EXPECT_TRUE(q1.equal_to(q2));
    EXPECT_FALSE(q1.equal_to(q3));
}

TEST_F(QueueTest, LessThan) {
    queue<int> q1;
    q1.push(1);
    q1.push(2);
    queue<int> q2;
    q2.push(1);
    q2.push(3);
    EXPECT_TRUE(q1.less_than(q2));
}

TEST_F(QueueTest, EqualityOperator) {
    queue<int> q1;
    q1.push(1);
    q1.push(2);
    queue<int> q2;
    q2.push(1);
    q2.push(2);
    EXPECT_TRUE(q1 == q2);
}

TEST_F(QueueTest, InequalityOperator) {
    queue<int> q1;
    q1.push(1);
    queue<int> q2;
    q2.push(2);
    EXPECT_TRUE(q1 != q2);
}

TEST_F(QueueTest, LessThanOperator) {
    queue<int> q1;
    q1.push(1);
    queue<int> q2;
    q2.push(2);
    EXPECT_TRUE(q1 < q2);
}

TEST_F(QueueTest, GreaterThanOperator) {
    queue<int> q1;
    q1.push(3);
    queue<int> q2;
    q2.push(1);
    EXPECT_TRUE(q1 > q2);
}

TEST_F(QueueTest, StringType) {
    queue<string> q;
    q.push("first");
    q.push("second");
    q.push("third");
    EXPECT_EQ(q.front(), "first");
    q.pop();
    EXPECT_EQ(q.front(), "second");
    q.pop();
    EXPECT_EQ(q.front(), "third");
}

TEST_F(QueueTest, LargeNumberOfElements) {
    queue<int> q;
    const int count = 10000;
    for (int i = 0; i < count; ++i) {
        q.push(i);
    }
    EXPECT_EQ(q.size(), count);
    EXPECT_EQ(q.front(), 0);
    EXPECT_EQ(q.back(), count - 1);
}

TEST_F(QueueTest, IteratorSupport) {
    queue<int> q;
    q.push(1);
    q.push(2);
    q.push(3);
    auto it = q.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(it, q.end());
}

TEST_F(QueueTest, ConstIteratorSupport) {
    deque<int> dq = {1, 2, 3};
    const queue<int> q(dq);
    auto it = q.begin();
    EXPECT_EQ(*it, 1);
}

TEST_F(QueueTest, RangeBasedForLoop) {
    queue<int> q;
    q.push(1);
    q.push(2);
    q.push(3);
    int sum = 0;
    for (auto val: q) {
        sum += val;
    }
    EXPECT_EQ(sum, 6);
}
