#include <NeForce/core/container/map.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class MapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MapTest, DefaultConstructor) {
    map<int, string> m;
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(MapTest, ConstructorWithCompare) {
    map<int, string, greater<int>> m;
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

TEST_F(MapTest, InitializerListConstructor) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
    EXPECT_EQ(m[2], "two");
    EXPECT_EQ(m[3], "three");
}

TEST_F(MapTest, InitializerListConstructorWithCompare) {
    map<int, string, greater<int>> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.size(), 2);
}

TEST_F(MapTest, InitializerListAssignment) {
    map<int, string> m;
    m = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    map<int, string> m(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, RangeConstructorWithCompare) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    map<int, string, greater<int>> m(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(m.size(), 2);
}

TEST_F(MapTest, CopyConstructor) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}, {3, "three"}};
    map<int, string> m2(m1);
    EXPECT_EQ(m2.size(), 3);
    EXPECT_EQ(m2[1], "one");
    EXPECT_EQ(m2[2], "two");
    EXPECT_EQ(m2[3], "three");
}

TEST_F(MapTest, CopyAssignment) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{3, "three"}, {4, "four"}, {5, "five"}};
    m2 = m1;
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(MapTest, CopyAssignmentSelf) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    m = m;
    EXPECT_EQ(m.size(), 2);
}

TEST_F(MapTest, MoveConstructor) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}, {3, "three"}};
    map<int, string> m2(move(m1));
    EXPECT_EQ(m2.size(), 3);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(MapTest, MoveAssignment) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{3, "three"}};
    m2 = move(m1);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(MapTest, MoveAssignmentSelf) {
    map<int, string> m = {{1, "one"}};
    m = move(m);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(MapTest, BeginEnd) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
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

TEST_F(MapTest, ConstBeginEnd) {
    const map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.begin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(MapTest, CbeginCend) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.cbegin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(MapTest, ReverseBeginEnd) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto rit = m.rbegin();
    EXPECT_EQ(rit->first, 3);
    ++rit;
    EXPECT_EQ(rit->first, 2);
    ++rit;
    EXPECT_EQ(rit->first, 1);
    ++rit;
    EXPECT_EQ(rit, m.rend());
}

TEST_F(MapTest, ConstReverseBeginEnd) {
    const map<int, string> m = {{1, "one"}, {2, "two"}};
    auto rit = m.rbegin();
    EXPECT_EQ(rit->first, 2);
}

TEST_F(MapTest, CrbeginCrend) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    auto rit = m.crbegin();
    EXPECT_EQ(rit->first, 2);
}

TEST_F(MapTest, Size) {
    map<int, int> m;
    EXPECT_EQ(m.size(), 0);
    m.insert({1, 10});
    EXPECT_EQ(m.size(), 1);
    m.insert({2, 20});
    EXPECT_EQ(m.size(), 2);
}

TEST_F(MapTest, MaxSize) {
    map<int, int> m;
    EXPECT_GT(m.max_size(), 0);
}

TEST_F(MapTest, Empty) {
    map<int, int> m;
    EXPECT_TRUE(m.empty());
    m.insert({1, 10});
    EXPECT_FALSE(m.empty());
    m.erase(1);
    EXPECT_TRUE(m.empty());
}

TEST_F(MapTest, KeyComp) {
    map<int, string> m;
    auto comp = m.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
    EXPECT_FALSE(comp(1, 1));
}

TEST_F(MapTest, ValueComp) {
    map<int, string> m;
    auto comp = m.value_comp();
    pair<const int, string> p1(1, "a");
    pair<const int, string> p2(2, "b");
    EXPECT_TRUE(comp(p1, p2));
}

TEST_F(MapTest, InsertValue) {
    map<int, string> m;
    auto result = m.insert({1, "one"});
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->first, 1);
    EXPECT_EQ(result.first->second, "one");
}

