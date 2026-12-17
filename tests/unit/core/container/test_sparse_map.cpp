#include <NeForce/core/container/sparse_map.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SparseMapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SparseMapTest, DefaultConstructor) {
    sparse_map<int, string> m;
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(SparseMapTest, ConstructorWithCompare) {
    sparse_map<int, string, greater<int>> m;
    EXPECT_TRUE(m.empty());
    m.insert({3, "three"});
    m.insert({1, "one"});
    m.insert({2, "two"});
    auto it = m.begin();
    EXPECT_EQ(it->first, 3);
    ++it;
    EXPECT_EQ(it->first, 2);
    ++it;
    EXPECT_EQ(it->first, 1);
}

TEST_F(SparseMapTest, InitializerListConstructor) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
    EXPECT_EQ(m[2], "two");
    EXPECT_EQ(m[3], "three");
}

TEST_F(SparseMapTest, InitializerListConstructorWithCompare) {
    sparse_map<int, string, greater<int>> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.size(), 2);
}

TEST_F(SparseMapTest, InitializerListAssignment) {
    sparse_map<int, string> m;
    m = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    sparse_map<int, string> m(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, RangeConstructorWithCompare) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    sparse_map<int, string, greater<int>> m(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(m.size(), 2);
}

TEST_F(SparseMapTest, CopyConstructor) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}, {3, "three"}};
    sparse_map<int, string> m2(m1);
    EXPECT_EQ(m2.size(), 3);
    EXPECT_EQ(m2[1], "one");
    EXPECT_EQ(m2[2], "two");
    EXPECT_EQ(m2[3], "three");
}

TEST_F(SparseMapTest, CopyAssignment) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{3, "three"}, {4, "four"}, {5, "five"}};
    m2 = m1;
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(SparseMapTest, CopyAssignmentSelf) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    m = m;
    EXPECT_EQ(m.size(), 2);
}

TEST_F(SparseMapTest, MoveConstructor) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}, {3, "three"}};
    sparse_map<int, string> m2(move(m1));
    EXPECT_EQ(m2.size(), 3);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(SparseMapTest, MoveAssignment) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{3, "three"}};
    m2 = move(m1);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(SparseMapTest, MoveAssignmentSelf) {
    sparse_map<int, string> m = {{1, "one"}};
    m = move(m);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(SparseMapTest, BeginEnd) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.begin();
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
    ++it;
    EXPECT_EQ(it->first, 2);
    ++it;
    EXPECT_EQ(it->first, 3);
    ++it;
    EXPECT_EQ(it, m.end());
}

TEST_F(SparseMapTest, ConstBeginEnd) {
    const sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.begin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(SparseMapTest, CbeginCend) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.cbegin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(SparseMapTest, ReverseBeginEnd) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto rit = m.rbegin();
    EXPECT_EQ(rit->first, 3);
    ++rit;
    EXPECT_EQ(rit->first, 2);
    ++rit;
    EXPECT_EQ(rit->first, 1);
    ++rit;
    EXPECT_EQ(rit, m.rend());
}

TEST_F(SparseMapTest, ConstReverseBeginEnd) {
    const sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto rit = m.rbegin();
    EXPECT_EQ(rit->first, 2);
}

TEST_F(SparseMapTest, CrbeginCrend) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto rit = m.crbegin();
    EXPECT_EQ(rit->first, 2);
}

TEST_F(SparseMapTest, Size) {
    sparse_map<int, int> m;
    EXPECT_EQ(m.size(), 0);
    m.insert({1, 10});
    EXPECT_EQ(m.size(), 1);
    m.insert({2, 20});
    EXPECT_EQ(m.size(), 2);
}

TEST_F(SparseMapTest, MaxSize) {
    sparse_map<int, int> m;
    EXPECT_GT(m.max_size(), 0);
}

TEST_F(SparseMapTest, Empty) {
    sparse_map<int, int> m;
    EXPECT_TRUE(m.empty());
    m.insert({1, 10});
    EXPECT_FALSE(m.empty());
    m.erase(1);
    EXPECT_TRUE(m.empty());
}

TEST_F(SparseMapTest, KeyComp) {
    sparse_map<int, string> m;
    auto comp = m.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
    EXPECT_FALSE(comp(1, 1));
}

TEST_F(SparseMapTest, ValueComp) {
    sparse_map<int, string> m;
    auto comp = m.value_comp();
    pair<const int, string> p1(1, "a");
    pair<const int, string> p2(2, "b");
    EXPECT_TRUE(comp(p1, p2));
}

