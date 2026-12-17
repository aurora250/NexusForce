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

TEST(CoreRbTreeTest, SelfAssignmentSwapAndIteratorErase) {
    tree_type tree;
    for (int value: {4, 2, 6, 1, 3, 5, 7}) {
        tree.insert_unique(value);
    }
    tree = tree;
    EXPECT_EQ(tree.size(), 7u);
    auto* self = &tree;
    tree = move(*self);
    EXPECT_EQ(tree.size(), 7u);
    tree.swap(tree);
    EXPECT_EQ(tree.size(), 7u);
    auto first = tree.begin();
    ++first;
    tree.erase(first);
    EXPECT_EQ(tree.size(), 6u);
    EXPECT_EQ(tree.find(2), tree.end());
    tree.erase(tree.find(4), tree.find(7));
    EXPECT_EQ(tree.size(), 3u);
    EXPECT_EQ(*tree.begin(), 1);
    EXPECT_EQ(*tree.rbegin(), 7);
}

TEST(CoreRbTreeTest, ConstLookupsAndBounds) {
    tree_type tree;
    for (int value: {1, 3, 3, 3, 5}) {
        tree.insert_equal(value);
    }
    const auto& read_only = tree;
    EXPECT_NE(read_only.find(3), read_only.end());
    EXPECT_EQ(read_only.find(4), read_only.cend());
    EXPECT_EQ(read_only.count(3), 3u);
    EXPECT_EQ(read_only.count(4), 0u);
    EXPECT_TRUE(read_only.contains(5));
    EXPECT_FALSE(read_only.contains(0));
    EXPECT_EQ(*read_only.lower_bound(3), 3);
    EXPECT_EQ(*read_only.upper_bound(3), 5);
    EXPECT_EQ(read_only.lower_bound(6), read_only.cend());
    EXPECT_EQ(read_only.upper_bound(5), read_only.cend());
    const auto range = read_only.equal_range(3);
    EXPECT_EQ(distance(range.first, range.second), 3);
    EXPECT_NE(tree.find(3), tree.end());
    EXPECT_EQ(tree.count(3), 3u);
    EXPECT_FALSE(tree.contains(99));
    auto mutable_range = tree.equal_range(3);
    EXPECT_EQ(distance(mutable_range.first, mutable_range.second), 3);
    EXPECT_EQ(*tree.lower_bound(3), 3);
    EXPECT_EQ(*tree.upper_bound(3), 5);
}

TEST(CoreRbTreeTest, EqualHintInsertionCoversAllBranches) {
    tree_type tree;
    tree.insert_unique(10);
    EXPECT_EQ(*tree.emplace_equal_hint(tree.end(), 20), 20);
    EXPECT_EQ(*tree.emplace_equal_hint(tree.end(), 5), 5);
    EXPECT_EQ(*tree.emplace_equal_hint(tree.begin(), 1), 1);
    EXPECT_EQ(*tree.emplace_equal_hint(tree.begin(), 30), 30);
    EXPECT_EQ(tree.size(), 5u);

    tree_type nestled;
    for (int value: {10, 5, 15, 12}) {
        nestled.insert_unique(value);
    }
    auto pos = nestled.find(15);
    ASSERT_NE(pos, nestled.end());
    EXPECT_EQ(*nestled.emplace_equal_hint(pos, 13), 13);
    ASSERT_NE(nestled.find(15), nestled.end());
    EXPECT_EQ(*nestled.emplace_equal_hint(nestled.find(15), 14), 14);
    EXPECT_EQ(*nestled.emplace_equal_hint(nestled.find(5), 99), 99);
    EXPECT_EQ(*nestled.emplace_equal_hint(nestled.find(5), 10), 10);
    auto pos12 = nestled.find(12);
    ASSERT_NE(pos12, nestled.end());
    EXPECT_EQ(*nestled.emplace_equal_hint(pos12, 11), 11);
    int previous = -1;
    for (int value: nestled) {
        EXPECT_LE(previous, value);
        previous = value;
    }
}

TEST(CoreRbTreeTest, LargeInsertEraseStressKeepsOrderAndBalance) {
    tree_type tree;
    for (int i = 0; i < 200; ++i) {
        int key = (i * 73 + 11) % 200;
        ASSERT_TRUE(tree.insert_unique(key).second);
    }
    ASSERT_EQ(tree.size(), 200u);
    for (int key = 0; key < 200; key += 2) {
        EXPECT_EQ(tree.erase(key), 1u);
    }
    ASSERT_EQ(tree.size(), 100u);
    int previous = -1;
    for (int value: tree) {
        EXPECT_LT(previous, value);
        previous = value;
    }
    for (int key = 1; key < 200; key += 4) {
        EXPECT_EQ(tree.erase(key), 1u);
    }
    ASSERT_EQ(tree.size(), 50u);
    previous = -1;
    for (auto it = tree.begin(); it != tree.end(); ++it) {
        EXPECT_LT(previous, *it);
        previous = *it;
    }
    tree.clear();
    EXPECT_TRUE(tree.empty());
    tree.insert_unique(42);
    EXPECT_EQ(*tree.begin(), 42);
}
