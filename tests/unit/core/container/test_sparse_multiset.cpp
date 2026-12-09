#include <NeForce/core/container/sparse_multiset.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SparseMultisetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SparseMultisetTest, DefaultConstructor) {
    sparse_multiset<int> ms;
    EXPECT_TRUE(ms.empty());
    EXPECT_EQ(ms.size(), 0);
}

TEST_F(SparseMultisetTest, ConstructorWithCompare) {
    sparse_multiset<int, greater<int>> ms;
    EXPECT_TRUE(ms.empty());
    ms.insert(3);
    ms.insert(1);
    ms.insert(2);
    auto it = ms.begin();
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 1);
}

TEST_F(SparseMultisetTest, InitializerListConstructor) {
    sparse_multiset<int> ms = {1, 2, 2, 3, 3, 3};
    EXPECT_EQ(ms.size(), 6);
}

TEST_F(SparseMultisetTest, InitializerListConstructorWithCompare) {
    sparse_multiset<int, greater<int>> ms = {1, 2, 2, 3};
    EXPECT_EQ(ms.size(), 4);
    auto it = ms.begin();
    EXPECT_EQ(*it, 3);
}

TEST_F(SparseMultisetTest, InitializerListAssignment) {
    sparse_multiset<int> ms;
    ms = {10, 20, 20, 30};
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(SparseMultisetTest, RangeConstructor) {
    vector<int> vec = {5, 2, 8, 2, 1, 9};
    sparse_multiset<int> ms(vec.begin(), vec.end());
    EXPECT_EQ(ms.size(), 6);
    auto it = ms.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseMultisetTest, RangeConstructorWithCompare) {
    vector<int> vec = {1, 2, 2, 3};
    sparse_multiset<int, greater<int>> ms(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(SparseMultisetTest, CopyConstructor) {
    sparse_multiset<int> ms1 = {1, 2, 2, 3};
    sparse_multiset<int> ms2(ms1);
    EXPECT_EQ(ms2.size(), 4);
    EXPECT_EQ(ms2.count(2), 2);
}

TEST_F(SparseMultisetTest, CopyAssignment) {
    sparse_multiset<int> ms1 = {1, 2, 2};
    sparse_multiset<int> ms2 = {4, 5};
    ms2 = ms1;
    EXPECT_EQ(ms2.size(), 3);
    EXPECT_EQ(ms2.count(2), 2);
}

TEST_F(SparseMultisetTest, MoveConstructor) {
    sparse_multiset<int> ms1 = {1, 2, 2, 3};
    sparse_multiset<int> ms2(move(ms1));
    EXPECT_EQ(ms2.size(), 4);
}

TEST_F(SparseMultisetTest, MoveAssignment) {
    sparse_multiset<int> ms1 = {1, 2, 2};
    sparse_multiset<int> ms2 = {4, 5};
    ms2 = move(ms1);
    EXPECT_EQ(ms2.size(), 3);
}

TEST_F(SparseMultisetTest, BeginEnd) {
    sparse_multiset<int> ms = {3, 1, 2, 2};
    auto it = ms.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(it, ms.end());
}

TEST_F(SparseMultisetTest, CbeginCend) {
    sparse_multiset<int> ms = {3, 1, 2};
    auto it = ms.cbegin();
    EXPECT_EQ(*it, 1);
}

TEST_F(SparseMultisetTest, ReverseBeginEnd) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    auto rit = ms.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
    ++rit;
    EXPECT_EQ(*rit, 2);
    ++rit;
    EXPECT_EQ(*rit, 1);
    ++rit;
    EXPECT_EQ(rit, ms.rend());
}

TEST_F(SparseMultisetTest, CrbeginCrend) {
    sparse_multiset<int> ms = {1, 2, 3};
    auto rit = ms.crbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(SparseMultisetTest, Size) {
    sparse_multiset<int> ms;
    EXPECT_EQ(ms.size(), 0);
    ms.insert(1);
    EXPECT_EQ(ms.size(), 1);
    ms.insert(1);
    EXPECT_EQ(ms.size(), 2);
}

TEST_F(SparseMultisetTest, MaxSize) {
    sparse_multiset<int> ms;
    EXPECT_GT(ms.max_size(), 0);
}

TEST_F(SparseMultisetTest, Empty) {
    sparse_multiset<int> ms;
    EXPECT_TRUE(ms.empty());
    ms.insert(1);
    EXPECT_FALSE(ms.empty());
    ms.erase(1);
    EXPECT_TRUE(ms.empty());
}

TEST_F(SparseMultisetTest, KeyComp) {
    sparse_multiset<int> ms;
    auto comp = ms.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
}

TEST_F(SparseMultisetTest, ValueComp) {
    sparse_multiset<int> ms;
    auto comp = ms.value_comp();
    EXPECT_TRUE(comp(1, 2));
}

TEST_F(SparseMultisetTest, InsertValue) {
    sparse_multiset<int> ms;
    auto it = ms.insert(42);
    EXPECT_EQ(*it, 42);
    EXPECT_EQ(ms.size(), 1);
}

TEST_F(SparseMultisetTest, InsertDuplicate) {
    sparse_multiset<int> ms;
    ms.insert(42);
    ms.insert(42);
    ms.insert(42);
    EXPECT_EQ(ms.size(), 3);
    EXPECT_EQ(ms.count(42), 3);
}

TEST_F(SparseMultisetTest, InsertRvalue) {
    sparse_multiset<string> ms;
    string str = "hello";
    ms.insert(move(str));
    EXPECT_EQ(ms.size(), 1);
}

TEST_F(SparseMultisetTest, InsertWithHint) {
    sparse_multiset<int> ms = {1, 2, 3};
    auto it = ms.insert(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(SparseMultisetTest, InsertWithHintRvalue) {
    sparse_multiset<int> ms = {1, 3};
    auto it = ms.insert(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseMultisetTest, InsertRange) {
    sparse_multiset<int> ms;
    vector<int> vec = {5, 2, 8, 2, 1, 9};
    ms.insert(vec.begin(), vec.end());
    EXPECT_EQ(ms.size(), 6);
    EXPECT_EQ(ms.count(2), 2);
}

TEST_F(SparseMultisetTest, Emplace) {
    sparse_multiset<int> ms;
    auto it = ms.emplace(42);
    EXPECT_EQ(*it, 42);
}

TEST_F(SparseMultisetTest, EmplaceDuplicate) {
    sparse_multiset<int> ms;
    ms.emplace(42);
    ms.emplace(42);
    EXPECT_EQ(ms.size(), 2);
}

TEST_F(SparseMultisetTest, EmplaceHint) {
    sparse_multiset<int> ms = {1, 3};
    auto it = ms.emplace_hint(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseMultisetTest, EraseByIterator) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.find(2);
    ms.erase(it);
    EXPECT_EQ(ms.size(), 3);
    EXPECT_EQ(ms.count(2), 1);
}

TEST_F(SparseMultisetTest, EraseByKey) {
    sparse_multiset<int> ms = {1, 2, 2, 3, 3, 3};
    size_t count = ms.erase(2);
    EXPECT_EQ(count, 2);
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count(2), 0);
}

TEST_F(SparseMultisetTest, EraseByNonExistentKey) {
    sparse_multiset<int> ms = {1, 2};
    size_t count = ms.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(SparseMultisetTest, EraseRange) {
    sparse_multiset<int> ms = {1, 2, 2, 2, 3, 3, 4};
    auto range = ms.equal_range(2);
    ms.erase(range.first, range.second);
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count(2), 0);
}

TEST_F(SparseMultisetTest, Clear) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    ms.clear();
    EXPECT_TRUE(ms.empty());
    EXPECT_EQ(ms.size(), 0);
}

TEST_F(SparseMultisetTest, Find) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.find(2);
    EXPECT_NE(it, ms.end());
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseMultisetTest, FindNonExistent) {
    sparse_multiset<int> ms = {1, 2};
    auto it = ms.find(99);
    EXPECT_EQ(it, ms.end());
}

TEST_F(SparseMultisetTest, ConstFind) {
    const sparse_multiset<int> ms = {1, 2, 2};
    auto it = ms.find(2);
    EXPECT_NE(it, ms.end());
}

TEST_F(SparseMultisetTest, Count) {
    sparse_multiset<int> ms = {1, 2, 2, 3, 3, 3};
    EXPECT_EQ(ms.count(1), 1);
    EXPECT_EQ(ms.count(2), 2);
    EXPECT_EQ(ms.count(3), 3);
    EXPECT_EQ(ms.count(99), 0);
}

TEST_F(SparseMultisetTest, LowerBound) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.lower_bound(2);
    EXPECT_EQ(*it, 2);
    it = ms.lower_bound(0);
    EXPECT_EQ(*it, 1);
    it = ms.lower_bound(4);
    EXPECT_EQ(it, ms.end());
}

TEST_F(SparseMultisetTest, ConstLowerBound) {
    const sparse_multiset<int> ms = {1, 2, 3};
    auto it = ms.lower_bound(2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SparseMultisetTest, UpperBound) {
    sparse_multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.upper_bound(2);
    EXPECT_EQ(*it, 3);
    it = ms.upper_bound(3);
    EXPECT_EQ(it, ms.end());
}

TEST_F(SparseMultisetTest, ConstUpperBound) {
    const sparse_multiset<int> ms = {1, 2, 3};
    auto it = ms.upper_bound(2);
    EXPECT_EQ(*it, 3);
}

TEST_F(SparseMultisetTest, EqualRange) {
    sparse_multiset<int> ms = {1, 2, 2, 2, 3};
    auto range = ms.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(*it, 2);
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(SparseMultisetTest, ConstEqualRange) {
    const sparse_multiset<int> ms = {1, 2, 2, 3};
    auto range = ms.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(SparseMultisetTest, EqualRangeNonExistent) {
    sparse_multiset<int> ms = {1, 3, 5};
    auto range = ms.equal_range(2);
    EXPECT_EQ(range.first, range.second);
}

TEST_F(SparseMultisetTest, Swap) {
    sparse_multiset<int> ms1 = {1, 2, 2};
    sparse_multiset<int> ms2 = {3, 4, 5, 6};
    ms1.swap(ms2);
    EXPECT_EQ(ms1.size(), 4);
    EXPECT_EQ(ms2.size(), 3);
}

TEST_F(SparseMultisetTest, EqualTo) {
    sparse_multiset<int> ms1 = {1, 2, 2, 3};
    sparse_multiset<int> ms2 = {1, 2, 2, 3};
    sparse_multiset<int> ms3 = {1, 2, 3};
    EXPECT_TRUE(ms1.equal_to(ms2));
    EXPECT_FALSE(ms1.equal_to(ms3));
}

TEST_F(SparseMultisetTest, LessThan) {
    sparse_multiset<int> ms1 = {1, 2, 3};
    sparse_multiset<int> ms2 = {1, 2, 4};
    EXPECT_TRUE(ms1.less_than(ms2));
}

TEST_F(SparseMultisetTest, EqualityOperator) {
    sparse_multiset<int> ms1 = {1, 2, 2};
    sparse_multiset<int> ms2 = {1, 2, 2};
    sparse_multiset<int> ms3 = {1, 2};
    EXPECT_TRUE(ms1 == ms2);
    EXPECT_FALSE(ms1 == ms3);
}

TEST_F(SparseMultisetTest, InequalityOperator) {
    sparse_multiset<int> ms1 = {1, 2};
    sparse_multiset<int> ms2 = {3, 4};
    EXPECT_TRUE(ms1 != ms2);
}

TEST_F(SparseMultisetTest, LessThanOperator) {
    sparse_multiset<int> ms1 = {1, 2};
    sparse_multiset<int> ms2 = {1, 3};
    EXPECT_TRUE(ms1 < ms2);
}

TEST_F(SparseMultisetTest, GreaterThanOperator) {
    sparse_multiset<int> ms1 = {1, 3};
    sparse_multiset<int> ms2 = {1, 2};
    EXPECT_TRUE(ms1 > ms2);
}

TEST_F(SparseMultisetTest, StringKey) {
    sparse_multiset<string> ms;
    ms.insert("banana");
    ms.insert("apple");
    ms.insert("banana");
    ms.insert("cherry");
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count("banana"), 2);
    auto it = ms.begin();
    EXPECT_EQ(*it, "apple");
}

TEST_F(SparseMultisetTest, LargeInsertWithDuplicates) {
    sparse_multiset<int> ms;
    const int count = 500;
    for (int i = 0; i < count; ++i) {
        ms.insert(i % 10);
    }
    EXPECT_EQ(ms.size(), count);
    EXPECT_EQ(ms.count(0), 50);
    EXPECT_EQ(ms.count(5), 50);
}

TEST_F(SparseMultisetTest, DuplicateOrderPreservation) {
    sparse_multiset<int> ms;
    ms.insert(2);
    ms.insert(1);
    ms.insert(2);
    ms.insert(1);
    ms.insert(2);
    auto range = ms.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(*it, 2);
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(SparseMultisetTest, RangeBasedForLoop) {
    sparse_multiset<int> ms = {1, 2, 2, 3, 3, 3};
    int sum = 0;
    for (auto val: ms) {
        sum += val;
    }
    EXPECT_EQ(sum, 14);
}

TEST_F(SparseMultisetTest, Reserve) {
    sparse_multiset<int> ms;
    ms.reserve(100);
    EXPECT_GE(ms.capacity(), 100);
}
