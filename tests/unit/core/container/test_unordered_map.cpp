#include <NeForce/core/container/unordered_map.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UnorderedMapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(UnorderedMapTest, DefaultConstructor) {
    unordered_map<int, string> um;
    EXPECT_TRUE(um.empty());
    EXPECT_EQ(um.size(), 0);
    EXPECT_GT(um.buckets_size(), 0);
}

TEST_F(UnorderedMapTest, ConstructorWithBucketCount) {
    unordered_map<int, string> um(50);
    EXPECT_GE(um.buckets_size(), 50);
}

TEST_F(UnorderedMapTest, ConstructorWithBucketCountAndHash) {
    hash<int> hf;
    unordered_map<int, string> um(30, hf);
    EXPECT_GE(um.buckets_size(), 30);
}

TEST_F(UnorderedMapTest, ConstructorWithBucketCountHashAndEqual) {
    hash<int> hf;
    equal_to<int> eql;
    unordered_map<int, string> um(20, hf, eql);
    EXPECT_GE(um.buckets_size(), 20);
}

TEST_F(UnorderedMapTest, InitializerListConstructor) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}, {3, "three"}};
    EXPECT_EQ(um.size(), 3);
    EXPECT_EQ(um[1], "one");
    EXPECT_EQ(um[2], "two");
    EXPECT_EQ(um[3], "three");
}

TEST_F(UnorderedMapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    unordered_map<int, string> um(vec.begin(), vec.end());
    EXPECT_EQ(um.size(), 3);
}

TEST_F(UnorderedMapTest, RangeConstructorWithBucketCount) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um(vec.begin(), vec.end(), 50);
    EXPECT_EQ(um.size(), 2);
}

TEST_F(UnorderedMapTest, RangeConstructorWithBucketCountAndHash) {
    vector<pair<int, string>> vec = {{1, "one"}};
    hash<int> hf;
    unordered_map<int, string> um(vec.begin(), vec.end(), 30, hf);
    EXPECT_EQ(um.size(), 1);
}

TEST_F(UnorderedMapTest, CopyConstructor) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2(um1);
    EXPECT_EQ(um2.size(), 2);
    EXPECT_EQ(um2[1], "one");
}

TEST_F(UnorderedMapTest, CopyAssignment) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2;
    um2 = um1;
    EXPECT_EQ(um2.size(), 2);
}

TEST_F(UnorderedMapTest, MoveConstructor) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2(move(um1));
    EXPECT_EQ(um2.size(), 2);
}

TEST_F(UnorderedMapTest, MoveAssignment) {
    unordered_map<int, string> um1 = {{1, "one"}};
    unordered_map<int, string> um2;
    um2 = move(um1);
    EXPECT_EQ(um2.size(), 1);
}

TEST_F(UnorderedMapTest, BeginEnd) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}, {3, "three"}};
    int count = 0;
    for (auto it = um.begin(); it != um.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 3);
}

TEST_F(UnorderedMapTest, ConstBeginEnd) {
    const unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    int count = 0;
    for (auto it = um.begin(); it != um.end(); ++it) {
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(UnorderedMapTest, CbeginCend) {
    unordered_map<int, string> um = {{1, "one"}};
    auto it = um.cbegin();
    EXPECT_EQ(it->first, 1);
}

TEST_F(UnorderedMapTest, Size) {
    unordered_map<int, int> um;
    EXPECT_EQ(um.size(), 0);
    um.insert({1, 10});
    EXPECT_EQ(um.size(), 1);
}

TEST_F(UnorderedMapTest, MaxSize) {
    unordered_map<int, int> um;
    EXPECT_GT(um.max_size(), 0);
}

TEST_F(UnorderedMapTest, Empty) {
    unordered_map<int, int> um;
    EXPECT_TRUE(um.empty());
    um.insert({1, 10});
    EXPECT_FALSE(um.empty());
}

TEST_F(UnorderedMapTest, Count) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(um.count(1), 1);
    EXPECT_EQ(um.count(2), 1);
    EXPECT_EQ(um.count(99), 0);
}

TEST_F(UnorderedMapTest, BucketsSize) {
    unordered_map<int, int> um(100);
    EXPECT_GE(um.buckets_size(), 100);
}

TEST_F(UnorderedMapTest, BucketsMaxCount) {
    unordered_map<int, int> um;
    EXPECT_GT(um.buckets_max_count(), 0);
}

TEST_F(UnorderedMapTest, BucketSize) {
    unordered_map<int, int> um;
    um.insert({1, 10});
    um.insert({2, 20});
    EXPECT_GE(um.bucket_size(um.buckets_size() - 1), 0);
}

TEST_F(UnorderedMapTest, HashFunc) {
    unordered_map<int, string> um;
    auto hf = um.hash_function();
    EXPECT_EQ(hf(42), hash<int>()(42));
}

TEST_F(UnorderedMapTest, KeyEql) {
    unordered_map<int, string> um;
    auto eql = um.key_eql();
    EXPECT_TRUE(eql(1, 1));
    EXPECT_FALSE(eql(1, 2));
}

TEST_F(UnorderedMapTest, LoadFactor) {
    unordered_map<int, int> um;
    EXPECT_GE(um.load_factor(), 0.0f);
}

TEST_F(UnorderedMapTest, MaxLoadFactor) {
    unordered_map<int, int> um;
    float mlf = um.max_load_factor();
    EXPECT_GT(mlf, 0.0f);
    um.max_load_factor(2.0f);
    EXPECT_FLOAT_EQ(um.max_load_factor(), 2.0f);
}

TEST_F(UnorderedMapTest, Rehash) {
    unordered_map<int, int> um(10);
    size_t old_buckets = um.buckets_size();
    um.rehash(200);
    EXPECT_GE(um.buckets_size(), 200);
}

TEST_F(UnorderedMapTest, Reserve) {
    unordered_map<int, int> um;
    um.reserve(100);
    EXPECT_GE(um.buckets_size(), 100);
}

TEST_F(UnorderedMapTest, InsertValue) {
    unordered_map<int, string> um;
    auto result = um.insert({1, "one"});
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->second, "one");
}