TEST_F(MapTest, InsertDuplicateKey) {
    map<int, string> m;
    m.insert({1, "one"});
    auto result = m.insert({1, "uno"});
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, InsertRvalue) {
    map<int, string> m;
    pair<int, string> p(1, "one");
    m.insert(move(p));
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, InsertWithHint) {
    map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.insert(m.begin(), {2, "two"});
    EXPECT_EQ(it->first, 2);
    EXPECT_EQ(m.size(), 3);
}

TEST_F(MapTest, InsertWithHintRvalue) {
    map<int, string> m = {{1, "one"}, {3, "three"}};
    pair<int, string> p(2, "two");
    auto it = m.insert(m.begin(), move(p));
    EXPECT_EQ(it->first, 2);
}

TEST_F(MapTest, InsertRange) {
    map<int, string> m;
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    m.insert(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
}

TEST_F(MapTest, Emplace) {
    map<int, string> m;
    auto result = m.emplace(1, "one");
    EXPECT_TRUE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, EmplaceDuplicate) {
    map<int, string> m;
    m.emplace(1, "one");
    auto result = m.emplace(1, "uno");
    EXPECT_FALSE(result.second);
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, EmplaceHint) {
    map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.emplace_hint(m.begin(), 2, "two");
    EXPECT_EQ(it->first, 2);
    EXPECT_EQ(m.size(), 3);
}

TEST_F(MapTest, EraseByIterator) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.find(2);
    m.erase(it);
    EXPECT_EQ(m.size(), 2);
    EXPECT_EQ(m.find(2), m.end());
}

TEST_F(MapTest, EraseByKey) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    size_t count = m.erase(1);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(MapTest, EraseByNonExistentKey) {
    map<int, string> m = {{1, "one"}};
    size_t count = m.erase(99);
    EXPECT_EQ(count, 0);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(MapTest, EraseRange) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}, {4, "four"}};
    auto first = m.find(2);
    auto last = m.find(4);
    m.erase(first, last);
    EXPECT_EQ(m.size(), 2);
    EXPECT_NE(m.find(1), m.end());
    EXPECT_NE(m.find(4), m.end());
}

TEST_F(MapTest, Clear) {
    map<int, int> m = {{1, 10}, {2, 20}, {3, 30}};
    m.clear();
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(MapTest, Find) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = m.find(2);
    EXPECT_NE(it, m.end());
    EXPECT_EQ(it->second, "two");
}

TEST_F(MapTest, FindNonExistent) {
    map<int, string> m = {{1, "one"}};
    auto it = m.find(99);
    EXPECT_EQ(it, m.end());
}

TEST_F(MapTest, ConstFind) {
    const map<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    EXPECT_NE(it, m.end());
}

TEST_F(MapTest, Count) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.count(1), 1);
    EXPECT_EQ(m.count(99), 0);
}

TEST_F(MapTest, LowerBound) {
    map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto it = m.lower_bound(3);
    EXPECT_EQ(it->first, 3);
    it = m.lower_bound(4);
    EXPECT_EQ(it->first, 5);
    it = m.lower_bound(6);
    EXPECT_EQ(it, m.end());
}

TEST_F(MapTest, ConstLowerBound) {
    const map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.lower_bound(2);
    EXPECT_EQ(it->first, 3);
}

TEST_F(MapTest, UpperBound) {
    map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto it = m.upper_bound(3);
    EXPECT_EQ(it->first, 5);
    it = m.upper_bound(5);
    EXPECT_EQ(it, m.end());
}

TEST_F(MapTest, ConstUpperBound) {
    const map<int, string> m = {{1, "one"}, {3, "three"}};
    auto it = m.upper_bound(1);
    EXPECT_EQ(it->first, 3);
}

TEST_F(MapTest, EqualRange) {
    map<int, string> m = {{1, "one"}, {3, "three"}, {5, "five"}};
    auto range = m.equal_range(3);
    EXPECT_EQ(range.first->first, 3);
    EXPECT_EQ(range.second->first, 5);
}

