#include <NeForce/core/container/sparse_set.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SparseSetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SparseSetTest, DefaultConstructor) {
    sparse_set<int> s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(SparseSetTest, ConstructorWithCompare) {
    sparse_set<int, greater<int>> s;
    EXPECT_TRUE(s.empty());
    s.insert(3);
    s.insert(1);
    s.insert(2);
    auto it = s.begin();
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 1);
}

TEST_F(SparseSetTest, InitializerListConstructor) {
    sparse_set<int> s = {1, 2, 3, 4, 5};
    EXPECT_EQ(s.size(), 5);
    EXPECT_NE(s.find(1), s.end());
    EXPECT_NE(s.find(5), s.end());
}

TEST_F(SparseSetTest, InitializerListConstructorWithCompare) {
    sparse_set<int, greater<int>> s = {1, 2, 3};
    EXPECT_EQ(s.size(), 3);
    auto it = s.begin();
    EXPECT_EQ(*it, 3);
}

TEST_F(SparseSetTest, InitializerListAssignment) {
    sparse_set<int> s;
    s = {10, 20, 30};
    EXPECT_EQ(s.size(), 3);
    EXPECT_NE(s.find(10), s.end());
}

TEST_F(SparseSetTest, RangeConstructor) {
    vector<int> vec = {5, 2, 8, 1, 9};
    sparse_set<int> s(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 5);
    vector<int> expected = {1, 2, 5, 8, 9};
    auto it = expected.begin();
    for (auto val: s) {
        EXPECT_EQ(val, *it);
        ++it;
    }
}

TEST_F(SparseSetTest, RangeConstructorWithCompare) {
    vector<int> vec = {1, 2, 3};
    sparse_set<int, greater<int>> s(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(s.size(), 3);
}

TEST_F(SparseSetTest, CopyConstructor) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2(s1);
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(1), s2.end());
}

TEST_F(SparseSetTest, CopyAssignment) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {4, 5};
    s2 = s1;
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(1), s2.end());
}

TEST_F(SparseSetTest, MoveConstructor) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2(move(s1));
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(2), s2.end());
}

TEST_F(SparseSetTest, MoveAssignment) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {4, 5};
    s2 = move(s1);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(SparseSetTest, BeginEnd) {
    sparse_set<int> s = {3, 1, 2};
    auto it = s.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(it, s.end());
}

TEST_F(SparseSetTest, CbeginCend) {
    sparse_set<int> s = {3, 1, 2};
    auto it = s.cbegin();
    EXPECT_EQ(*it, 1);
}

TEST_F(SparseSetTest, ReverseBeginEnd) {
    sparse_set<int> s = {1, 2, 3};
    auto rit = s.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
    ++rit;
    EXPECT_EQ(*rit, 1);
    ++rit;
    EXPECT_EQ(rit, s.rend());
}

