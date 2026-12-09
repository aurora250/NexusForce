#include <NeForce/core/container/sparse_multimap.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SparseMultimapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SparseMultimapTest, DefaultConstructor) {
    sparse_multimap<int, string> mm;
    EXPECT_TRUE(mm.empty());
    EXPECT_EQ(mm.size(), 0);
}

TEST_F(SparseMultimapTest, ConstructorWithCompare) {
    sparse_multimap<int, string, greater<int>> mm;
    EXPECT_TRUE(mm.empty());
    mm.insert({3, "three"});
    mm.insert({1, "one"});
    mm.insert({2, "two"});
    auto it = mm.begin();
    EXPECT_EQ(it->first, 3);
}

TEST_F(SparseMultimapTest, InitializerListConstructor) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}, {3, "three"}};
    EXPECT_EQ(mm.size(), 4);
}

TEST_F(SparseMultimapTest, InitializerListAssignment) {
    sparse_multimap<int, string> mm;
    mm = {{1, "one"}, {2, "two"}, {2, "second"}};
    EXPECT_EQ(mm.size(), 3);
}

TEST_F(SparseMultimapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {2, "deux"}};
    sparse_multimap<int, string> mm(vec.begin(), vec.end());
    EXPECT_EQ(mm.size(), 3);
}

TEST_F(SparseMultimapTest, RangeConstructorWithCompare) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string, greater<int>> mm(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(mm.size(), 2);
}

TEST_F(SparseMultimapTest, CopyConstructor) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    sparse_multimap<int, string> mm2(mm1);
    EXPECT_EQ(mm2.size(), 3);
}

TEST_F(SparseMultimapTest, CopyAssignment) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string> mm2 = {{3, "three"}};
    mm2 = mm1;
    EXPECT_EQ(mm2.size(), 2);
}

TEST_F(SparseMultimapTest, MoveConstructor) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string> mm2(move(mm1));
    EXPECT_EQ(mm2.size(), 2);
}

TEST_F(SparseMultimapTest, MoveAssignment) {
    sparse_multimap<int, string> mm1 = {{1, "one"}};
    sparse_multimap<int, string> mm2 = {{2, "two"}};
    mm2 = move(mm1);
    EXPECT_EQ(mm2.size(), 1);
}

TEST_F(SparseMultimapTest, BeginEnd) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = mm.begin();
    EXPECT_EQ(it->first, 1);
    ++it;
    EXPECT_EQ(it->first, 2);
    ++it;
    EXPECT_EQ(it->first, 3);
    ++it;
    EXPECT_EQ(it, mm.end());
}

TEST_F(SparseMultimapTest, CbeginCend) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}};
    auto it = mm.cbegin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(SparseMultimapTest, ReverseBeginEnd) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto rit = mm.rbegin();
    EXPECT_EQ(rit->first, 3);
    ++rit;
    EXPECT_EQ(rit->first, 2);
}

TEST_F(SparseMultimapTest, Size) {
    sparse_multimap<int, string> mm;
    EXPECT_EQ(mm.size(), 0);
    mm.insert({1, "one"});
    EXPECT_EQ(mm.size(), 1);
}

TEST_F(SparseMultimapTest, MaxSize) {
    sparse_multimap<int, int> mm;
    EXPECT_GT(mm.max_size(), 0);
}

TEST_F(SparseMultimapTest, Empty) {
    sparse_multimap<int, string> mm;
    EXPECT_TRUE(mm.empty());
    mm.insert({1, "one"});
    EXPECT_FALSE(mm.empty());
}

TEST_F(SparseMultimapTest, KeyComp) {
    sparse_multimap<int, string> mm;
    auto comp = mm.key_comp();
    EXPECT_TRUE(comp(1, 2));
}

TEST_F(SparseMultimapTest, ValueComp) {
    sparse_multimap<int, string> mm;
    auto comp = mm.value_comp();
    pair<const int, string> p1(1, "a");
    pair<const int, string> p2(2, "b");
    EXPECT_TRUE(comp(p1, p2));
}

