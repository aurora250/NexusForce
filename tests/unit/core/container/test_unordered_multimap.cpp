#include <NeForce/core/container/unordered_multimap.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UnorderedMultimapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(UnorderedMultimapTest, DefaultConstructor) {
    unordered_multimap<int, string> umm;
    EXPECT_TRUE(umm.empty());
    EXPECT_EQ(umm.size(), 0);
}

TEST_F(UnorderedMultimapTest, ConstructorWithBucketCount) {
    unordered_multimap<int, string> umm(50);
    EXPECT_GE(umm.buckets_size(), 50);
}

TEST_F(UnorderedMultimapTest, ConstructorWithBucketCountAndHash) {
    hash<int> hf;
    unordered_multimap<int, string> umm(30, hf);
    EXPECT_GE(umm.buckets_size(), 30);
}

TEST_F(UnorderedMultimapTest, ConstructorWithBucketCountHashAndEqual) {
    hash<int> hf;
    equal_to<int> eql;
    unordered_multimap<int, string> umm(20, hf, eql);
    EXPECT_GE(umm.buckets_size(), 20);
}

TEST_F(UnorderedMultimapTest, InitializerListConstructor) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}, {2, "deux"}};
    EXPECT_EQ(umm.size(), 3);
}

TEST_F(UnorderedMultimapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {2, "deux"}};
    unordered_multimap<int, string> umm(vec.begin(), vec.end());
    EXPECT_EQ(umm.size(), 3);
}

TEST_F(UnorderedMultimapTest, RangeConstructorWithBucketCount) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    unordered_multimap<int, string> umm(vec.begin(), vec.end(), 50);
    EXPECT_EQ(umm.size(), 2);
}

TEST_F(UnorderedMultimapTest, RangeConstructorWithBucketCountAndHash) {
    vector<pair<int, string>> vec = {{1, "one"}};
    hash<int> hf;
    unordered_multimap<int, string> umm(vec.begin(), vec.end(), 30, hf);
    EXPECT_EQ(umm.size(), 1);
}

TEST_F(UnorderedMultimapTest, CopyConstructor) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    unordered_multimap<int, string> umm2(umm1);
    EXPECT_EQ(umm2.size(), 3);
}

TEST_F(UnorderedMultimapTest, CopyAssignment) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}};
    unordered_multimap<int, string> umm2;
    umm2 = umm1;
    EXPECT_EQ(umm2.size(), 2);
}

TEST_F(UnorderedMultimapTest, MoveConstructor) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}};
    unordered_multimap<int, string> umm2(move(umm1));
    EXPECT_EQ(umm2.size(), 2);
}

TEST_F(UnorderedMultimapTest, MoveAssignment) {
    unordered_multimap<int, string> umm1 = {{1, "one"}};
    unordered_multimap<int, string> umm2;
    umm2 = move(umm1);
    EXPECT_EQ(umm2.size(), 1);
}

