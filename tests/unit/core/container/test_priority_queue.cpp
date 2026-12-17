#include <NeForce/core/container/priority_queue.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class PriorityQueueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(PriorityQueueTest, DefaultConstructor) {
    priority_queue<int> pq;
    EXPECT_TRUE(pq.empty());
    EXPECT_EQ(pq.size(), 0);
}

TEST_F(PriorityQueueTest, ConstructorWithCompare) {
    priority_queue<int, vector<int>, greater<int>> pq;
    EXPECT_TRUE(pq.empty());
}

TEST_F(PriorityQueueTest, RangeConstructor) {
    vector<int> vec = {1, 5, 3, 4, 2};
    priority_queue<int> pq(vec.begin(), vec.end());
    EXPECT_EQ(pq.size(), 5);
    EXPECT_EQ(pq.top(), 5);
}

TEST_F(PriorityQueueTest, RangeConstructorWithCompare) {
    vector<int> vec = {1, 5, 3, 4, 2};
    priority_queue<int, vector<int>, greater<int>> pq(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(pq.size(), 5);
    EXPECT_EQ(pq.top(), 1);
}

TEST_F(PriorityQueueTest, RangeConstructorWithSequence) {
    vector<int> vec = {5, 3, 1};
    vector<int> seq = {2, 4};
    priority_queue<int> pq(vec.begin(), vec.end(), seq);
    EXPECT_GE(pq.size(), 5);
}

TEST_F(PriorityQueueTest, RangeConstructorWithCompareAndSequence) {
    vector<int> vec = {1, 2};
    vector<int> seq = {5, 3};
    priority_queue<int, vector<int>, greater<int>> pq(vec.begin(), vec.end(), greater<int>(), seq);
    EXPECT_GE(pq.size(), 4);
}

TEST_F(PriorityQueueTest, Empty) {
    priority_queue<int> pq;
    EXPECT_TRUE(pq.empty());
    pq.push(1);
    EXPECT_FALSE(pq.empty());
}

TEST_F(PriorityQueueTest, Size) {
    priority_queue<int> pq;
    EXPECT_EQ(pq.size(), 0);
    pq.push(1);
    EXPECT_EQ(pq.size(), 1);
    pq.push(2);
    EXPECT_EQ(pq.size(), 2);
    pq.pop();
    EXPECT_EQ(pq.size(), 1);
}

TEST_F(PriorityQueueTest, Top) {
    priority_queue<int> pq;
    pq.push(10);
    pq.push(30);
    pq.push(20);
    EXPECT_EQ(pq.top(), 30);
}

TEST_F(PriorityQueueTest, TopMinHeap) {
    priority_queue<int, vector<int>, greater<int>> pq;
    pq.push(10);
    pq.push(30);
    pq.push(20);
    EXPECT_EQ(pq.top(), 10);
}

TEST_F(PriorityQueueTest, PushCopy) {
    priority_queue<int> pq;
    int val = 42;
    pq.push(val);
    EXPECT_EQ(pq.top(), 42);
}

TEST_F(PriorityQueueTest, PushMove) {
    priority_queue<string> pq;
    string s = "hello";
    pq.push(move(s));
    EXPECT_EQ(pq.top(), "hello");
}

TEST_F(PriorityQueueTest, PushMultiple) {
    priority_queue<int> pq;
    pq.push(5);
    pq.push(1);
    pq.push(9);
    pq.push(3);
    pq.push(7);
    EXPECT_EQ(pq.top(), 9);
}

TEST_F(PriorityQueueTest, Pop) {
    priority_queue<int> pq;
    pq.push(5);
    pq.push(1);
    pq.push(9);
    pq.push(3);
    pq.push(7);
    EXPECT_EQ(pq.top(), 9);
    pq.pop();
    EXPECT_EQ(pq.top(), 7);
    pq.pop();
    EXPECT_EQ(pq.top(), 5);
    pq.pop();
    EXPECT_EQ(pq.top(), 3);
    pq.pop();
    EXPECT_EQ(pq.top(), 1);
}

TEST_F(PriorityQueueTest, PopMinHeap) {
    priority_queue<int, vector<int>, greater<int>> pq;
    pq.push(5);
    pq.push(1);
    pq.push(9);
    pq.push(3);
    pq.push(7);
    EXPECT_EQ(pq.top(), 1);
    pq.pop();
    EXPECT_EQ(pq.top(), 3);
    pq.pop();
    EXPECT_EQ(pq.top(), 5);
}

TEST_F(PriorityQueueTest, Emplace) {
    priority_queue<string> pq;
    pq.emplace("world");
    pq.emplace("hello");
    pq.emplace("zebra");
    EXPECT_EQ(pq.top(), "zebra");
}

TEST_F(PriorityQueueTest, EmplaceMultipleArgs) {
    priority_queue<string> pq;
    pq.emplace(3, 'a');
    pq.emplace(1, 'b');
    pq.emplace(5, 'c');
    EXPECT_EQ(pq.top(), "ccccc");
}

TEST_F(PriorityQueueTest, Swap) {
    priority_queue<int> pq1;
    pq1.push(1);
    pq1.push(2);
    pq1.push(3);
    priority_queue<int> pq2;
    pq2.push(10);
    pq2.push(20);
    pq1.swap(pq2);
    EXPECT_EQ(pq1.size(), 2);
    EXPECT_EQ(pq1.top(), 20);
    EXPECT_EQ(pq2.size(), 3);
    EXPECT_EQ(pq2.top(), 3);
}

TEST_F(PriorityQueueTest, EqualTo) {
    priority_queue<int> pq1;
    pq1.push(1);
    pq1.push(2);
    pq1.push(3);
    priority_queue<int> pq2;
    pq2.push(1);
    pq2.push(2);
    pq2.push(3);
    priority_queue<int> pq3;
    pq3.push(4);
    pq3.push(5);
    EXPECT_TRUE(pq1.equal_to(pq2));
    EXPECT_FALSE(pq1.equal_to(pq3));
}

TEST_F(PriorityQueueTest, LessThan) {
    priority_queue<int> pq1;
    pq1.push(1);
    pq1.push(2);
    priority_queue<int> pq2;
    pq2.push(1);
    pq2.push(3);
    EXPECT_TRUE(pq1.less_than(pq2));
}

TEST_F(PriorityQueueTest, EqualityOperator) {
    priority_queue<int> pq1;
    pq1.push(1);
    pq1.push(2);
    priority_queue<int> pq2;
    pq2.push(1);
    pq2.push(2);
    EXPECT_TRUE(pq1 == pq2);
}

TEST_F(PriorityQueueTest, InequalityOperator) {
    priority_queue<int> pq1;
    pq1.push(1);
    pq1.push(2);
    priority_queue<int> pq2;
    pq2.push(3);
    pq2.push(4);
    EXPECT_TRUE(pq1 != pq2);
}

TEST_F(PriorityQueueTest, LessThanOperator) {
    priority_queue<int> pq1;
    pq1.push(1);
    priority_queue<int> pq2;
    pq2.push(2);
    EXPECT_TRUE(pq1 < pq2);
}

TEST_F(PriorityQueueTest, GreaterThanOperator) {
    priority_queue<int> pq1;
    pq1.push(3);
    priority_queue<int> pq2;
    pq2.push(1);
    EXPECT_TRUE(pq1 > pq2);
}

TEST_F(PriorityQueueTest, LargeNumberOfElements) {
    priority_queue<int> pq;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        pq.push(i);
    }
    EXPECT_EQ(pq.size(), count);
    EXPECT_EQ(pq.top(), count - 1);
}

