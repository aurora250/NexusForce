#include <NeForce/core/container/set.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SetTest, DefaultConstructor) {
    set<int> s;
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(SetTest, ConstructorWithCompare) {
    set<int, greater<int>> s;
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

TEST_F(SetTest, InitializerListConstructor) {
    set<int> s = {1, 2, 3, 4, 5};
    EXPECT_EQ(s.size(), 5);
    EXPECT_NE(s.find(1), s.end());
    EXPECT_NE(s.find(5), s.end());
}

TEST_F(SetTest, InitializerListConstructorWithCompare) {
    set<int, greater<int>> s = {1, 2, 3};
    EXPECT_EQ(s.size(), 3);
    auto it = s.begin();
    EXPECT_EQ(*it, 3);
}

TEST_F(SetTest, InitializerListAssignment) {
    set<int> s;
    s = {10, 20, 30};
    EXPECT_EQ(s.size(), 3);
    EXPECT_NE(s.find(10), s.end());
}

TEST_F(SetTest, RangeConstructor) {
    vector<int> vec = {5, 2, 8, 1, 9};
    set<int> s(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 5);
    vector<int> expected = {1, 2, 5, 8, 9};
    auto it = expected.begin();
    for (auto val: s) {
        EXPECT_EQ(val, *it);
        ++it;
    }
}

TEST_F(SetTest, RangeConstructorWithCompare) {
    vector<int> vec = {1, 2, 3};
    set<int, greater<int>> s(vec.begin(), vec.end(), greater<int>());
    EXPECT_EQ(s.size(), 3);
}

TEST_F(SetTest, CopyConstructor) {
    set<int> s1 = {1, 2, 3};
    set<int> s2(s1);
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(1), s2.end());
}

TEST_F(SetTest, CopyAssignment) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {4, 5};
    s2 = s1;
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(1), s2.end());
}

TEST_F(SetTest, MoveConstructor) {
    set<int> s1 = {1, 2, 3};
    set<int> s2(move(s1));
    EXPECT_EQ(s2.size(), 3);
    EXPECT_NE(s2.find(2), s2.end());
}

TEST_F(SetTest, MoveAssignment) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {4, 5};
    s2 = move(s1);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(SetTest, BeginEnd) {
    set<int> s = {3, 1, 2};
    auto it = s.begin();
    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(it, s.end());
}

TEST_F(SetTest, CbeginCend) {
    set<int> s = {3, 1, 2};
    auto it = s.cbegin();
    EXPECT_EQ(*it, 1);
}

TEST_F(SetTest, ReverseBeginEnd) {
    set<int> s = {1, 2, 3};
    auto rit = s.rbegin();
    EXPECT_EQ(*rit, 3);
    ++rit;
    EXPECT_EQ(*rit, 2);
    ++rit;
    EXPECT_EQ(*rit, 1);
    ++rit;
    EXPECT_EQ(rit, s.rend());
}

TEST_F(SetTest, CrbeginCrend) {
    set<int> s = {1, 2, 3};
    auto rit = s.crbegin();
    EXPECT_EQ(*rit, 3);
}

