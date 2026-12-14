#include <NeForce/core/iterator/move_iterator.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(MoveIteratorTest, DereferenceYieldsRvalueReference) {
    string values[2] = {"alpha", "beta"};
    auto it = make_move_iterator(&values[0]);

    static_assert(is_same_v<iter_reference_t<decltype(it)>, string&&>, "dereference is an rvalue reference");

    string stolen = *it;
    EXPECT_EQ(stolen, "alpha");
}

TEST(MoveIteratorTest, BaseExposesUnderlyingIterator) {
    int samples[2] = {1, 2};
    auto it = make_move_iterator(samples + 1);
    EXPECT_EQ(it.base(), samples + 1);
}

TEST(MoveIteratorTest, IncrementAndArithmetic) {
    int samples[4] = {1, 2, 3, 4};
    auto it = make_move_iterator(samples);

    EXPECT_EQ(*it, 1);
    ++it;
    EXPECT_EQ(*it, 2);
    it += 2;
    EXPECT_EQ(*it, 4);
    --it;
    EXPECT_EQ(*it, 3);
    EXPECT_EQ(it[1], 4);
}

TEST(MoveIteratorTest, ComparisonOperators) {
    int samples[3] = {1, 2, 3};
    auto first = make_move_iterator(samples);
    auto second = make_move_iterator(samples + 1);

    EXPECT_TRUE(first == first);
    EXPECT_TRUE(first != second);
    EXPECT_TRUE(first < second);
    EXPECT_EQ(second - first, 1);
}

TEST(MoveIteratorTest, TraitsInheritPointerFromBase) {
    static_assert(is_same_v<iter_value_t<move_iterator<int*>>, int>, "value type");
    static_assert(is_same_v<iter_difference_t<move_iterator<int*>>, ptrdiff_t>, "difference type");
    static_assert(is_same_v<move_iterator<int*>::pointer, int*>, "pointer is the underlying iterator");
}

TEST(MoveIteratorTest, MovesElementsOutOfContainer) {
    vector<string> source;
    source.emplace_back("one");
    source.emplace_back("two");

    vector<string> target;
    for (auto it = make_move_iterator(source.begin()); it != make_move_iterator(source.end()); ++it) {
        target.push_back(*it);
    }

    ASSERT_EQ(target.size(), 2U);
    EXPECT_EQ(target[0], "one");
    EXPECT_EQ(target[1], "two");
}

TEST(MoveIteratorTest, SubscriptAndPostincrementTransferMoveOnlyValues) {
    unique_ptr<int> source[]{make_unique<int>(4), make_unique<int>(9)};
    auto it = make_move_iterator(source);
    const auto end = make_move_iterator(source + 2);
    auto second = it[1];
    ASSERT_TRUE(second);
    EXPECT_EQ(*second, 9);
    EXPECT_FALSE(source[1]);
    auto first = *it++;
    ASSERT_TRUE(first);
    EXPECT_EQ(*first, 4);
    EXPECT_FALSE(source[0]);
    EXPECT_EQ(it + 1, end);
    EXPECT_EQ(it - end, -1);
    EXPECT_EQ((*it--).get(), nullptr);
    EXPECT_EQ(it.base(), source);
}

TEST(MoveIteratorTest, ConstSourcePreservesConstQualification) {
    const int source[]{3};
    const auto begin = make_move_iterator(source);
    static_assert(is_same_v<decltype(*begin), const int&&>, "const propagates to the rvalue reference");
    EXPECT_EQ(*begin, 3);
    EXPECT_EQ(begin.base(), source);
}