TEST_F(PriorityQueueTest, SortedOrderMaxHeap) {
    priority_queue<int> pq;
    pq.push(5);
    pq.push(1);
    pq.push(9);
    pq.push(3);
    pq.push(7);
    vector<int> result;
    while (!pq.empty()) {
        result.push_back(pq.top());
        pq.pop();
    }
    for (size_t i = 1; i < result.size(); ++i) {
        EXPECT_GE(result[i - 1], result[i]);
    }
}

TEST_F(PriorityQueueTest, SortedOrderMinHeap) {
    priority_queue<int, vector<int>, greater<int>> pq;
    pq.push(5);
    pq.push(1);
    pq.push(9);
    pq.push(3);
    pq.push(7);
    vector<int> result;
    while (!pq.empty()) {
        result.push_back(pq.top());
        pq.pop();
    }
    for (size_t i = 1; i < result.size(); ++i) {
        EXPECT_LE(result[i - 1], result[i]);
    }
}

TEST_F(PriorityQueueTest, StringType) {
    priority_queue<string> pq;
    pq.push("apple");
    pq.push("zebra");
    pq.push("banana");
    EXPECT_EQ(pq.top(), "zebra");
    pq.pop();
    EXPECT_EQ(pq.top(), "banana");
    pq.pop();
    EXPECT_EQ(pq.top(), "apple");
}

TEST_F(PriorityQueueTest, PairType) {
    using Pair = pair<int, string>;
    auto comp = [](const Pair& a, const Pair& b) { return a.first < b.first; };
    priority_queue<Pair, vector<Pair>, decltype(comp)> pq(comp);
    pq.push({1, "one"});
    pq.push({3, "three"});
    pq.push({2, "two"});
    EXPECT_EQ(pq.top().first, 3);
}

TEST_F(PriorityQueueTest, ClearViaPop) {
    priority_queue<int> pq;
    pq.push(1);
    pq.push(2);
    pq.push(3);
    while (!pq.empty()) {
        pq.pop();
    }
    EXPECT_TRUE(pq.empty());
    EXPECT_EQ(pq.size(), 0);
}

TEST_F(PriorityQueueTest, DuplicateElements) {
    priority_queue<int> pq;
    pq.push(5);
    pq.push(5);
    pq.push(3);
    EXPECT_EQ(pq.top(), 5);
    pq.pop();
    EXPECT_EQ(pq.top(), 5);
    pq.pop();
    EXPECT_EQ(pq.top(), 3);
}

TEST_F(PriorityQueueTest, SelfSwapKeepsTopElement) {
    priority_queue<int> values;
    values.push(7);
    values.swap(values);
    EXPECT_EQ(values.size(), 1u);
    EXPECT_EQ(values.top(), 7);
}
