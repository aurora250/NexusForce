#include <NeForce/core/container/unordered_set.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UnorderedSetTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(UnorderedSetTest, DefaultConstructor) {
    unordered_set<int> us;
    EXPECT_TRUE(us.empty());
    EXPECT_EQ(us.size(), 0);
    EXPECT_GT(us.buckets_size(), 0);
}

TEST_F(UnorderedSetTest, ConstructorWithBucketCount) {
    unordered_set<int> us(50);
    EXPECT_GE(us.buckets_size(), 50);
}

TEST_F(UnorderedSetTest, ConstructorWithBucketCountAndHash) {
    hash<int> hf;
    unordered_set<int> us(30, hf);
    EXPECT_GE(us.buckets_size(), 30);
}

TEST_F(UnorderedSetTest, ConstructorWithBucketCountHashAndEqual) {
    hash<int> hf;
    equal_to<int> eql;
    unordered_set<int> us(20, hf, eql);
    EXPECT_GE(us.buckets_size(), 20);
}

TEST_F(UnorderedSetTest, InitializerListConstructor) {
    unordered_set<int> us = {1, 2, 3, 4, 5};
    EXPECT_EQ(us.size(), 5);
    EXPECT_EQ(us.count(1), 1);
    EXPECT_EQ(us.count(3), 1);
    EXPECT_EQ(us.count(5), 1);
}

TEST_F(UnorderedSetTest, RangeConstructor) {
    vector<int> vec = {10, 20, 30, 40, 50};
    unordered_set<int> us(vec.begin(), vec.end());
    EXPECT_EQ(us.size(), 5);
}

TEST_F(UnorderedSetTest, RangeConstructorWithBucketCount) {
    vector<int> vec = {1, 2, 3};
    unordered_set<int> us(vec.begin(), vec.end(), 50);
    EXPECT_EQ(us.size(), 3);
}

TEST_F(UnorderedSetTest, RangeConstructorWithBucketCountAndHash) {
    vector<int> vec = {1, 2};
    hash<int> hf;
    unordered_set<int> us(vec.begin(), vec.end(), 30, hf);
    EXPECT_EQ(us.size(), 2);
}

TEST_F(UnorderedSetTest, CopyConstructor) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2(us1);
    EXPECT_EQ(us2.size(), 3);
    EXPECT_EQ(us2.count(1), 1);
}

TEST_F(UnorderedSetTest, CopyAssignment) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2;
    us2 = us1;
    EXPECT_EQ(us2.size(), 3);
}

TEST_F(UnorderedSetTest, MoveConstructor) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2(move(us1));
    EXPECT_EQ(us2.size(), 3);
}

TEST_F(UnorderedSetTest, MoveAssignment) {
    unordered_set<int> us1 = {1, 2};
    unordered_set<int> us2;
    us2 = move(us1);
    EXPECT_EQ(us2.size(), 2);
}