TEST_F(SparseMultimapTest, InsertValue) {
    sparse_multimap<int, string> mm;
    auto it = mm.insert({1, "one"});
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
}

TEST_F(SparseMultimapTest, InsertDuplicateKeys) {
    sparse_multimap<int, string> mm;
    mm.insert({1, "one"});
    mm.insert({1, "uno"});
    mm.insert({1, "eins"});
    EXPECT_EQ(mm.size(), 3);
    EXPECT_EQ(mm.count(1), 3);
}

TEST_F(SparseMultimapTest, InsertRvalue) {
    sparse_multimap<int, string> mm;
    pair<int, string> p(1, "one");
    mm.insert(move(p));
    EXPECT_EQ(mm.size(), 1);
}

TEST_F(SparseMultimapTest, InsertWithHint) {
    sparse_multimap<int, string> mm = {{1, "one"}, {3, "three"}};
    auto it = mm.insert(mm.begin(), {2, "two"});
    EXPECT_EQ(it->first, 2);
}

TEST_F(SparseMultimapTest, InsertRange) {
    sparse_multimap<int, string> mm;
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {2, "deux"}};
    mm.insert(vec.begin(), vec.end());
    EXPECT_EQ(mm.size(), 3);
}

TEST_F(SparseMultimapTest, Emplace) {
    sparse_multimap<int, string> mm;
    auto it = mm.emplace(1, "one");
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
}

TEST_F(SparseMultimapTest, EmplaceDuplicate) {
    sparse_multimap<int, string> mm;
    mm.emplace(1, "one");
    auto it = mm.emplace(1, "uno");
    EXPECT_EQ(mm.size(), 2);
    EXPECT_EQ(it->second, "uno");
}

TEST_F(SparseMultimapTest, EmplaceHint) {
    sparse_multimap<int, string> mm = {{1, "one"}, {3, "three"}};
    auto it = mm.emplace_hint(mm.begin(), 2, "two");
    EXPECT_EQ(it->first, 2);
    EXPECT_EQ(mm.size(), 3);
}

TEST_F(SparseMultimapTest, EraseByIterator) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto it = mm.find(2);
    mm.erase(it);
    EXPECT_EQ(mm.size(), 2);
}

TEST_F(SparseMultimapTest, EraseByKey) {
    sparse_multimap<int, string> mm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    size_t count = mm.erase(1);
    EXPECT_EQ(count, 2);
    EXPECT_EQ(mm.size(), 1);
}

TEST_F(SparseMultimapTest, EraseByNonExistentKey) {
    sparse_multimap<int, string> mm = {{1, "one"}};
    size_t count = mm.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(SparseMultimapTest, EraseRange) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}, {3, "three"}};
    auto range = mm.equal_range(2);
    mm.erase(range.first, range.second);
    EXPECT_EQ(mm.size(), 2);
    EXPECT_EQ(mm.count(2), 0);
}

TEST_F(SparseMultimapTest, Clear) {
    sparse_multimap<int, int> mm = {{1, 10}, {2, 20}, {2, 30}};
    mm.clear();
    EXPECT_TRUE(mm.empty());
}

TEST_F(SparseMultimapTest, Find) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}};
    auto it = mm.find(2);
    EXPECT_NE(it, mm.end());
    EXPECT_EQ(it->first, 2);
}

TEST_F(SparseMultimapTest, FindNonExistent) {
    sparse_multimap<int, string> mm = {{1, "one"}};
    auto it = mm.find(99);
    EXPECT_EQ(it, mm.end());
}

TEST_F(SparseMultimapTest, ConstFind) {
    const sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}};
    auto it = mm.find(1);
    EXPECT_NE(it, mm.end());
}

TEST_F(SparseMultimapTest, Count) {
    sparse_multimap<int, string> mm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    EXPECT_EQ(mm.count(1), 2);
    EXPECT_EQ(mm.count(2), 1);
    EXPECT_EQ(mm.count(99), 0);
}

