#include <NeForce/core/container/flat_unordered_multimap.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FlatUnorderedMultimapTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FlatUnorderedMultimapTest, DefaultConstructor) {
    flat_unordered_multimap<int, string> m;
    EXPECT_TRUE(m.empty());
    EXPECT_EQ(m.size(), 0);
}

TEST_F(FlatUnorderedMultimapTest, InitializerListConstructor) {
    flat_unordered_multimap<int, string> m = {{1, "one"}, {1, "uno"}, {2, "two"}};
    EXPECT_EQ(m.size(), 3);
    EXPECT_EQ(m.count(1), 2);
}

TEST_F(FlatUnorderedMultimapTest, RangeConstructor) {
    vector<pair<int, string>> vec = {{1, "one"}, {2, "two"}, {2, "deux"}};
    flat_unordered_multimap<int, string> m(vec.begin(), vec.end());
    EXPECT_EQ(m.size(), 3);
}

TEST_F(FlatUnorderedMultimapTest, CopyConstructor) {
    flat_unordered_multimap<int, string> m1 = {{1, "a"}, {1, "b"}};
    flat_unordered_multimap<int, string> m2(m1);
    EXPECT_EQ(m2.size(), 2);
    EXPECT_EQ(m2.count(1), 2);
}

TEST_F(FlatUnorderedMultimapTest, MoveConstructor) {
    flat_unordered_multimap<int, string> m1 = {{1, "a"}, {2, "b"}};
    flat_unordered_multimap<int, string> m2(move(m1));
    EXPECT_EQ(m2.size(), 2);
}

TEST_F(FlatUnorderedMultimapTest, MoveAssignment) {
    flat_unordered_multimap<int, string> m1 = {{1, "a"}};
    flat_unordered_multimap<int, string> m2;
    m2 = move(m1);
    EXPECT_EQ(m2.size(), 1);
}

TEST_F(FlatUnorderedMultimapTest, InsertDuplicateKeys) {
    flat_unordered_multimap<int, string> m;
    auto it1 = m.insert({1, "one"});
    auto it2 = m.insert({1, "uno"});
    EXPECT_EQ(m.size(), 2);
    EXPECT_EQ(m.count(1), 2);
}

TEST_F(FlatUnorderedMultimapTest, Emplace) {
    flat_unordered_multimap<int, string> m;
    auto it = m.emplace(1, "one");
    EXPECT_EQ(it->first, 1);
    EXPECT_EQ(it->second, "one");
}

TEST_F(FlatUnorderedMultimapTest, EraseByKey) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {1, "b"}, {2, "c"}};
    auto erased = m.erase(1);
    EXPECT_EQ(erased, 2);
    EXPECT_EQ(m.size(), 1);
    EXPECT_EQ(m.count(1), 0);
}

TEST_F(FlatUnorderedMultimapTest, EraseByIterator) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {1, "b"}};
    auto it = m.find(1);
    m.erase(it);
    EXPECT_EQ(m.size(), 1);
}

TEST_F(FlatUnorderedMultimapTest, Clear) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {1, "b"}, {2, "c"}};
    m.clear();
    EXPECT_TRUE(m.empty());
}

TEST_F(FlatUnorderedMultimapTest, Find) {
    flat_unordered_multimap<int, string> m = {{1, "one"}, {2, "two"}};
    auto it = m.find(1);
    EXPECT_NE(it, m.end());
    EXPECT_EQ(it->second, "one");
}

TEST_F(FlatUnorderedMultimapTest, Count) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {1, "b"}, {1, "c"}, {2, "d"}};
    EXPECT_EQ(m.count(1), 3);
    EXPECT_EQ(m.count(2), 1);
    EXPECT_EQ(m.count(99), 0);
}

TEST_F(FlatUnorderedMultimapTest, Contains) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {2, "b"}};
    EXPECT_TRUE(m.contains(1));
    EXPECT_FALSE(m.contains(99));
}

TEST_F(FlatUnorderedMultimapTest, EqualRange) {
    flat_unordered_multimap<int, string> m = {{1, "a"}, {1, "b"}, {2, "c"}};
    auto range = m.equal_range(1);
    int count = 0;
    for (auto it = range.first; it != range.second; ++it) {
        EXPECT_EQ(it->first, 1);
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(FlatUnorderedMultimapTest, Swap) {
    flat_unordered_multimap<int, string> m1 = {{1, "a"}};
    flat_unordered_multimap<int, string> m2 = {{2, "b"}, {3, "c"}};
    m1.swap(m2);
    EXPECT_EQ(m1.size(), 2);
    EXPECT_EQ(m2.size(), 1);
}

TEST_F(FlatUnorderedMultimapTest, LargeInsert) {
    flat_unordered_multimap<int, int> m;
    for (int i = 0; i < 500; ++i) {
        m.insert({i, i * 10});
        m.insert({i, i * 10 + 1});
    }
    EXPECT_EQ(m.size(), 1000);
    EXPECT_EQ(m.count(100), 2);
}

TEST_F(FlatUnorderedMultimapTest, RangeBasedForLoop) {
    flat_unordered_multimap<int, int> m = {{1, 10}, {1, 100}, {2, 20}};
    int sum = 0;
    for (const auto& kv: m) {
        sum += kv.second;
    }
    EXPECT_EQ(sum, 130);
}
