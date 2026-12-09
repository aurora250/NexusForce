#include <NeForce/core/container/multiset.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class MultisetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(MultisetTest, DefaultConstructor) {
    multiset<int> ms;
    EXPECT_TRUE(ms.empty());
    EXPECT_EQ(ms.size(), 0);
}

TEST_F(MultisetTest, ConstructorWithCompare) {
    multiset<int, greater<int>> ms;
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

TEST_F(MultisetTest, InitializerListConstructor) {
    multiset<int> ms = {1, 2, 2, 3, 3, 3};
    EXPECT_EQ(ms.size(), 6);
}

TEST_F(MultisetTest, InitializerListConstructorWithCompare) {
    multiset<int, greater<int>> ms = {1, 2, 2, 3};
    EXPECT_EQ(ms.size(), 4);
    auto it = ms.begin();
    EXPECT_EQ(*it, 3);
}

TEST_F(MultisetTest, InitializerListAssignment) {
    multiset<int> ms;
    ms = {10, 20, 20, 30};
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(MultisetTest, RangeConstructor) {
    vector<int> vec = {5, 2, 8, 2, 1, 9};
    multiset<int> ms(vec.begin(), vec.end());
    EXPECT_EQ(ms.size(), 6);
    auto it = ms.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST_F(MultisetTest, RangeConstructorWithCompare) {
    vector<int> vec = {1, 2, 2, 3};
    multiset<int, greater<int>> ms(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(MultisetTest, CopyConstructor) {
    multiset<int> ms1 = {1, 2, 2, 3};
    multiset<int> ms2(ms1);
    EXPECT_EQ(ms2.size(), 4);
    EXPECT_EQ(ms2.count(2), 2);
}

TEST_F(MultisetTest, CopyAssignment) {
    multiset<int> ms1 = {1, 2, 2};
    multiset<int> ms2 = {4, 5};
    ms2 = ms1;
    EXPECT_EQ(ms2.size(), 3);
    EXPECT_EQ(ms2.count(2), 2);
}

TEST_F(MultisetTest, MoveConstructor) {
    multiset<int> ms1 = {1, 2, 2, 3};
    multiset<int> ms2(move(ms1));
    EXPECT_EQ(ms2.size(), 4);
}

TEST_F(MultisetTest, MoveAssignment) {
    multiset<int> ms1 = {1, 2, 2};
    multiset<int> ms2 = {4, 5};
    ms2 = move(ms1);
    EXPECT_EQ(ms2.size(), 3);
}

TEST_F(MultisetTest, BeginEnd) {
    multiset<int> ms = {3, 1, 2, 2};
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

TEST_F(MultisetTest, CbeginCend) {
    multiset<int> ms = {3, 1, 2};
    auto it = ms.cbegin();
    EXPECT_EQ(*it, 1);
}

TEST_F(MultisetTest, ReverseBeginEnd) {
    multiset<int> ms = {1, 2, 2, 3};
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

TEST_F(MultisetTest, CrbeginCrend) {
    multiset<int> ms = {1, 2, 3};
    auto rit = ms.crbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(MultisetTest, Size) {
    multiset<int> ms;
    EXPECT_EQ(ms.size(), 0);
    ms.insert(1);
    EXPECT_EQ(ms.size(), 1);
    ms.insert(1);
    EXPECT_EQ(ms.size(), 2);
}

TEST_F(MultisetTest, MaxSize) {
    multiset<int> ms;
    EXPECT_GT(ms.max_size(), 0);
}

TEST_F(MultisetTest, Empty) {
    multiset<int> ms;
    EXPECT_TRUE(ms.empty());
    ms.insert(1);
    EXPECT_FALSE(ms.empty());
    ms.erase(1);
    EXPECT_TRUE(ms.empty());
}

TEST_F(MultisetTest, KeyComp) {
    multiset<int> ms;
    auto comp = ms.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
}

TEST_F(MultisetTest, ValueComp) {
    multiset<int> ms;
    auto comp = ms.value_comp();
    EXPECT_TRUE(comp(1, 2));
}

TEST_F(MultisetTest, InsertValue) {
    multiset<int> ms;
    auto it = ms.insert(42);
    EXPECT_EQ(*it, 42);
    EXPECT_EQ(ms.size(), 1);
}

TEST_F(MultisetTest, InsertDuplicate) {
    multiset<int> ms;
    ms.insert(42);
    ms.insert(42);
    ms.insert(42);
    EXPECT_EQ(ms.size(), 3);
    EXPECT_EQ(ms.count(42), 3);
}

TEST_F(MultisetTest, InsertRvalue) {
    multiset<string> ms;
    string str = "hello";
    ms.insert(move(str));
    EXPECT_EQ(ms.size(), 1);
}

TEST_F(MultisetTest, InsertWithHint) {
    multiset<int> ms = {1, 2, 3};
    auto it = ms.insert(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(ms.size(), 4);
}

TEST_F(MultisetTest, InsertWithHintRvalue) {
    multiset<int> ms = {1, 3};
    auto it = ms.insert(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(MultisetTest, InsertRange) {
    multiset<int> ms;
    vector<int> vec = {5, 2, 8, 2, 1, 9};
    ms.insert(vec.begin(), vec.end());
    EXPECT_EQ(ms.size(), 6);
    EXPECT_EQ(ms.count(2), 2);
}

TEST_F(MultisetTest, Emplace) {
    multiset<int> ms;
    auto it = ms.emplace(42);
    EXPECT_EQ(*it, 42);
}

TEST_F(MultisetTest, EmplaceDuplicate) {
    multiset<int> ms;
    ms.emplace(42);
    ms.emplace(42);
    EXPECT_EQ(ms.size(), 2);
}

TEST_F(MultisetTest, EmplaceHint) {
    multiset<int> ms = {1, 3};
    auto it = ms.emplace_hint(ms.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(MultisetTest, EraseByIterator) {
    multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.find(2);
    ms.erase(it);
    EXPECT_EQ(ms.size(), 3);
    EXPECT_EQ(ms.count(2), 1);
}

TEST_F(MultisetTest, EraseByKey) {
    multiset<int> ms = {1, 2, 2, 3, 3, 3};
    size_t count = ms.erase(2);
    EXPECT_EQ(count, 2);
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count(2), 0);
}

TEST_F(MultisetTest, EraseByNonExistentKey) {
    multiset<int> ms = {1, 2};
    size_t count = ms.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(MultisetTest, EraseRange) {
    multiset<int> ms = {1, 2, 2, 2, 3, 3, 4};
    auto range = ms.equal_range(2);
    ms.erase(range.first, range.second);
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count(2), 0);
}

TEST_F(MultisetTest, Clear) {
    multiset<int> ms = {1, 2, 2, 3};
    ms.clear();
    EXPECT_TRUE(ms.empty());
    EXPECT_EQ(ms.size(), 0);
}

TEST_F(MultisetTest, Find) {
    multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.find(2);
    EXPECT_NE(it, ms.end());
    EXPECT_EQ(*it, 2);
}

TEST_F(MultisetTest, FindNonExistent) {
    multiset<int> ms = {1, 2};
    auto it = ms.find(99);
    EXPECT_EQ(it, ms.end());
}

TEST_F(MultisetTest, ConstFind) {
    const multiset<int> ms = {1, 2, 2};
    auto it = ms.find(2);
    EXPECT_NE(it, ms.end());
}

TEST_F(MultisetTest, Count) {
    multiset<int> ms = {1, 2, 2, 3, 3, 3};
    EXPECT_EQ(ms.count(1), 1);
    EXPECT_EQ(ms.count(2), 2);
    EXPECT_EQ(ms.count(3), 3);
    EXPECT_EQ(ms.count(99), 0);
}

TEST_F(MultisetTest, LowerBound) {
    multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.lower_bound(2);
    EXPECT_EQ(*it, 2);
    it = ms.lower_bound(0);
    EXPECT_EQ(*it, 1);
    it = ms.lower_bound(4);
    EXPECT_EQ(it, ms.end());
}

TEST_F(MultisetTest, ConstLowerBound) {
    const multiset<int> ms = {1, 2, 3};
    auto it = ms.lower_bound(2);
    EXPECT_EQ(*it, 2);
}

TEST_F(MultisetTest, UpperBound) {
    multiset<int> ms = {1, 2, 2, 3};
    auto it = ms.upper_bound(2);
    EXPECT_EQ(*it, 3);
    it = ms.upper_bound(3);
    EXPECT_EQ(it, ms.end());
}

TEST_F(MultisetTest, ConstUpperBound) {
    const multiset<int> ms = {1, 2, 3};
    auto it = ms.upper_bound(2);
    EXPECT_EQ(*it, 3);
}

TEST_F(MultisetTest, EqualRange) {
    multiset<int> ms = {1, 2, 2, 2, 3};
    auto range = ms.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(*it, 2);
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(MultisetTest, ConstEqualRange) {
    const multiset<int> ms = {1, 2, 2, 3};
    auto range = ms.equal_range(2);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(MultisetTest, EqualRangeNonExistent) {
    multiset<int> ms = {1, 3, 5};
    auto range = ms.equal_range(2);
    EXPECT_EQ(range.first, range.second);
}

TEST_F(MultisetTest, Swap) {
    multiset<int> ms1 = {1, 2, 2};
    multiset<int> ms2 = {3, 4, 5, 6};
    ms1.swap(ms2);
    EXPECT_EQ(ms1.size(), 4);
    EXPECT_EQ(ms2.size(), 3);
}

TEST_F(MultisetTest, EqualTo) {
    multiset<int> ms1 = {1, 2, 2, 3};
    multiset<int> ms2 = {1, 2, 2, 3};
    multiset<int> ms3 = {1, 2, 3};
    EXPECT_TRUE(ms1.equal_to(ms2));
    EXPECT_FALSE(ms1.equal_to(ms3));
}

TEST_F(MultisetTest, LessThan) {
    multiset<int> ms1 = {1, 2, 3};
    multiset<int> ms2 = {1, 2, 4};
    EXPECT_TRUE(ms1.less_than(ms2));
}

TEST_F(MultisetTest, EqualityOperator) {
    multiset<int> ms1 = {1, 2, 2};
    multiset<int> ms2 = {1, 2, 2};
    multiset<int> ms3 = {1, 2};
    EXPECT_TRUE(ms1 == ms2);
    EXPECT_FALSE(ms1 == ms3);
}

TEST_F(MultisetTest, InequalityOperator) {
    multiset<int> ms1 = {1, 2};
    multiset<int> ms2 = {3, 4};
    EXPECT_TRUE(ms1 != ms2);
}

TEST_F(MultisetTest, LessThanOperator) {
    multiset<int> ms1 = {1, 2};
    multiset<int> ms2 = {1, 3};
    EXPECT_TRUE(ms1 < ms2);
}

TEST_F(MultisetTest, GreaterThanOperator) {
    multiset<int> ms1 = {1, 3};
    multiset<int> ms2 = {1, 2};
    EXPECT_TRUE(ms1 > ms2);
}

TEST_F(MultisetTest, StringKey) {
    multiset<string> ms;
    ms.insert("banana");
    ms.insert("apple");
    ms.insert("banana");
    ms.insert("cherry");
    EXPECT_EQ(ms.size(), 4);
    EXPECT_EQ(ms.count("banana"), 2);
    auto it = ms.begin();
    EXPECT_EQ(*it, "apple");
}

TEST_F(MultisetTest, LargeInsertWithDuplicates) {
    multiset<int> ms;
    const int count = 500;
    for (int i = 0; i < count; ++i) {
        ms.insert(i % 10);
    }
    EXPECT_EQ(ms.size(), count);
    EXPECT_EQ(ms.count(0), 50);
    EXPECT_EQ(ms.count(5), 50);
}

TEST_F(MultisetTest, DuplicateOrderPreservation) {
    multiset<int> ms;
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

TEST_F(MultisetTest, RangeBasedForLoop) {
    multiset<int> ms = {1, 2, 2, 3, 3, 3};
    int sum = 0;
    for (auto val: ms) {
        sum += val;
    }
    EXPECT_EQ(sum, 14);
}