TEST_F(SparseSetTest, CrbeginCrend) {
    sparse_set<int> s = {1, 2, 3};
    auto rit = s.crbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(SparseSetTest, Size) {
    sparse_set<int> s;
    EXPECT_EQ(s.size(), 0);
    s.insert(1);
    EXPECT_EQ(s.size(), 1);
    s.insert(2);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(SparseSetTest, MaxSize) {
    sparse_set<int> s;
    EXPECT_GT(s.max_size(), 0);
}

TEST_F(SparseSetTest, Empty) {
    sparse_set<int> s;
    EXPECT_TRUE(s.empty());
    s.insert(1);
    EXPECT_FALSE(s.empty());
    s.erase(1);
    EXPECT_TRUE(s.empty());
}

TEST_F(SparseSetTest, KeyComp) {
    sparse_set<int> s;
    auto comp = s.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
}

TEST_F(SparseSetTest, ValueComp) {
    sparse_set<int> s;
    auto comp = s.value_comp();
    EXPECT_TRUE(comp(1, 2));
}

TEST_F(SparseSetTest, InsertValue) {
    sparse_set<int> s;
    auto result = s.insert(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(SparseSetTest, InsertDuplicate) {
    sparse_set<int> s;
    s.insert(42);
    auto result = s.insert(42);
    EXPECT_FALSE(result.second);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SparseSetTest, InsertRvalue) {
    sparse_set<string> s;
    string str = "hello";
    s.insert(move(str));
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SparseSetTest, InsertWithHint) {
    sparse_set<int> s = {1, 3, 5};
    auto it = s.insert(s.begin(), 2);
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(s.size(), 4);
}

TEST_F(SparseSetTest, InsertWithHintRvalue) {
    sparse_set<int> s = {1, 3};
    auto it = s.insert(s.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseSetTest, InsertRange) {
    sparse_set<int> s;
    vector<int> vec = {5, 2, 8, 1, 9};
    s.insert(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 5);
}

TEST_F(SparseSetTest, Emplace) {
    sparse_set<int> s;
    auto result = s.emplace(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(SparseSetTest, EmplaceDuplicate) {
    sparse_set<int> s;
    s.emplace(42);
    auto result = s.emplace(42);
    EXPECT_FALSE(result.second);
}

TEST_F(SparseSetTest, EmplaceHint) {
    sparse_set<int> s = {1, 3, 5};
    auto it = s.emplace_hint(s.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseSetTest, EraseByIterator) {
    sparse_set<int> s = {1, 2, 3};
    auto it = s.find(2);
    s.erase(it);
    EXPECT_EQ(s.size(), 2);
    EXPECT_EQ(s.find(2), s.end());
}

TEST_F(SparseSetTest, EraseByKey) {
    sparse_set<int> s = {1, 2, 3};
    size_t count = s.erase(2);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(SparseSetTest, EraseByNonExistentKey) {
    sparse_set<int> s = {1, 2};
    size_t count = s.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(SparseSetTest, EraseRange) {
    sparse_set<int> s = {1, 2, 3, 4, 5};
    auto first = s.find(2);
    auto last = s.find(4);
    s.erase(first, last);
    EXPECT_EQ(s.size(), 3);
    EXPECT_NE(s.find(1), s.end());
    EXPECT_NE(s.find(4), s.end());
    EXPECT_NE(s.find(5), s.end());
}

TEST_F(SparseSetTest, Clear) {
    sparse_set<int> s = {1, 2, 3};
    s.clear();
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(SparseSetTest, Find) {
    sparse_set<int> s = {1, 2, 3};
    auto it = s.find(2);
    EXPECT_NE(it, s.end());
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseSetTest, FindNonExistent) {
    sparse_set<int> s = {1, 2};
    auto it = s.find(99);
    EXPECT_EQ(it, s.end());
}

TEST_F(SparseSetTest, ConstFind) {
    const sparse_set<int> s = {1, 2, 3};
    auto it = s.find(1);
    EXPECT_NE(it, s.end());
}

TEST_F(SparseSetTest, Count) {
    sparse_set<int> s = {1, 2, 3};
    EXPECT_EQ(s.count(2), 1);
    EXPECT_EQ(s.count(99), 0);
}

TEST_F(SparseSetTest, LowerBound) {
    sparse_set<int> s = {1, 3, 5, 7};
    auto it = s.lower_bound(3);
    EXPECT_EQ(*it, 3);
    it = s.lower_bound(4);
    EXPECT_EQ(*it, 5);
    it = s.lower_bound(8);
    EXPECT_EQ(it, s.end());
}

TEST_F(SparseSetTest, ConstLowerBound) {
    const sparse_set<int> s = {1, 3, 5};
    auto it = s.lower_bound(2);
    EXPECT_EQ(*it, 3);
}

TEST_F(SparseSetTest, UpperBound) {
    sparse_set<int> s = {1, 3, 5, 7};
    auto it = s.upper_bound(3);
    EXPECT_EQ(*it, 5);
    it = s.upper_bound(7);
    EXPECT_EQ(it, s.end());
}

TEST_F(SparseSetTest, ConstUpperBound) {
    const sparse_set<int> s = {1, 3, 5};
    auto it = s.upper_bound(1);
    EXPECT_EQ(*it, 3);
}

TEST_F(SparseSetTest, EqualRange) {
    sparse_set<int> s = {1, 3, 5, 7};
    auto range = s.equal_range(3);
    EXPECT_EQ(*range.first, 3);
    EXPECT_EQ(*range.second, 5);
}

TEST_F(SparseSetTest, ConstEqualRange) {
    const sparse_set<int> s = {1, 3, 5};
    auto range = s.equal_range(1);
    EXPECT_EQ(*range.first, 1);
}

TEST_F(SparseSetTest, Swap) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {4, 5, 6, 7};
    s1.swap(s2);
    EXPECT_EQ(s1.size(), 4);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(SparseSetTest, EqualTo) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {1, 2, 3};
    sparse_set<int> s3 = {1, 2, 4};
    EXPECT_TRUE(s1.equal_to(s2));
    EXPECT_FALSE(s1.equal_to(s3));
}

TEST_F(SparseSetTest, LessThan) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {1, 2, 4};
    EXPECT_TRUE(s1.less_than(s2));
}

TEST_F(SparseSetTest, EqualityOperator) {
    sparse_set<int> s1 = {1, 2, 3};
    sparse_set<int> s2 = {1, 2, 3};
    sparse_set<int> s3 = {1, 2};
    EXPECT_TRUE(s1 == s2);
    EXPECT_FALSE(s1 == s3);
}

TEST_F(SparseSetTest, InequalityOperator) {
    sparse_set<int> s1 = {1, 2};
    sparse_set<int> s2 = {3, 4};
    EXPECT_TRUE(s1 != s2);
}

TEST_F(SparseSetTest, LessThanOperator) {
    sparse_set<int> s1 = {1, 2};
    sparse_set<int> s2 = {1, 3};
    EXPECT_TRUE(s1 < s2);
}

TEST_F(SparseSetTest, GreaterThanOperator) {
    sparse_set<int> s1 = {1, 3};
    sparse_set<int> s2 = {1, 2};
    EXPECT_TRUE(s1 > s2);
}

TEST_F(SparseSetTest, StringKey) {
    sparse_set<string> s;
    s.insert("banana");
    s.insert("apple");
    s.insert("cherry");
    auto it = s.begin();
    EXPECT_EQ(*it, "apple");
    ++it;
    EXPECT_EQ(*it, "banana");
    ++it;
    EXPECT_EQ(*it, "cherry");
}

TEST_F(SparseSetTest, LargeInsert) {
    sparse_set<int> s;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        s.insert(i * 2);
    }
    EXPECT_EQ(s.size(), count);
    EXPECT_EQ(*s.begin(), 0);
    EXPECT_EQ(*s.rbegin(), (count - 1) * 2);
}

TEST_F(SparseSetTest, DuplicateValuesIgnored) {
    sparse_set<int> s;
    s.insert(1);
    s.insert(1);
    s.insert(1);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SparseSetTest, RangeBasedForLoop) {
    sparse_set<int> s = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto val: s) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST_F(SparseSetTest, Reserve) {
    sparse_set<int> s;
    s.reserve(100);
    EXPECT_GE(s.capacity(), 100);
}

TEST_F(SparseSetTest, SelfMoveAssignmentKeepsElements) {
    sparse_set<int> values;
    values.insert(1);
    values.insert(2);
    sparse_set<int>& alias = values;
    values = move(alias);
    EXPECT_EQ(values.size(), 2u);
    EXPECT_EQ(values.count(1), 1u);
}