TEST_F(UnorderedMultimapTest, BeginEnd) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}, {3, "three"}};
    int count = 0;
    for (auto it = umm.begin(); it != umm.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(UnorderedMultimapTest, ConstBeginEnd) {
    const unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}};
    int count = 0;
    for (auto it = umm.begin(); it != umm.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(UnorderedMultimapTest, CbeginCend) {
    unordered_multimap<int, string> umm = {{1, "one"}};
    auto it = umm.cbegin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(UnorderedMultimapTest, Size) {
    unordered_multimap<int, int> umm;
    EXPECT_EQ(umm.size(), 0);
    umm.insert({1, 10});
    EXPECT_EQ(umm.size(), 1);
}

TEST_F(UnorderedMultimapTest, MaxSize) {
    unordered_multimap<int, int> umm;
    EXPECT_GT(umm.max_size(), 0);
}

TEST_F(UnorderedMultimapTest, Empty) {
    unordered_multimap<int, int> umm;
    EXPECT_TRUE(umm.empty());
    umm.insert({1, 10});
    EXPECT_FALSE(umm.empty());
}

TEST_F(UnorderedMultimapTest, Count) {
    unordered_multimap<int, string> umm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    EXPECT_EQ(umm.count(1), 2);
    EXPECT_EQ(umm.count(2), 1);
    EXPECT_EQ(umm.count(99), 0);
}

TEST_F(UnorderedMultimapTest, BucketsSize) {
    unordered_multimap<int, int> umm(100);
    EXPECT_GE(umm.buckets_size(), 100);
}

TEST_F(UnorderedMultimapTest, BucketsMaxCount) {
    unordered_multimap<int, int> umm;
    EXPECT_GT(umm.buckets_max_size(), 0);
}

TEST_F(UnorderedMultimapTest, BucketSize) {
    unordered_multimap<int, int> umm;
    umm.insert({1, 10});
    umm.insert({2, 20});
    EXPECT_GE(umm.bucket_size(umm.buckets_size() - 1), 0);
}

TEST_F(UnorderedMultimapTest, HashFunc) {
    unordered_multimap<int, string> umm;
    auto hf = umm.hash_function();
    EXPECT_EQ(hf(42), hash<int>()(42));
}

TEST_F(UnorderedMultimapTest, KeyEql) {
    unordered_multimap<int, string> umm;
    auto eql = umm.key_eql();
    EXPECT_TRUE(eql(1, 1));
    EXPECT_FALSE(eql(1, 2));
}

TEST_F(UnorderedMultimapTest, LoadFactor) {
    unordered_multimap<int, int> umm;
    EXPECT_GE(umm.load_factor(), 0.0f);
}

TEST_F(UnorderedMultimapTest, MaxLoadFactor) {
    unordered_multimap<int, int> umm;
    float mlf = umm.max_load_factor();
    EXPECT_GT(mlf, 0.0f);
    umm.max_load_factor(2.0f);
    EXPECT_FLOAT_EQ(umm.max_load_factor(), 2.0f);
}

TEST_F(UnorderedMultimapTest, Rehash) {
    unordered_multimap<int, int> umm(10);
    umm.rehash(200);
    EXPECT_GE(umm.buckets_size(), 200);
}

TEST_F(UnorderedMultimapTest, Reserve) {
    unordered_multimap<int, int> umm;
    umm.reserve(100);
    EXPECT_GE(umm.buckets_size(), 100);
}

TEST_F(UnorderedMultimapTest, InsertValue) {
    unordered_multimap<int, string> umm;
    auto it = umm.insert({1, "one"});
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
}

TEST_F(UnorderedMultimapTest, InsertDuplicateKeys) {
    unordered_multimap<int, string> umm;
    umm.insert({1, "one"});
    umm.insert({1, "uno"});
    umm.insert({1, "eins"});
    EXPECT_EQ(umm.size(), 3);
    EXPECT_EQ(umm.count(1), 3);
}

TEST_F(UnorderedMultimapTest, InsertRvalue) {
    unordered_multimap<int, string> umm;
    pair<int, string> p(1, "one");
    umm.insert(move(p));
    EXPECT_EQ(umm.size(), 1);
}

TEST_F(UnorderedMultimapTest, InsertRange) {
    unordered_multimap<int, string> umm;
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {2, "deux"}};
    umm.insert(vec.begin(), vec.end());
    EXPECT_EQ(umm.size(), 3);
    EXPECT_EQ(umm.count(2), 2);
}

TEST_F(UnorderedMultimapTest, Emplace) {
    unordered_multimap<int, string> umm;
    auto it = umm.emplace(1, "one");
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
}

TEST_F(UnorderedMultimapTest, EmplaceDuplicate) {
    unordered_multimap<int, string> umm;
    umm.emplace(1, "one");
    auto it = umm.emplace(1, "uno");
    EXPECT_EQ(umm.size(), 2);
    EXPECT_EQ(it->second, "uno");
}

TEST_F(UnorderedMultimapTest, EraseByKey) {
    unordered_multimap<int, string> umm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    size_t count = umm.erase(1);
    EXPECT_EQ(count, 2);
    EXPECT_EQ(umm.size(), 1);
    EXPECT_EQ(umm.count(1), 0);
}

TEST_F(UnorderedMultimapTest, EraseByIterator) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}};
    auto it = umm.find(1);
    auto next = umm.erase(it);
    EXPECT_EQ(umm.size(), 1);
}