TEST_F(UnorderedMapTest, InsertDuplicate) {
    unordered_map<int, string> um;
    um.insert({1, "one"});
    auto result = um.insert({1, "uno"});
    EXPECT_FALSE(result.second);
    EXPECT_EQ(um[1], "one");
}

TEST_F(UnorderedMapTest, InsertRvalue) {
    unordered_map<int, string> um;
    pair<int, string> p(1, "one");
    um.insert(move(p));
    EXPECT_EQ(um[1], "one");
}

TEST_F(UnorderedMapTest, InsertRange) {
    unordered_map<int, string> um;
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {3, "three"}};
    um.insert(vec.begin(), vec.end());
    EXPECT_EQ(um.size(), 3);
}

TEST_F(UnorderedMapTest, Emplace) {
    unordered_map<int, string> um;
    auto result = um.emplace(1, "one");
    EXPECT_TRUE(result.second);
    EXPECT_EQ(result.first->second, "one");
}

TEST_F(UnorderedMapTest, EmplaceDuplicate) {
    unordered_map<int, string> um;
    um.emplace(1, "one");
    auto result = um.emplace(1, "uno");
    EXPECT_FALSE(result.second);
}

TEST_F(UnorderedMapTest, EraseByKey) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    size_t count = um.erase(1);
    EXPECT_EQ(count, 1);
    EXPECT_EQ(um.size(), 1);
}

TEST_F(UnorderedMapTest, EraseByIterator) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    auto it = um.find(1);
    auto next = um.erase(it);
    EXPECT_EQ(um.size(), 1);
}

TEST_F(UnorderedMapTest, EraseRange) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}, {3, "three"}};
    um.erase(um.find(1));
    um.erase(um.find(2));
    EXPECT_EQ(um.size(), 1);
    EXPECT_EQ(um.find(1), um.end());
    EXPECT_EQ(um.find(2), um.end());
}

TEST_F(UnorderedMapTest, EraseByConstIterator) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    const auto cit = um.cbegin();
    um.erase(cit);
    EXPECT_EQ(um.size(), 1);
}

TEST_F(UnorderedMapTest, Clear) {
    unordered_map<int, int> um = {{1, 10}, {2, 20}, {3, 30}};
    um.clear();
    EXPECT_TRUE(um.empty());
}

TEST_F(UnorderedMapTest, Find) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    auto it = um.find(2);
    EXPECT_NE(it, um.end());
    EXPECT_EQ(it->second, "two");
}

TEST_F(UnorderedMapTest, FindNonExistent) {
    unordered_map<int, string> um = {{1, "one"}};
    auto it = um.find(99);
    EXPECT_EQ(it, um.end());
}

TEST_F(UnorderedMapTest, ConstFind) {
    const unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    auto it = um.find(1);
    EXPECT_NE(it, um.end());
}

TEST_F(UnorderedMapTest, EqualRange) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    auto range = um.equal_range(1);
    EXPECT_NE(range.first, um.end());
}