TEST_F(SparseMultimapTest, LowerBound) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}, {3, "three"}};
    auto it = mm.lower_bound(2);
    EXPECT_EQ(it->first, 2);
    it = mm.lower_bound(0);
    EXPECT_EQ(it->first, 1);
}

TEST_F(SparseMultimapTest, UpperBound) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}, {3, "three"}};
    auto it = mm.upper_bound(2);
    EXPECT_EQ(it->first, 3);
}

TEST_F(SparseMultimapTest, EqualRange) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}, {3, "three"}};
    auto range = mm.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(it->first, 2);
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(SparseMultimapTest, ConstEqualRange) {
    const sparse_multimap<int, string> mm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    auto range = mm.equal_range(1);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(SparseMultimapTest, Swap) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string> mm2 = {{3, "three"}, {4, "four"}};
    mm1.swap(mm2);
    EXPECT_EQ(mm1.size(), 2);
    EXPECT_EQ(mm2.size(), 2);
}

TEST_F(SparseMultimapTest, EqualTo) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    sparse_multimap<int, string> mm2 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    sparse_multimap<int, string> mm3 = {{1, "one"}, {2, "two"}};
    EXPECT_TRUE(mm1.equal_to(mm2));
    EXPECT_FALSE(mm1.equal_to(mm3));
}

TEST_F(SparseMultimapTest, LessThan) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string> mm2 = {{1, "one"}, {3, "three"}};
    EXPECT_TRUE(mm1.less_than(mm2));
}

TEST_F(SparseMultimapTest, EqualityOperator) {
    sparse_multimap<int, string> mm1 = {{1, "one"}, {2, "two"}};
    sparse_multimap<int, string> mm2 = {{1, "one"}, {2, "two"}};
    EXPECT_TRUE(mm1 == mm2);
}

TEST_F(SparseMultimapTest, LessThanOperator) {
    sparse_multimap<int, string> mm1 = {{1, "one"}};
    sparse_multimap<int, string> mm2 = {{2, "two"}};
    EXPECT_TRUE(mm1 < mm2);
}

TEST_F(SparseMultimapTest, DuplicateKeyOrderPreserved) {
    sparse_multimap<int, string> mm;
    mm.insert({1, "first"});
    mm.insert({1, "second"});
    mm.insert({1, "third"});
    auto range = mm.equal_range(1);
    auto it = range.first;
    EXPECT_EQ(it->second, "first");
    ++it;
    EXPECT_EQ(it->second, "second");
    ++it;
    EXPECT_EQ(it->second, "third");
}

TEST_F(SparseMultimapTest, StringKey) {
    sparse_multimap<string, int> mm;
    mm.insert({"apple", 1});
    mm.insert({"apple", 2});
    mm.insert({"banana", 3});
    EXPECT_EQ(mm.size(), 3);
    EXPECT_EQ(mm.count("apple"), 2);
    EXPECT_EQ(mm.count("banana"), 1);
}

TEST_F(SparseMultimapTest, LargeInsertWithDuplicates) {
    sparse_multimap<int, int> mm;
    const int count = 500;
    for (int i = 0; i < count; ++i) {
        mm.insert({i % 10, i});
    }
    EXPECT_EQ(mm.size(), count);
    EXPECT_EQ(mm.count(0), 50);
    EXPECT_EQ(mm.count(5), 50);
}

TEST_F(SparseMultimapTest, RangeBasedForLoop) {
    sparse_multimap<int, string> mm = {{1, "one"}, {2, "two"}, {2, "deux"}};
    int keySum = 0;
    for (const auto& p: mm) {
        keySum += p.first;
    }
    EXPECT_EQ(keySum, 5);
}

TEST_F(SparseMultimapTest, Reserve) {
    sparse_multimap<int, string> mm;
    mm.reserve(100);
    EXPECT_GE(mm.capacity(), 100);
}