TEST_F(UnorderedMultimapTest, EraseRange) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}, {3, "three"}};
    auto first = umm.find(1);
    auto last = umm.find(3);
    umm.erase(first, last);
    EXPECT_LE(umm.size(), 2);
}

TEST_F(UnorderedMultimapTest, EraseByConstIterator) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}};
    const auto cit = umm.cbegin();
    umm.erase(cit);
    EXPECT_EQ(umm.size(), 1);
}

TEST_F(UnorderedMultimapTest, Clear) {
    unordered_multimap<int, int> umm = {{1, 10}, {2, 20}, {2, 30}};
    umm.clear();
    EXPECT_TRUE(umm.empty());
}

TEST_F(UnorderedMultimapTest, Find) {
    unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}, {2, "deux"}};
    auto it = umm.find(2);
    EXPECT_NE(it, umm.end());
    EXPECT_EQ(it->first, 2);
}

TEST_F(UnorderedMultimapTest, FindNonExistent) {
    unordered_multimap<int, string> umm = {{1, "one"}};
    auto it = umm.find(99);
    EXPECT_EQ(it, umm.end());
}

TEST_F(UnorderedMultimapTest, ConstFind) {
    const unordered_multimap<int, string> umm = {{1, "one"}, {2, "two"}};
    auto it = umm.find(1);
    EXPECT_NE(it, umm.end());
}

TEST_F(UnorderedMultimapTest, EqualRange) {
    unordered_multimap<int, string> umm = {{1, "one"}, {1, "uno"}, {2, "two"}};
    auto range = umm.equal_range(1);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(it->first, 1);
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(UnorderedMultimapTest, ConstEqualRange) {
    const unordered_multimap<int, string> umm = {{1, "one"}, {1, "uno"}};
    auto range = umm.equal_range(1);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(UnorderedMultimapTest, Swap) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}};
    unordered_multimap<int, string> umm2 = {{3, "three"}};
    umm1.swap(umm2);
    EXPECT_EQ(umm1.size(), 1);
    EXPECT_EQ(umm2.size(), 2);
}

TEST_F(UnorderedMultimapTest, EqualTo) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    unordered_multimap<int, string> umm2 = {{2, "two"}, {2, "deux"}, {1, "one"}};
    EXPECT_TRUE(umm1.equal_to(umm2));
}

TEST_F(UnorderedMultimapTest, NotEqualTo) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}};
    unordered_multimap<int, string> umm2 = {{1, "one"}};
    EXPECT_FALSE(umm1.equal_to(umm2));
}

TEST_F(UnorderedMultimapTest, LessThan) {
    unordered_multimap<int, string> umm1 = {{1, "one"}};
    unordered_multimap<int, string> umm2 = {{1, "one"}, {2, "two"}};
    EXPECT_TRUE(umm1.less_than(umm2));
}

TEST_F(UnorderedMultimapTest, EqualityOperator) {
    unordered_multimap<int, string> umm1 = {{1, "one"}, {2, "two"}, {2, "deux"}};
    unordered_multimap<int, string> umm2 = {{2, "deux"}, {2, "two"}, {1, "one"}};
    EXPECT_TRUE(umm1 == umm2);
}

TEST_F(UnorderedMultimapTest, StringKey) {
    unordered_multimap<string, int> umm;
    umm.insert({"apple", 1});
    umm.insert({"apple", 2});
    umm.insert({"banana", 3});
    EXPECT_EQ(umm.size(), 3);
    EXPECT_EQ(umm.count("apple"), 2);
}

TEST_F(UnorderedMultimapTest, LargeInsertWithDuplicates) {
    unordered_multimap<int, int> umm;
    const int count = 500;
    for (int i = 0; i < count; ++i) {
        umm.insert({i % 10, i});
    }
    EXPECT_EQ(umm.size(), count);
    EXPECT_EQ(umm.count(0), 50);
    EXPECT_EQ(umm.count(5), 50);
}