TEST_F(UnorderedMapTest, ConstEqualRange) {
    const unordered_map<int, string> um = {{1, "one"}};
    auto range = um.equal_range(1);
    EXPECT_NE(range.first, um.end());
}

TEST_F(UnorderedMapTest, SubscriptOperator) {
    unordered_map<int, string> um;
    um[1] = "one";
    EXPECT_EQ(um[1], "one");
    um[1] = "uno";
    EXPECT_EQ(um[1], "uno");
}

TEST_F(UnorderedMapTest, SubscriptOperatorInsertDefault) {
    unordered_map<int, int> um;
    EXPECT_EQ(um[1], 0);
    um[1] = 42;
    EXPECT_EQ(um[1], 42);
}

TEST_F(UnorderedMapTest, At) {
    unordered_map<int, string> um = {{1, "one"}, {2, "two"}};
    EXPECT_EQ(um.at(1), "one");
    um.at(1) = "uno";
    EXPECT_EQ(um.at(1), "uno");
}

TEST_F(UnorderedMapTest, AtNonExistent) {
    unordered_map<int, string> um;
    EXPECT_THROW(ignore = um.at(1), iterator_exception);
}

TEST_F(UnorderedMapTest, ConstAt) {
    const unordered_map<int, string> um = {{1, "one"}};
    EXPECT_EQ(um.at(1), "one");
}

TEST_F(UnorderedMapTest, Swap) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2 = {{3, "three"}};
    um1.swap(um2);
    EXPECT_EQ(um1.size(), 1);
    EXPECT_EQ(um2.size(), 2);
}

TEST_F(UnorderedMapTest, EqualTo) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2 = {{2, "two"}, {1, "one"}};
    EXPECT_TRUE(um1.equal_to(um2));
}

TEST_F(UnorderedMapTest, LessThan) {
    unordered_map<int, string> um1 = {{1, "one"}};
    unordered_map<int, string> um2 = {{1, "one"}, {2, "two"}};
    EXPECT_TRUE(um1.less_than(um2));
}

TEST_F(UnorderedMapTest, EqualityOperator) {
    unordered_map<int, string> um1 = {{1, "one"}, {2, "two"}};
    unordered_map<int, string> um2 = {{2, "two"}, {1, "one"}};
    EXPECT_TRUE(um1 == um2);
}

TEST_F(UnorderedMapTest, StringKey) {
    unordered_map<string, int> um;
    um["hello"] = 1;
    um["world"] = 2;
    EXPECT_EQ(um["hello"], 1);
    EXPECT_EQ(um["world"], 2);
}

TEST_F(UnorderedMapTest, LargeInsert) {
    unordered_map<int, int> um;
    const int count = 1000;
    for (int i = 0; i < count; ++i) {
        um.insert({i, i * 10});
    }
    EXPECT_EQ(um.size(), count);
    for (int i = 0; i < count; ++i) {
        EXPECT_EQ(um[i], i * 10);
    }
}

TEST_F(UnorderedMapTest, InsertAfterMoveKeepsWorking) {
    unordered_map<int, int> source;
    for (int i = 0; i < 64; ++i) {
        source[i] = i;
    }

    unordered_map<int, int> moved(static_cast<unordered_map<int, int>&&>(source));
    EXPECT_EQ(moved.size(), 64u);
    for (int i = 0; i < 64; ++i) {
        ASSERT_EQ(moved.count(i), 1u) << "key " << i;
    }

    for (int i = 100; i < 200; ++i) {
        source[i] = i * 2;
    }
    EXPECT_EQ(source.size(), 100u);
    for (int i = 100; i < 200; ++i) {
        const auto it = source.find(i);
        ASSERT_NE(it, source.end()) << "key " << i;
        EXPECT_EQ(it->second, i * 2);
    }

    unordered_map<int, int> assigned;
    assigned = static_cast<unordered_map<int, int>&&>(moved);
    for (int i = 0; i < 32; ++i) {
        assigned[i + 1000] = i;
    }
    EXPECT_EQ(assigned.size(), 96u);
    EXPECT_EQ(assigned.count(0), 1u);
    EXPECT_EQ(assigned.count(1000), 1u);
}

TEST_F(UnorderedMapTest, ConstAtMissingKeyThrows) {
    unordered_map<int, int> values;
    values[1] = 10;
    const auto& const_values = values;
    EXPECT_EQ(const_values.at(1), 10);
    EXPECT_THROW(static_cast<void>(const_values.at(2)), iterator_exception);
}