TEST_F(SparseMapTest, InsertValue) {
    sparse_map<int, string> m;
    auto result = m.insert({1, "one"});
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->first, 1);
    EXPECT_EQ(result.first->second, "one");
}

TEST_F(SparseMapTest, InsertDuplicateKey) {
    sparse_map<int, string> m;
    m.insert({1, "one"});
    auto result = m.insert({1, "uno"});
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, InsertRvalue) {
    sparse_map<int, string> m;
    pair<int, string> p(1, "one");
    m.insert(move(p));
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, InsertWithHint) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.insert(m.begin(), {2, "two"});
    EXPECT_EQ(it->first, 2);
    EXPECT_EQ(m.size(), 3);
}

TEST_F(SparseMapTest, InsertWithHintRvalue) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    pair<int, string> p(2, "two");
    auto it = m.insert(m.begin(), move(p));
    EXPECT_EQ(it->first, 2);
}

TEST_F(SparseMapTest, InsertRange) {
    sparse_map<int, string> m;
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    m.insert(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
}

TEST_F(SparseMapTest, Emplace) {
    sparse_map<int, string> m;
    auto result = m.emplace(1, "one");
    EXPECT_TRUE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, EmplaceDuplicate) {
    sparse_map<int, string> m;
    m.emplace(1, "one");
    auto result = m.emplace(1, "uno");
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, EmplaceHint) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.emplace_hint(m.begin(), 2, "two");
    EXPECT_EQ(it->first, 2);
    EXPECT_EQ(m.size(), 3);
}

TEST_F(SparseMapTest, EraseByIterator) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.find(2);
    m.erase(it);
    EXPECT_EQ(m.size(), 2);
    EXPECT_EQ(m.find(2), m.end());
}

TEST_F(SparseMapTest, EraseByKey) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    size_t count = m.erase(1);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(SparseMapTest, EraseByNonExistentKey) {
    sparse_map<int, string> m = {{1, "one"}};
    size_t count = m.erase(99);
    EXPECT_EQ(count, 0);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(SparseMapTest, EraseRange) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}, {4, "four"}};
    auto first = m.find(2);
    auto last = m.find(4);
    m.erase(first, last);
    EXPECT_EQ(m.size(), 2);
    EXPECT_NE(m.find(1), m.end());
    EXPECT_NE(m.find(4), m.end());
}

TEST_F(SparseMapTest, Clear) {
    sparse_map<int, int> m = {{1, 10}, {2, 20}, {3, 30}};
    m.clear();
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(SparseMapTest, Find) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.find(2);
    EXPECT_NE(it, m.end());
    EXPECT_EQ(it->second, "two");
}

TEST_F(SparseMapTest, FindNonExistent) {
    sparse_map<int, string> m = {{1, "one"}};
    auto it = m.find(99);
    EXPECT_EQ(it, m.end());
}

TEST_F(SparseMapTest, ConstFind) {
    const sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    EXPECT_NE(it, m.end());
}

TEST_F(SparseMapTest, Count) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.count(1), 1);
    EXPECT_EQ(m.count(99), 0);
}

TEST_F(SparseMapTest, LowerBound) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto it = m.lower_bound(3);
    EXPECT_EQ(it->first, 3);
    it = m.lower_bound(4);
    EXPECT_EQ(it->first, 5);
    it = m.lower_bound(6);
    EXPECT_EQ(it, m.end());
}

TEST_F(SparseMapTest, ConstLowerBound) {
    const sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.lower_bound(2);
    EXPECT_EQ(it->first, 3);
}

TEST_F(SparseMapTest, UpperBound) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto it = m.upper_bound(3);
    EXPECT_EQ(it->first, 5);
    it = m.upper_bound(5);
    EXPECT_EQ(it, m.end());
}

TEST_F(SparseMapTest, ConstUpperBound) {
    const sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.upper_bound(1);
    EXPECT_EQ(it->first, 3);
}

TEST_F(SparseMapTest, EqualRange) {
    sparse_map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto range = m.equal_range(3);
    EXPECT_EQ(range.first->first, 3);
    EXPECT_EQ(range.second->first, 5);
}

TEST_F(SparseMapTest, ConstEqualRange) {
    const sparse_map<int, string> m = {{1, "one"}, {3, "three"}};
    auto range = m.equal_range(1);
    EXPECT_EQ(range.first->first, 1);
}

TEST_F(SparseMapTest, SubscriptOperator) {
    sparse_map<int, string> m;
    m[1] = "one";
    EXPECT_EQ(m[1], "one");
    m[1] = "uno";
    EXPECT_EQ(m[1], "uno");
}

