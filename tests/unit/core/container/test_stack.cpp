#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/stack.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class StackTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(StackTest, DefaultConstructor) {
    stack<int> s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(StackTest, ConstructorWithSequence) {
    deque<int> dq = {1, 2, 3};
    stack<int> s(dq);
    EXPECT_EQ(s.size(), 3);
    EXPECT_EQ(s.top(), 3);
}

TEST_F(StackTest, MoveConstructorWithSequence) {
    deque<int> dq = {1, 2, 3};
    stack<int> s(move(dq));
    EXPECT_EQ(s.size(), 3);
    EXPECT_EQ(s.top(), 3);
}

TEST_F(StackTest, ConstructorWithVector) {
    vector<int> vec = {10, 20, 30};
    stack<int, vector<int>> s(vec);
    EXPECT_EQ(s.size(), 3);
    EXPECT_EQ(s.top(), 30);
}

TEST_F(StackTest, ConstructorWithList) {
    list<int> lst = {100, 200, 300};
    stack<int, list<int>> s(lst);
    EXPECT_EQ(s.size(), 3);
    EXPECT_EQ(s.top(), 300);
}

TEST_F(StackTest, Empty) {
    stack<int> s;
    EXPECT_TRUE(s.empty());
    s.push(1);
    EXPECT_FALSE(s.empty());
}

TEST_F(StackTest, Size) {
    stack<int> s;
    EXPECT_EQ(s.size(), 0);
    s.push(1);
    EXPECT_EQ(s.size(), 1);
    s.push(2);
    EXPECT_EQ(s.size(), 2);
    s.pop();
    EXPECT_EQ(s.size(), 1);
}

TEST_F(StackTest, Top) {
    stack<int> s;
    s.push(10);
    s.push(20);
    s.push(30);
    EXPECT_EQ(s.top(), 30);
}

TEST_F(StackTest, ConstTop) {
    deque<int> dq = {10, 20, 30};
    const stack<int> s(dq);
    EXPECT_EQ(s.top(), 30);
}

TEST_F(StackTest, TopReference) {
    stack<int> s;
    s.push(10);
    s.top() = 100;
    EXPECT_EQ(s.top(), 100);
}

TEST_F(StackTest, PushCopy) {
    stack<int> s;
    int val = 42;
    s.push(val);
    EXPECT_EQ(s.top(), 42);
}

TEST_F(StackTest, PushMove) {
    stack<string> s;
    string str = "hello";
    s.push(move(str));
    EXPECT_EQ(s.top(), "hello");
}

TEST_F(StackTest, Pop) {
    stack<int> s;
    s.push(1);
    s.push(2);
    s.push(3);
    EXPECT_EQ(s.top(), 3);
    s.pop();
    EXPECT_EQ(s.top(), 2);
    s.pop();
    EXPECT_EQ(s.top(), 1);
    s.pop();
    EXPECT_TRUE(s.empty());
}

TEST_F(StackTest, Emplace) {
    stack<string> s;
    s.emplace("hello");
    s.emplace("world");
    EXPECT_EQ(s.top(), "world");
    EXPECT_EQ(s.size(), 2);
}

TEST_F(StackTest, LifoOrder) {
    stack<int> s;
    for (int i = 0; i < 10; ++i) {
        s.push(i);
    }
    for (int i = 9; i >= 0; --i) {
        EXPECT_EQ(s.top(), i);
        s.pop();
    }
    EXPECT_TRUE(s.empty());
}

TEST_F(StackTest, Swap) {
    stack<int> s1;
    s1.push(1);
    s1.push(2);
    s1.push(3);
    stack<int> s2;
    s2.push(10);
    s2.push(20);
    s1.swap(s2);
    EXPECT_EQ(s1.size(), 2);
    EXPECT_EQ(s1.top(), 20);
    EXPECT_EQ(s2.size(), 3);
    EXPECT_EQ(s2.top(), 3);
}

TEST_F(StackTest, EqualTo) {
    stack<int> s1;
    s1.push(1);
    s1.push(2);
    s1.push(3);
    stack<int> s2;
    s2.push(1);
    s2.push(2);
    s2.push(3);
    stack<int> s3;
    s3.push(4);
    s3.push(5);
    EXPECT_TRUE(s1.equal_to(s2));
    EXPECT_FALSE(s1.equal_to(s3));
}

TEST_F(StackTest, LessThan) {
    stack<int> s1;
    s1.push(1);
    s1.push(2);
    stack<int> s2;
    s2.push(1);
    s2.push(3);
    EXPECT_TRUE(s1.less_than(s2));
}

TEST_F(StackTest, EqualityOperator) {
    stack<int> s1;
    s1.push(1);
    s1.push(2);
    stack<int> s2;
    s2.push(1);
    s2.push(2);
    EXPECT_TRUE(s1 == s2);
}

TEST_F(StackTest, InequalityOperator) {
    stack<int> s1;
    s1.push(1);
    stack<int> s2;
    s2.push(2);
    EXPECT_TRUE(s1 != s2);
}

TEST_F(StackTest, LessThanOperator) {
    stack<int> s1;
    s1.push(1);
    stack<int> s2;
    s2.push(2);
    EXPECT_TRUE(s1 < s2);
}

TEST_F(StackTest, GreaterThanOperator) {
    stack<int> s1;
    s1.push(3);
    stack<int> s2;
    s2.push(1);
    EXPECT_TRUE(s1 > s2);
}

TEST_F(StackTest, StringType) {
    stack<string> s;
    s.push("first");
    s.push("second");
    s.push("third");
    EXPECT_EQ(s.top(), "third");
    s.pop();
    EXPECT_EQ(s.top(), "second");
    s.pop();
    EXPECT_EQ(s.top(), "first");
}

TEST_F(StackTest, LargeNumberOfElements) {
    stack<int> s;
    const int count = 10000;
    for (int i = 0; i < count; ++i) {
        s.push(i);
    }
    EXPECT_EQ(s.size(), count);
    EXPECT_EQ(s.top(), count - 1);
}

TEST_F(StackTest, RecursivePop) {
    stack<int> s;
    for (int i = 0; i < 100; ++i) {
        s.push(i);
    }
    int expected = 99;
    while (!s.empty()) {
        EXPECT_EQ(s.top(), expected);
        s.pop();
        --expected;
    }
    EXPECT_EQ(expected, -1);
}

TEST_F(StackTest, SelfSwapKeepsTopElement) {
    stack<int> values;
    values.push(5);
    values.swap(values);
    EXPECT_EQ(values.size(), 1u);
    EXPECT_EQ(values.top(), 5);
}
