#include <NeForce/core/container/rb_tree.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    using tree_type = rb_tree<int, int, identity<int>, less<int>>;
}


TEST(CoreRbTreeTest, InsertAndEraseKeepOrderAcrossRootAndBoundaryChanges) {
    tree_type tree;
    EXPECT_EQ(tree.begin(), tree.end());
    EXPECT_EQ(tree.erase(4), 0u);
    for (int key: {4, 2, 6, 1, 3, 5, 7, 0, 8}) {
        ASSERT_TRUE(tree.insert_unique(key).second);
    }
    EXPECT_FALSE(tree.insert_unique(4).second);
    for (int removed: {4, 0, 8, 6}) {
        EXPECT_EQ(tree.erase(removed), 1u);
        EXPECT_EQ(tree.find(removed), tree.end());
    }
    const int expected[] = {1, 2, 3, 5, 7};
    auto position = tree.begin();
    for (int value: expected) {
        ASSERT_NE(position, tree.end());
        EXPECT_EQ(*position++, value);
    }
    EXPECT_EQ(position, tree.end());
    EXPECT_EQ(tree.size(), 5u);
    EXPECT_EQ(*tree.rbegin(), 7);
    tree.erase(tree.begin(), tree.end());
    EXPECT_TRUE(tree.empty());
    EXPECT_TRUE(tree.insert_unique(4).second);
    EXPECT_EQ(*tree.begin(), 4);
}

TEST(CoreRbTreeTest, DescendingComparatorControlsBoundsAndDuplicateErase) {
    rb_tree<int, int, identity<int>, greater<int>> tree;
    for (int key: {0, 7, 4, 4, -1, 4}) {
        tree.insert_equal(key);
    }
    const auto& read_only = tree;
    EXPECT_EQ(*read_only.begin(), 7);
    ASSERT_NE(read_only.lower_bound(5), read_only.end());
    EXPECT_EQ(*read_only.lower_bound(5), 4);
    const auto range = read_only.equal_range(4);
    EXPECT_EQ(distance(range.first, range.second), 3);
    ASSERT_NE(range.second, read_only.end());
    EXPECT_EQ(*range.second, 0);
    EXPECT_EQ(tree.erase(4), 3u);
    EXPECT_EQ(tree.size(), 3u);
    EXPECT_EQ(tree.lower_bound(-2), tree.end());
}

TEST(CoreRbTreeTest, HintsAllowBoundariesAndFallBackForMisplacedOrDuplicateKeys) {
    tree_type tree;
    EXPECT_EQ(*tree.emplace_unique_hint(tree.end(), 3), 3);
    EXPECT_EQ(*tree.emplace_unique_hint(tree.begin(), -1), -1);
    EXPECT_EQ(*tree.emplace_unique_hint(tree.end(), 7), 7);
    EXPECT_EQ(*tree.emplace_unique_hint(tree.begin(), 5), 5);
    EXPECT_EQ(*tree.emplace_unique_hint(tree.end(), -1), -1);
    EXPECT_EQ(tree.size(), 4u);
    EXPECT_EQ(tree.count(-1), 1u);
    EXPECT_EQ(tree.lower_bound(-2), tree.begin());
    EXPECT_EQ(tree.upper_bound(7), tree.end());
    EXPECT_EQ(*tree.lower_bound(4), 5);
    EXPECT_EQ(*tree.upper_bound(5), 7);
    const auto equal = tree.equal_range(3);
    ASSERT_NE(equal.first, equal.second);
    EXPECT_EQ(*equal.first, 3);
    EXPECT_EQ(*equal.second, 5);
}

TEST(CoreRbTreeTest, CopyAndMoveKeepBoundaryIteratorsWithTheirNodes) {
    tree_type tree;
    for (int value: {5, 9, -3, 0, 5, 4}) {
        tree.insert_equal(value);
    }
    tree_type clone(tree);
    EXPECT_EQ(clone.erase(5), 2u);
    EXPECT_EQ(tree.count(5), 2u);
    tree_type moved(move(tree));
    EXPECT_EQ(moved.size(), 6u);
    clone.swap(moved);
    ASSERT_EQ(clone.size(), 6u);
    ASSERT_EQ(moved.size(), 4u);
    const int expected[] = {9, 5, 5, 4, 0, -3};
    auto reverse = clone.rbegin();
    for (int value: expected) {
        ASSERT_NE(reverse, clone.rend());
        EXPECT_EQ(*reverse++, value);
    }
    EXPECT_EQ(reverse, clone.rend());
    moved = move(clone);
    EXPECT_EQ(moved.size(), 6u);
    EXPECT_EQ(moved.erase(-3), 1u);
    EXPECT_EQ(*moved.begin(), 0);
    EXPECT_EQ(*moved.rbegin(), 9);
}
