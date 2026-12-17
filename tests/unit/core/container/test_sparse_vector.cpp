#include <NeForce/core/container/sparse_vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    using value_type = pair<int, int>;
    using sparse_type = sparse_vector<int, value_type, select1st<value_type>, less<int>>;
} // namespace


TEST(CoreSparseVectorTest, UniqueInsertionReturnsOriginalValueAndRanksAreContiguous) {
    sparse_type values;
    EXPECT_EQ(values.begin(), values.end());
    EXPECT_EQ(values.erase(5), 0u);
    values.reserve(32);
    values.emplace_unique(5, 50);
    values.emplace_unique(-2, 20);
    values.emplace_unique(0, 10);
    const auto duplicate = values.emplace_unique(0, 99);
    EXPECT_FALSE(duplicate.second);
    EXPECT_EQ(duplicate.first->second, 10);
    const auto& read_only = values;
    ASSERT_EQ(read_only.end() - read_only.begin(), 3);
    EXPECT_EQ(read_only.begin() - read_only.end(), -3);
    EXPECT_EQ(read_only.end() - read_only.end(), 0);
    EXPECT_EQ(distance(read_only.begin(), read_only.end()), 3);
    EXPECT_EQ(read_only.begin()->first, -2);
    EXPECT_EQ((read_only.begin() + 1)->first, 0);
    EXPECT_EQ((read_only.end() - 1)->first, 5);
    EXPECT_EQ(read_only.lower_bound(6), read_only.end());
    EXPECT_EQ(read_only.upper_bound(-3), read_only.begin());
}

TEST(CoreSparseVectorTest, EqualRangeKeepsInsertionOrderForEquivalentKeys) {
    sparse_type values;
    values.emplace_equal(1, 10);
    values.emplace_equal(-1, -10);
    values.emplace_equal(1, 20);
    values.emplace_equal(2, 40);
    values.emplace_equal(1, 30);
    const auto range = values.equal_range(1);
    ASSERT_EQ(range.second - range.first, 3);
    EXPECT_EQ(range.first->second, 10);
    EXPECT_EQ((range.first + 1)->second, 20);
    EXPECT_EQ((range.second - 1)->second, 30);
    values.erase(range.first + 1);
    EXPECT_EQ(values.count(1), 2u);
    EXPECT_EQ(values.erase(1), 2u);
    EXPECT_EQ(values.size(), 2u);
    EXPECT_EQ(values.begin()->first, -1);
    EXPECT_EQ((values.end() - 1)->first, 2);
    values.clear();
    EXPECT_TRUE(values.empty());
    EXPECT_EQ(values.begin(), values.end());
}

TEST(CoreSparseVectorTest, InsertionHintsPreserveOrderAcrossBoundariesAndBadGuesses) {
    sparse_type values;
    EXPECT_EQ(values.emplace_unique_hint(values.end(), 3, 30)->second, 30);
    EXPECT_EQ(values.emplace_unique_hint(values.begin(), -3, -30)->first, -3);
    EXPECT_EQ(values.emplace_unique_hint(values.end(), 7, 70)->first, 7);
    EXPECT_EQ(values.emplace_unique_hint(values.begin(), 5, 50)->first, 5);
    EXPECT_EQ(values.emplace_unique_hint(values.end(), -3, -999)->second, -30);
    EXPECT_EQ(values.emplace_equal_hint(values.begin(), 5, 51)->second, 51);
    EXPECT_EQ(values.emplace_equal_hint(values.end(), 7, 71)->second, 71);
    const auto& read_only = values;
    ASSERT_EQ(read_only.size(), 6u);
    EXPECT_EQ(read_only.find(4), read_only.end());
    EXPECT_EQ(read_only.lower_bound(5)->second, 50);
    EXPECT_EQ(read_only.upper_bound(5)->second, 70);
    EXPECT_EQ((read_only.upper_bound(7) - 1)->second, 71);
}

TEST(CoreSparseVectorTest, RangeEraseReturnsFollowingElementAndKeepsRemainingRanks) {
    sparse_type values;
    const value_type pairs[] = {{4, 40}, {-1, -10}, {5, 50}, {1, 10}, {4, 41}, {8, 80}};
    values.insert_equal(pairs, pairs + 6);
    auto empty_range = values.begin() + 1;
    values.erase(empty_range, empty_range);
    EXPECT_EQ(values.size(), 6u);
    values.erase(values.begin() + 2, values.end() - 1);
    ASSERT_EQ(values.size(), 3u);
    auto next = values.begin() + 2;
    ASSERT_NE(next, values.end());
    EXPECT_EQ(next->first, 8);
    EXPECT_EQ(values.count(4), 0u);
    values.erase(values.begin(), values.end());
    EXPECT_TRUE(values.empty());
    values.emplace_unique(4, 400);
    EXPECT_EQ(values.begin()->second, 400);
}

TEST(CoreSparseVectorTest, SelfAssignmentAndSelfSwapKeepElements) {
    sparse_type values;
    values.emplace_unique(1, 10);
    values.emplace_unique(2, 20);
    const sparse_type& const_alias = values;
    values = const_alias;
    EXPECT_EQ(values.size(), 2u);
    sparse_type& alias = values;
    values = move(alias);
    EXPECT_EQ(values.size(), 2u);
    values.swap(values);
    EXPECT_EQ(values.size(), 2u);
    EXPECT_EQ(values.find(1)->second, 10);
}