TEST_F(UnorderedSetTest, BeginEnd) {
    unordered_set<int> us = {1, 2, 3};
    int count = 0;
    for (auto it = us.begin(); it != us.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(UnorderedSetTest, ConstBeginEnd) {
    const unordered_set<int> us = {1, 2};
    int count = 0;
    for (auto it = us.begin(); it != us.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(UnorderedSetTest, CbeginCend) {
    unordered_set<int> us = {1, 2, 3};
    int count = 0;
    for (auto it = us.cbegin(); it != us.cend(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(UnorderedSetTest, Size) {
    unordered_set<int> us;
    EXPECT_EQ(us.size(), 0);
    us.insert(1);
    EXPECT_EQ(us.size(), 1);
    us.insert(2);
    EXPECT_EQ(us.size(), 2);
}

TEST_F(UnorderedSetTest, MaxSize) {
    unordered_set<int> us;
    EXPECT_GT(us.max_size(), 0);
}

TEST_F(UnorderedSetTest, Empty) {
    unordered_set<int> us;
    EXPECT_TRUE(us.empty());
    us.insert(1);
    EXPECT_FALSE(us.empty());
    us.erase(1);
    EXPECT_TRUE(us.empty());
}

TEST_F(UnorderedSetTest, Count) {
    unordered_set<int> us = {1, 2, 3};
    EXPECT_EQ(us.count(1), 1);
    EXPECT_EQ(us.count(2), 1);
    EXPECT_EQ(us.count(99), 0);
}

TEST_F(UnorderedSetTest, BucketsSize) {
    unordered_set<int> us(100);
    EXPECT_GE(us.buckets_size(), 100);
}

TEST_F(UnorderedSetTest, MaxBucketCount) {
    unordered_set<int> us;
    EXPECT_GT(us.max_bucket_count(), 0);
}

TEST_F(UnorderedSetTest, BucketSize) {
    unordered_set<int> us;
    us.insert(1);
    us.insert(2);
    size_t bucket = us.buckets_size() - 1;
    EXPECT_GE(us.bucket_size(bucket), 0);
}

TEST_F(UnorderedSetTest, HashFunct) {
    unordered_set<int> us;
    auto hf = us.hash_function();
    EXPECT_EQ(hf(42), hash<int>()(42));
}

TEST_F(UnorderedSetTest, KeyEq) {
    unordered_set<int> us;
    auto eql = us.key_eq();
    EXPECT_TRUE(eql(1, 1));
    EXPECT_FALSE(eql(1, 2));
}

TEST_F(UnorderedSetTest, LoadFactor) {
    unordered_set<int> us;
    EXPECT_GE(us.load_factor(), 0.0f);
}

TEST_F(UnorderedSetTest, MaxLoadFactor) {
    unordered_set<int> us;
    float mlf = us.max_load_factor();
    EXPECT_GT(mlf, 0.0f);
    us.max_load_factor(2.0f);
    EXPECT_FLOAT_EQ(us.max_load_factor(), 2.0f);
}

TEST_F(UnorderedSetTest, Rehash) {
    unordered_set<int> us(10);
    us.rehash(200);
    EXPECT_GE(us.buckets_size(), 200);
}

TEST_F(UnorderedSetTest, Reserve) {
    unordered_set<int> us;
    us.reserve(100);
    EXPECT_GE(us.buckets_size(), 100);
}

TEST_F(UnorderedSetTest, InsertValue) {
    unordered_set<int> us;
    auto result = us.insert(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(UnorderedSetTest, InsertDuplicate) {
    unordered_set<int> us;
    us.insert(42);
    auto result = us.insert(42);
    EXPECT_FALSE(result.second);
    EXPECT_EQ(us.size(), 1);
}

TEST_F(UnorderedSetTest, InsertRvalue) {
    unordered_set<string> us;
    string s = "hello";
    us.insert(move(s));
    EXPECT_EQ(us.size(), 1);
}

TEST_F(UnorderedSetTest, InsertRange) {
    unordered_set<int> us;
    vector<int> vec = {1, 2, 3, 4, 5};
    us.insert(vec.begin(), vec.end());
    EXPECT_EQ(us.size(), 5);
}

TEST_F(UnorderedSetTest, Emplace) {
    unordered_set<int> us;
    auto result = us.emplace(42);
    EXPECT_TRUE(result.second);
    EXPECT_EQ(*result.first, 42);
}

TEST_F(UnorderedSetTest, EmplaceDuplicate) {
    unordered_set<int> us;
    us.emplace(42);
    auto result = us.emplace(42);
    EXPECT_FALSE(result.second);
    EXPECT_EQ(us.size(), 1);
}

TEST_F(UnorderedSetTest, EraseByKey) {
    unordered_set<int> us = {1, 2, 3};
    size_t count = us.erase(2);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(us.size(), 2);
    EXPECT_EQ(us.count(2), 0);
}

TEST_F(UnorderedSetTest, EraseByKeyNonExistent) {
    unordered_set<int> us = {1, 2};
    size_t count = us.erase(99);
    EXPECT_EQ(count, 0);
}

TEST_F(UnorderedSetTest, EraseByIterator) {
    unordered_set<int> us = {1, 2, 3};
    auto it = us.find(1);
    us.erase(it);
    EXPECT_EQ(us.size(), 2);
}

TEST_F(UnorderedSetTest, EraseRange) {
    unordered_set<int> us = {1, 2, 3, 4, 5};
    auto first = us.find(2);
    auto last = us.find(4);
    us.erase(first, last);
    EXPECT_LE(us.size(), 4);
}

TEST_F(UnorderedSetTest, Clear) {
    unordered_set<int> us = {1, 2, 3};
    us.clear();
    EXPECT_TRUE(us.empty());
    EXPECT_EQ(us.size(), 0);
}

TEST_F(UnorderedSetTest, Find) {
    unordered_set<int> us = {1, 2, 3};
    auto it = us.find(2);
    EXPECT_NE(it, us.end());
    EXPECT_EQ(*it, 2);
}

TEST_F(UnorderedSetTest, FindNonExistent) {
    unordered_set<int> us = {1, 2};
    auto it = us.find(99);
    EXPECT_EQ(it, us.end());
}

TEST_F(UnorderedSetTest, ConstFind) {
    const unordered_set<int> us = {1, 2, 3};
    auto it = us.find(1);
    EXPECT_NE(it, us.end());
}

TEST_F(UnorderedSetTest, EqualRange) {
    unordered_set<int> us = {1, 2, 3};
    auto range = us.equal_range(2);
    EXPECT_NE(range.first, us.end());
    EXPECT_EQ(*range.first, 2);
}

TEST_F(UnorderedSetTest, ConstEqualRange) {
    const unordered_set<int> us = {1, 2};
    auto range = us.equal_range(1);
    EXPECT_NE(range.first, us.end());
}

TEST_F(UnorderedSetTest, Swap) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2 = {4, 5};
    us1.swap(us2);
    EXPECT_EQ(us1.size(), 2);
    EXPECT_EQ(us2.size(), 3);
}

TEST_F(UnorderedSetTest, EqualTo) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2 = {3, 2, 1};
    EXPECT_TRUE(us1.equal_to(us2));
}

TEST_F(UnorderedSetTest, NotEqualTo) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2 = {1, 2, 4};
    EXPECT_FALSE(us1.equal_to(us2));
}

TEST_F(UnorderedSetTest, LessThan) {
    unordered_set<int> us1 = {1, 2};
    unordered_set<int> us2 = {1, 2, 3};
    EXPECT_TRUE(us1.less_than(us2));
}

TEST_F(UnorderedSetTest, EqualityOperator) {
    unordered_set<int> us1 = {1, 2, 3};
    unordered_set<int> us2 = {2, 3, 1};
    EXPECT_TRUE(us1 == us2);
}

TEST_F(UnorderedSetTest, InequalityOperator) {
    unordered_set<int> us1 = {1, 2};
    unordered_set<int> us2 = {3, 4};
    EXPECT_TRUE(us1 != us2);
}

TEST_F(UnorderedSetTest, StringKey) {
    unordered_set<string> us;
    us.insert("hello");
    us.insert("world");
    us.insert("foo");
    EXPECT_EQ(us.size(), 3);
    EXPECT_EQ(us.count("hello"), 1);
    EXPECT_EQ(us.count("world"), 1);
    EXPECT_EQ(us.count("foo"), 1);
    EXPECT_EQ(us.count("bar"), 0);
}

TEST_F(UnorderedSetTest, LargeInsert) {
    unordered_set<int> us;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        us.insert(i);
    }
    EXPECT_EQ(us.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_NE(us.find(i), us.end());
    }
}

TEST_F(UnorderedSetTest, DuplicateValuesIgnored) {
    unordered_set<int> us;
    us.insert(1);
    us.insert(1);
    us.insert(1);
    EXPECT_EQ(us.size(), 1);
}

TEST_F(UnorderedSetTest, IteratorReadOnly) {
    unordered_set<int> us = {10, 20, 30};
    auto it = us.begin();
    const int& val = *it;
    EXPECT_TRUE(val == 10 || val == 20 || val == 30);
}