TEST_F(SetTest, Size) {
    set<int> s;
    EXPECT_EQ(s.size(), 0);
    s.insert(1);
    EXPECT_EQ(s.size(), 1);
    s.insert(2);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(SetTest, MaxSize) {
    set<int> s;
    EXPECT_GT(s.max_size(), 0);
}

TEST_F(SetTest, Empty) {
    set<int> s;
    EXPECT_TRUE(s.empty());
    s.insert(1);
    EXPECT_FALSE(s.empty());
    s.erase(1);
    EXPECT_TRUE(s.empty());
}

TEST_F(SetTest, KeyComp) {
    set<int> s;
    auto comp = s.key_comp();
    EXPECT_TRUE(comp(1, 2));
    EXPECT_FALSE(comp(2, 1));
}

TEST_F(SetTest, ValueComp) {
    set<int> s;
    auto comp = s.value_comp();
    EXPECT_TRUE(comp(1, 2));
}

TEST_F(SetTest, InsertValue) {
    set<int> s;
    auto result = s.insert(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(SetTest, InsertDuplicate) {
    set<int> s;
    s.insert(42);
    auto result = s.insert(42);
    EXPECT_FALSE(result.second);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SetTest, InsertRvalue) {
    set<string> s;
    string str = "hello";
    s.insert(move(str));
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SetTest, InsertWithHint) {
    set<int> s = {1, 3, 5};
    auto it = s.insert(s.begin(), 2);
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(s.size(), 4);
}

TEST_F(SetTest, InsertWithHintRvalue) {
    set<int> s = {1, 3};
    auto it = s.insert(s.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SetTest, InsertRange) {
    set<int> s;
    vector<int> vec = {5, 2, 8, 1, 9};
    s.insert(vec.begin(), vec.end());
    EXPECT_EQ(s.size(), 5);
}

TEST_F(SetTest, Emplace) {
    set<int> s;
    auto result = s.emplace(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(SetTest, EmplaceDuplicate) {
    set<int> s;
    s.emplace(42);
    auto result = s.emplace(42);
    EXPECT_FALSE(result.second);
}

TEST_F(SetTest, EmplaceHint) {
    set<int> s = {1, 3, 5};
    auto it = s.emplace_hint(s.begin(), 2);
    EXPECT_EQ(*it, 2);
}

TEST_F(SetTest, EraseByIterator) {
    set<int> s = {1, 2, 3};
    auto it = s.find(2);
    s.erase(it);
    EXPECT_EQ(s.size(), 2);
    EXPECT_EQ(s.find(2), s.end());
}

TEST_F(SetTest, EraseByKey) {
    set<int> s = {1, 2, 3};
    size_t count = s.erase(2);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(s.size(), 2);
}

TEST_F(SetTest, EraseByNonExistentKey) {
    set<int> s = {1, 2};
    size_t count = s.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(SetTest, EraseRange) {
    set<int> s = {1, 2, 3, 4, 5};
    auto first = s.find(2);
    auto last = s.find(4);
    s.erase(first, last);
    EXPECT_EQ(s.size(), 3);
    EXPECT_NE(s.find(1), s.end());
    EXPECT_NE(s.find(4), s.end());
    EXPECT_NE(s.find(5), s.end());
}

TEST_F(SetTest, Clear) {
    set<int> s = {1, 2, 3};
    s.clear();
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.size(), 0);
}

TEST_F(SetTest, Find) {
    set<int> s = {1, 2, 3};
    auto it = s.find(2);
    EXPECT_NE(it, s.end());
    EXPECT_EQ(*it, 2);
}

TEST_F(SetTest, FindNonExistent) {
    set<int> s = {1, 2};
    auto it = s.find(99);
    EXPECT_EQ(it, s.end());
}

TEST_F(SetTest, ConstFind) {
    const set<int> s = {1, 2, 3};
    auto it = s.find(1);
    EXPECT_NE(it, s.end());
}

TEST_F(SetTest, Count) {
    set<int> s = {1, 2, 3};
    EXPECT_EQ(s.count(2), 1);
    EXPECT_EQ(s.count(99), 0);
}

TEST_F(SetTest, LowerBound) {
    set<int> s = {1, 3, 5, 7};
    auto it = s.lower_bound(3);
    EXPECT_EQ(*it, 3);
    it = s.lower_bound(4);
    EXPECT_EQ(*it, 5);
    it = s.lower_bound(8);
    EXPECT_EQ(it, s.end());
}

TEST_F(SetTest, ConstLowerBound) {
    const set<int> s = {1, 3, 5};
    auto it = s.lower_bound(2);
    EXPECT_EQ(*it, 3);
}

TEST_F(SetTest, UpperBound) {
    set<int> s = {1, 3, 5, 7};
    auto it = s.upper_bound(3);
    EXPECT_EQ(*it, 5);
    it = s.upper_bound(7);
    EXPECT_EQ(it, s.end());
}

TEST_F(SetTest, ConstUpperBound) {
    const set<int> s = {1, 3, 5};
    auto it = s.upper_bound(1);
    EXPECT_EQ(*it, 3);
}

TEST_F(SetTest, EqualRange) {
    set<int> s = {1, 3, 5, 7};
    auto range = s.equal_range(3);
    EXPECT_EQ(*range.first, 3);
    EXPECT_EQ(*range.second, 5);
}

TEST_F(SetTest, ConstEqualRange) {
    const set<int> s = {1, 3, 5};
    auto range = s.equal_range(1);
    EXPECT_EQ(*range.first, 1);
}

TEST_F(SetTest, Swap) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {4, 5, 6, 7};
    s1.swap(s2);
    EXPECT_EQ(s1.size(), 4);
    EXPECT_EQ(s2.size(), 3);
}

TEST_F(SetTest, ReinsertAfterEraseKeepsNodeSlabConsistent) {
    set<int> s;
    for (int round = 0; round < 4; ++round) {
        for (int i = 0; i < 512; ++i) {
            s.insert(i);
        }
        EXPECT_EQ(s.size(), 512);
        for (int i = 0; i < 512; i += 2) {
            EXPECT_EQ(s.erase(i), 1);
        }
        EXPECT_EQ(s.size(), 256);
        for (int i = 0; i < 512; i += 2) {
            s.insert(i);
        }
        EXPECT_EQ(s.size(), 512);
        for (int i = 0; i < 512; ++i) {
            EXPECT_EQ(s.count(i), 1);
        }
        s.clear();
        EXPECT_TRUE(s.empty());
    }
}

TEST_F(SetTest, CopyAndMoveCarryNodeSlabCorrectly) {
    set<int> s;
    for (int i = 0; i < 256; ++i) {
        s.insert(i);
    }
    for (int i = 0; i < 256; i += 3) {
        s.erase(i);
    }

    set<int> copy(s);
    EXPECT_EQ(copy.size(), s.size());
    for (int i = 0; i < 256; ++i) {
        EXPECT_EQ(copy.count(i), s.count(i));
    }

    set<int> moved(_NEFORCE move(s));
    EXPECT_EQ(moved.size(), copy.size());
    for (int i = 0; i < 256; ++i) {
        EXPECT_EQ(moved.count(i), copy.count(i));
    }

    set<int> assigned;
    assigned = copy;
    EXPECT_EQ(assigned.size(), copy.size());

    set<int> move_assigned;
    move_assigned = _NEFORCE move(copy);
    EXPECT_EQ(move_assigned.size(), assigned.size());
}

TEST_F(SetTest, SwapWithPartialTreesKeepsAllElements) {
    set<int> s1;
    set<int> s2;
    for (int i = 0; i < 200; ++i) {
        s1.insert(i);
        s2.insert(1000 + i);
    }
    for (int i = 0; i < 200; i += 2) {
        s1.erase(i);
    }

    s1.swap(s2);

    EXPECT_EQ(s1.size(), 200);
    EXPECT_EQ(s2.size(), 100);
    for (int i = 0; i < 200; ++i) {
        EXPECT_EQ(s1.count(1000 + i), 1);
    }
    for (int i = 1; i < 200; i += 2) {
        EXPECT_EQ(s2.count(i), 1);
    }

    s1.clear();
    EXPECT_TRUE(s1.empty());
    EXPECT_EQ(s2.size(), 100);
}

TEST_F(SetTest, EqualTo) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {1, 2, 3};
    set<int> s3 = {1, 2, 4};
    EXPECT_TRUE(s1.equal_to(s2));
    EXPECT_FALSE(s1.equal_to(s3));
}

TEST_F(SetTest, LessThan) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {1, 2, 4};
    EXPECT_TRUE(s1.less_than(s2));
}

TEST_F(SetTest, EqualityOperator) {
    set<int> s1 = {1, 2, 3};
    set<int> s2 = {1, 2, 3};
    set<int> s3 = {1, 2};
    EXPECT_TRUE(s1 == s2);
    EXPECT_FALSE(s1 == s3);
}

TEST_F(SetTest, InequalityOperator) {
    set<int> s1 = {1, 2};
    set<int> s2 = {3, 4};
    EXPECT_TRUE(s1 != s2);
}

TEST_F(SetTest, LessThanOperator) {
    set<int> s1 = {1, 2};
    set<int> s2 = {1, 3};
    EXPECT_TRUE(s1 < s2);
}

TEST_F(SetTest, GreaterThanOperator) {
    set<int> s1 = {1, 3};
    set<int> s2 = {1, 2};
    EXPECT_TRUE(s1 > s2);
}

TEST_F(SetTest, StringKey) {
    set<string> s;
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

TEST_F(SetTest, LargeInsert) {
    set<int> s;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        s.insert(i * 2);
    }
    EXPECT_EQ(s.size(), count);
    EXPECT_EQ(*s.begin(), 0);
    EXPECT_EQ(*s.rbegin(), (count - 1) * 2);
}

TEST_F(SetTest, DuplicateValuesIgnored) {
    set<int> s;
    s.insert(1);
    s.insert(1);
    s.insert(1);
    EXPECT_EQ(s.size(), 1);
}

TEST_F(SetTest, RangeBasedForLoop) {
    set<int> s = {1, 2, 3, 4, 5};
    int sum = 0;
    for (auto val: s) {
        sum += val;
    }
    EXPECT_EQ(sum, 15);
}

TEST_F(SetTest, SelfMoveAssignmentKeepsElements) {
    set<int> values = {1, 2, 3};
    set<int>& alias = values;
    values = move(alias);
    EXPECT_EQ(values.size(), 3u);
    EXPECT_EQ(values.count(2), 1u);
}