TEST_F(SparseMapTest, SubscriptOperatorInsertDefault) {
    sparse_map<int, int> m;
    EXPECT_EQ(m[1], 0);
    m[1] = 42;
    EXPECT_EQ(m[1], 42);
}

TEST_F(SparseMapTest, SubscriptOperatorRvalueKey) {
    sparse_map<int, string> m;
    m[1] = "one";
    EXPECT_EQ(m[1], "one");
}

TEST_F(SparseMapTest, At) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.at(1), "one");
    m.at(1) = "uno";
    EXPECT_EQ(m.at(1), "uno");
}

TEST_F(SparseMapTest, ConstAt) {
    const sparse_map<int, string> m = {{1, "one"}};
    EXPECT_EQ(m.at(1), "one");
}

TEST_F(SparseMapTest, AtNonExistent) {
    sparse_map<int, string> m;
    EXPECT_THROW(ignore = m.at(1), value_exception);
}

TEST_F(SparseMapTest, Swap) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{3, "three"}, {4, "four"}, {5, "five"}};
    m1.swap(m2);
    EXPECT_EQ(m1.size(), 3);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(SparseMapTest, EqualTo) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m3 = {{1, "one"}, {2, "deux"}};
    EXPECT_TRUE(m1.equal_to(m2));
    EXPECT_FALSE(m1.equal_to(m3));
}

TEST_F(SparseMapTest, LessThan) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{1, "one"}, {3, "three"}};
    EXPECT_TRUE(m1.less_than(m2));
    EXPECT_FALSE(m2.less_than(m1));
}

TEST_F(SparseMapTest, EqualityOperator) {
    sparse_map<int, string> m1 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m2 = {{1, "one"}, {2, "two"}};
    sparse_map<int, string> m3 = {{1, "one"}};
    EXPECT_TRUE(m1 == m2);
    EXPECT_FALSE(m1 == m3);
}

TEST_F(SparseMapTest, InequalityOperator) {
    sparse_map<int, string> m1 = {{1, "one"}};
    sparse_map<int, string> m2 = {{2, "two"}};
    EXPECT_TRUE(m1 != m2);
}

TEST_F(SparseMapTest, LessThanOperator) {
    sparse_map<int, string> m1 = {{1, "one"}};
    sparse_map<int, string> m2 = {{2, "two"}};
    EXPECT_TRUE(m1 < m2);
}

TEST_F(SparseMapTest, GreaterThanOperator) {
    sparse_map<int, string> m1 = {{2, "two"}};
    sparse_map<int, string> m2 = {{1, "one"}};
    EXPECT_TRUE(m1 > m2);
}

TEST_F(SparseMapTest, StringKey) {
    sparse_map<string, int> m;
    m["hello"] = 1;
    m["world"] = 2;
    EXPECT_EQ(m["hello"], 1);
    EXPECT_EQ(m["world"], 2);
    EXPECT_EQ(m.size(), 2);
}

TEST_F(SparseMapTest, LargeInsert) {
    sparse_map<int, int> m;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        m.insert({i, i * 10});
    }
    EXPECT_EQ(m.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_EQ(m[i], i * 10);
    }
}

TEST_F(SparseMapTest, OrderPreservation) {
    sparse_map<int, string> m;
    m.insert({5, "five"});
    m.insert({1, "one"});
    m.insert({3, "three"});
    m.insert({2, "two"});
    m.insert({4, "four"});
    int expected = 1;
    for (const auto& p: m) {
        EXPECT_EQ(p.first, expected);
        ++expected;
    }
}

TEST_F(SparseMapTest, RangeBasedForLoop) {
    sparse_map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    int sum = 0;
    for (const auto& p: m) {
        sum += p.first;
    }
    EXPECT_EQ(sum, 6);
}

TEST_F(SparseMapTest, Reserve) {
    sparse_map<int, string> m;
    m.reserve(100);
    EXPECT_GE(m.capacity(), 100);
}

TEST_F(SparseMapTest, ShrinkToFit) {
    sparse_map<int, string> m;
    m.reserve(100);
    m.insert({1, "one"});
    m.insert({2, "two"});
    m.shrink_to_fit();
    EXPECT_LE(m.capacity(), 100);
}

TEST_F(SparseMapTest, IndexInsertionAndConstAtMissingThrow) {
    sparse_map<int, int> values;
    values[5] = 50;
    EXPECT_EQ(values[5], 50);
    values[1] = 10;
    EXPECT_EQ(values.at(1), 10);
    const auto& const_values = values;
    EXPECT_EQ(const_values.at(5), 50);
    EXPECT_THROW(static_cast<void>(const_values.at(2)), value_exception);
    EXPECT_THROW(static_cast<void>(values.at(2)), value_exception);
}