TEST_F(MapTest, ConstEqualRange) {
    const map<int, string> m = {{1, "one"}, {3, "three"}};
    auto range = m.equal_range(1);
    EXPECT_EQ(range.first->first, 1);
}

TEST_F(MapTest, SubscriptOperator) {
    map<int, string> m;
    m[1] = "one";
    EXPECT_EQ(m[1], "one");
    m[1] = "uno";
    EXPECT_EQ(m[1], "uno");
}

TEST_F(MapTest, SubscriptOperatorInsertDefault) {
    map<int, int> m;
    EXPECT_EQ(m[1], 0);
    m[1] = 42;
    EXPECT_EQ(m[1], 42);
}

TEST_F(MapTest, SubscriptOperatorRvalueKey) {
    map<int, string> m;
    m[1] = "one";
    EXPECT_EQ(m[1], "one");
}

TEST_F(MapTest, At) {
    map<int, string> m = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(m.at(1), "one");
    m.at(1) = "uno";
    EXPECT_EQ(m.at(1), "uno");
}

TEST_F(MapTest, ConstAt) {
    const map<int, string> m = {{1, "one"}};
    EXPECT_EQ(m.at(1), "one");
}

TEST_F(MapTest, Swap) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{3, "three"}, {4, "four"}, {5, "five"}};
    m1.swap(m2);
    EXPECT_EQ(m1.size(), 3);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2[1], "one");
}

TEST_F(MapTest, EqualTo) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{1, "one"}, {2, "two"}};
    map<int, string> m3 = {{1, "one"}, {2, "deux"}};
    EXPECT_TRUE(m1.equal_to(m2));
    EXPECT_FALSE(m1.equal_to(m3));
}

TEST_F(MapTest, LessThan) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{1, "one"}, {3, "three"}};
    EXPECT_TRUE(m1.less_than(m2));
    EXPECT_FALSE(m2.less_than(m1));
}

TEST_F(MapTest, EqualityOperator) {
    map<int, string> m1 = {{1, "one"}, {2, "two"}};
    map<int, string> m2 = {{1, "one"}, {2, "two"}};
    map<int, string> m3 = {{1, "one"}};
    EXPECT_TRUE(m1 == m2);
    EXPECT_FALSE(m1 == m3);
}

TEST_F(MapTest, InequalityOperator) {
    map<int, string> m1 = {{1, "one"}};
    map<int, string> m2 = {{2, "two"}};
    EXPECT_TRUE(m1 != m2);
}

TEST_F(MapTest, LessThanOperator) {
    map<int, string> m1 = {{1, "one"}};
    map<int, string> m2 = {{2, "two"}};
    EXPECT_TRUE(m1 < m2);
}

TEST_F(MapTest, GreaterThanOperator) {
    map<int, string> m1 = {{2, "two"}};
    map<int, string> m2 = {{1, "one"}};
    EXPECT_TRUE(m1 > m2);
}

TEST_F(MapTest, StringKey) {
    map<string, int> m;
    m["hello"] = 1;
    m["world"] = 2;
    EXPECT_EQ(m["hello"], 1);
    EXPECT_EQ(m["world"], 2);
    EXPECT_EQ(m.size(), 2);
}

TEST_F(MapTest, LargeInsert) {
    map<int, int> m;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        m.insert({i, i * 10});
    }
    EXPECT_EQ(m.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_EQ(m[i], i * 10);
    }
}

TEST_F(MapTest, OrderPreservation) {
    map<int, string> m;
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

TEST_F(MapTest, RangeBasedForLoop) {
    map<int, string> m = {{1, "one"}, {2, "two"}, {3, "three"}};
    int sum = 0;
    for (const auto& p: m) {
        sum += p.first;
    }
    EXPECT_EQ(sum, 6);
}
