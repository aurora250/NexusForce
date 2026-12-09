#include <NeForce/core/container/flat_unordered_multiset.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FlatUnorderedMultisetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FlatUnorderedMultisetTest, DefaultConstructor) {
    flat_unordered_multiset<int> s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(FlatUnorderedMultisetTest, InitializerListConstructor) {
    flat_unordered_multiset<int> s = {1, 1, 2, 2, 3};
    EXPECT_EQ(s.size(), 5);
    EXPECT_EQ(s.count(1), 2);
    EXPECT_EQ(s.count(2), 2);
    EXPECT_EQ(s.count(3), 1);
}

TEST_F(FlatUnorderedMultisetTest, RangeConstructor) {
    vector<int> vec = {1, 1, 2, 3, 3, 3};
    flat_unordered_multiset<int> s(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 6);
}

TEST_F(FlatUnorderedMultisetTest, CopyConstructor) {
    flat_unordered_multiset<int> s1 = {1, 1, 2};
    flat_unordered_multiset<int> s2(s1);
    EXPECT_EQ(s2.size(), 3);
    EXPECT_EQ(s2.count(1), 2);
}

TEST_F(FlatUnorderedMultisetTest, MoveConstructor) {
    flat_unordered_multiset<int> s1 = {1, 2, 2};
    flat_unordered_multiset<int> s2(move(s1));
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(FlatUnorderedMultisetTest, MoveAssignment) {
    flat_unordered_multiset<int> s1 = {1, 1, 2};
    flat_unordered_multiset<int> s2;
    s2 = move(s1);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(FlatUnorderedMultisetTest, InsertDuplicate) {
    flat_unordered_multiset<int> s;
    s.insert(1);
    s.insert(1);
    s.insert(1);
    EXPECT_EQ(s.size(), 3);
    EXPECT_EQ(s.count(1), 3);
}

TEST_F(FlatUnorderedMultisetTest, Emplace) {
    flat_unordered_multiset<int> s;
    auto it = s.emplace(42);
    EXPECT_EQ(*it, 42);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(FlatUnorderedMultisetTest, EraseByKey) {
    flat_unordered_multiset<int> s = {1, 1, 2, 2, 2};
    auto erased = s.erase(2);
    EXPECT_EQ(erased, 3);
    EXPECT_EQ(s.count(2), 0);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(FlatUnorderedMultisetTest, EraseByIterator) {
    flat_unordered_multiset<int> s = {1, 1, 2};
    auto it = s.find(1);
    s.erase(it);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(FlatUnorderedMultisetTest, Clear) {
    flat_unordered_multiset<int> s = {1, 1, 2, 3};
    s.clear();
    EXPECT_TRUE(s.empty());
}

TEST_F(FlatUnorderedMultisetTest, Find) {
    flat_unordered_multiset<int> s = {10, 10, 20};
    auto it = s.find(10);
    EXPECT_NE(it, s.end());
    EXPECT_EQ(*it, 10);
}

TEST_F(FlatUnorderedMultisetTest, Count) {
    flat_unordered_multiset<int> s = {1, 1, 1, 2, 2, 3};
    EXPECT_EQ(s.count(1), 3);
    EXPECT_EQ(s.count(2), 2);
    EXPECT_EQ(s.count(3), 1);
    EXPECT_EQ(s.count(99), 0);
}

TEST_F(FlatUnorderedMultisetTest, Contains) {
    flat_unordered_multiset<int> s = {1, 1, 2};
    EXPECT_TRUE(s.contains(1));
    EXPECT_FALSE(s.contains(99));
}

TEST_F(FlatUnorderedMultisetTest, EqualRange) {
    flat_unordered_multiset<int> s = {1, 1, 2, 2, 3};
    auto range = s.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(*it, 2);
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(FlatUnorderedMultisetTest, Swap) {
    flat_unordered_multiset<int> s1 = {1, 1};
    flat_unordered_multiset<int> s2 = {2, 3, 4};
    s1.swap(s2);
    EXPECT_EQ(s1.size(), 3);
    EXPECT_EQ(s2.size(), 2);
}

TEST_F(FlatUnorderedMultisetTest, LargeInsert) {
    flat_unordered_multiset<int> s;
    for (int i = 0; i < 500; ++i) {
        s.insert(i);
        s.insert(i);
    }
    EXPECT_EQ(s.size(), 1000);
    EXPECT_EQ(s.count(100), 2);
}

TEST_F(FlatUnorderedMultisetTest, RangeBasedForLoop) {
    flat_unordered_multiset<int> s = {1, 1, 2, 2, 2};
    int sum = 0;
    for (int val: s) {
        sum += val;
    }
    EXPECT_EQ(sum, 8);
}
