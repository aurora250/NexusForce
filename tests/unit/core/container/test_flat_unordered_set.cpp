#include <NeForce/core/container/flat_unordered_set.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FlatUnorderedSetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FlatUnorderedSetTest, DefaultConstructor) {
    flat_unordered_set<int> s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(FlatUnorderedSetTest, ConstructorWithCapacity) {
    flat_unordered_set<int> s(50);
    EXPECT_GE(s.capacity(), 16);
}

TEST_F(FlatUnorderedSetTest, ConstructorWithCapacityAndHash) {
    hash<int> hf;
    flat_unordered_set<int> s(30, hf);
    EXPECT_GE(s.capacity(), 16);
}

TEST_F(FlatUnorderedSetTest, ConstructorWithCapacityHashAndEqual) {
    hash<int> hf;
    equal_to<int> eql;
    flat_unordered_set<int> s(20, hf, eql);
    EXPECT_GE(s.capacity(), 16);
}

TEST_F(FlatUnorderedSetTest, InitializerListConstructor) {
    flat_unordered_set<int> s = {1, 2, 3};
    EXPECT_EQ(s.size(), 3);
    EXPECT_NE(s.find(1), s.end());
    EXPECT_NE(s.find(2), s.end());
    EXPECT_NE(s.find(3), s.end());
}

TEST_F(FlatUnorderedSetTest, RangeConstructor) {
    vector<int> vec = {1, 2, 3, 4, 5};
    flat_unordered_set<int> s(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 5);
}

TEST_F(FlatUnorderedSetTest, CopyConstructor) {
    flat_unordered_set<int> s1 = {1, 2, 3};
    flat_unordered_set<int> s2(s1);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(FlatUnorderedSetTest, CopyAssignment) {
    flat_unordered_set<int> s1 = {1, 2};
    flat_unordered_set<int> s2;
    s2 = s1;
    EXPECT_EQ(s2.size(), 2);
}

TEST_F(FlatUnorderedSetTest, MoveConstructor) {
    flat_unordered_set<int> s1 = {1, 2, 3};
    flat_unordered_set<int> s2(move(s1));
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(FlatUnorderedSetTest, MoveAssignment) {
    flat_unordered_set<int> s1 = {1, 2};
    flat_unordered_set<int> s2;
    s2 = move(s1);
    EXPECT_EQ(s2.size(), 2);
}

TEST_F(FlatUnorderedSetTest, BeginEnd) {
    flat_unordered_set<int> s = {1, 2, 3};
    int count = 0;
    for (auto it = s.begin(); it != s.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(FlatUnorderedSetTest, Empty) {
    flat_unordered_set<int> s;
    EXPECT_TRUE(s.empty());
    s.insert(1);
    EXPECT_FALSE(s.empty());
}

TEST_F(FlatUnorderedSetTest, InsertCopy) {
    flat_unordered_set<int> s;
    const int val = 42;
    auto result = s.insert(val);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(FlatUnorderedSetTest, InsertMove) {
    flat_unordered_set<int> s;
    auto result = s.insert(42);
    EXPECT_TRUE(result.second);
}

TEST_F(FlatUnorderedSetTest, InsertDuplicate) {
    flat_unordered_set<int> s = {1, 2, 3};
    auto result = s.insert(1);
    EXPECT_FALSE(result.second);
    EXPECT_EQ(s.size(), 3);
}

TEST_F(FlatUnorderedSetTest, Emplace) {
    flat_unordered_set<int> s;
    auto result = s.emplace(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(FlatUnorderedSetTest, EraseByKey) {
    flat_unordered_set<int> s = {1, 2, 3};
    auto erased = s.erase(2);
    EXPECT_EQ(erased, 1);
    EXPECT_EQ(s.find(2), s.end());
}

TEST_F(FlatUnorderedSetTest, EraseByIterator) {
    flat_unordered_set<int> s = {1, 2, 3};
    auto it = s.find(2);
    s.erase(it);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(FlatUnorderedSetTest, Clear) {
    flat_unordered_set<int> s = {1, 2, 3};
    s.clear();
    EXPECT_TRUE(s.empty());
}

TEST_F(FlatUnorderedSetTest, Find) {
    flat_unordered_set<int> s = {10, 20, 30};
    EXPECT_NE(s.find(20), s.end());
    EXPECT_EQ(s.find(99), s.end());
}

TEST_F(FlatUnorderedSetTest, Count) {
    flat_unordered_set<int> s = {1, 2, 3};
    EXPECT_EQ(s.count(2), 1);
    EXPECT_EQ(s.count(99), 0);
}

TEST_F(FlatUnorderedSetTest, Contains) {
    flat_unordered_set<int> s = {1, 2, 3};
    EXPECT_TRUE(s.contains(2));
    EXPECT_FALSE(s.contains(99));
}

TEST_F(FlatUnorderedSetTest, EqualRange) {
    flat_unordered_set<int> s = {1, 2, 3};
    auto range = s.equal_range(2);
    EXPECT_NE(range.first, s.end());
}

TEST_F(FlatUnorderedSetTest, Swap) {
    flat_unordered_set<int> s1 = {1, 2};
    flat_unordered_set<int> s2 = {3, 4, 5};
    s1.swap(s2);
    EXPECT_EQ(s1.size(), 3);
    EXPECT_EQ(s2.size(), 2);
}

TEST_F(FlatUnorderedSetTest, LargeInsert) {
    flat_unordered_set<int> s;
    for (int i = 0; i < 1000; ++i) {
        s.insert(i);
    }
    EXPECT_EQ(s.size(), 1000);
    EXPECT_NE(s.find(500), s.end());
}

TEST_F(FlatUnorderedSetTest, InsertAfterErase) {
    flat_unordered_set<int> s = {1, 2, 3, 4, 5};
    s.erase(1);
    s.erase(2);
    s.erase(3);
    auto result = s.insert(10);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(s.size(), 3);
}

TEST_F(FlatUnorderedSetTest, RangeBasedForLoop) {
    flat_unordered_set<int> s = {10, 20, 30};
    int sum = 0;
    for (int val: s) {
        sum += val;
    }
    EXPECT_EQ(sum, 60);
}

TEST_F(FlatUnorderedSetTest, StringKey) {
    flat_unordered_set<string> s;
    s.insert("hello");
    s.insert("world");
    EXPECT_EQ(s.size(), 2);
    EXPECT_NE(s.find("hello"), s.end());
}
