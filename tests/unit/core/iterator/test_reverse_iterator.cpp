#include <NeForce/core/iterator/reverse_iterator.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ReverseIteratorTest, DereferenceStartsAtLastElement) {
    int samples[4] = {1, 2, 3, 4};
    reverse_iterator<int*> it(samples + 4);

    EXPECT_EQ(*it, 4);
    ++it;
    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST(ReverseIteratorTest, DecrementMovesTowardTheBackOfTheSequence) {
    int samples[3] = {1, 2, 3};
    reverse_iterator<int*> it(samples + 2);

    ASSERT_EQ(*it, 2);
    --it;
    EXPECT_EQ(*it, 3);
    EXPECT_EQ(it.base(), samples + 3);
}

TEST(ReverseIteratorTest, SubscriptAndArithmeticTowardsTheFront) {
    int samples[5] = {1, 2, 3, 4, 5};
    reverse_iterator<int*> it(samples + 5);

    EXPECT_EQ(it[0], 5);
    EXPECT_EQ(it[4], 1);
    EXPECT_EQ(*(it + 2), 3);

    it += 3;
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(it.base(), samples + 2);
}

TEST(ReverseIteratorTest, ArithmeticTowardsTheBack) {
    int samples[5] = {1, 2, 3, 4, 5};
    reverse_iterator<int*> it(samples + 3);

    ASSERT_EQ(*it, 3);
    EXPECT_EQ(it[0], 3);
    EXPECT_EQ(it[1], 2);
    EXPECT_EQ(*(it - 1), 4);

    it -= 1;
    EXPECT_EQ(*it, 4);
    EXPECT_EQ(it.base(), samples + 4);
}

TEST(ReverseIteratorTest, BaseReturnsUnderlyingIterator) {
    int samples[3] = {1, 2, 3};
    reverse_iterator<int*> it(samples + 2);

    EXPECT_EQ(it.base(), samples + 2);
}

TEST(ReverseIteratorTest, MakeReverseIteratorHelper) {
    int samples[3] = {1, 2, 3};
    auto it = make_reverse_iterator(samples + 3);

    EXPECT_EQ(*it, 3);
    ++it;
    EXPECT_EQ(*it, 2);
}

TEST(ReverseIteratorTest, ComparisonOperators) {
    int samples[4] = {1, 2, 3, 4};
    auto first = make_reverse_iterator(samples + 4);
    auto second = make_reverse_iterator(samples + 3);

    EXPECT_TRUE(first == first);
    EXPECT_TRUE(first != second);
    EXPECT_TRUE(first < second);
}

TEST(ReverseIteratorTest, IteratorDifference) {
    int samples[5] = {1, 2, 3, 4, 5};
    auto first = make_reverse_iterator(samples + 5);
    auto last = make_reverse_iterator(samples);

    EXPECT_EQ(last - first, 5);
    EXPECT_EQ(first - last, -5);
}

TEST(ReverseIteratorTest, TraitsMirrorBaseIterator) {
    static_assert(is_same_v<iter_value_t<reverse_iterator<int*>>, int>, "value type");
    static_assert(is_same_v<iter_reference_t<reverse_iterator<int*>>, int&>, "reference type");
    static_assert(is_same_v<iter_pointer_t<reverse_iterator<int*>>, int*>, "pointer type");
}

TEST(ReverseIteratorTest, WorksWithContainerIterators) {
    vector<int> vec = {10, 20, 30};
    auto first = make_reverse_iterator(vec.end());

    EXPECT_EQ(*first, 30);
    ++first;
    EXPECT_EQ(*first, 20);
}

TEST(ReverseIteratorTest, ConstConversionPreservesReversedDistanceAndArrow) {
    pair<int, int> source[]{{1, 2}, {3, 4}};
    const auto mutable_first = make_reverse_iterator(source + 2);
    const reverse_iterator<const pair<int, int>*> const_first(mutable_first);
    const reverse_iterator<const pair<int, int>*> const_end(source);
    auto reassigned = const_end;
    reassigned = mutable_first;
    EXPECT_EQ(reassigned, const_first);
    EXPECT_EQ(const_first, mutable_first);
    EXPECT_EQ(const_first.operator->(), &source[1]);
    EXPECT_EQ(const_first->second, 4);
    EXPECT_EQ(const_end - mutable_first, 2);
    EXPECT_EQ(mutable_first - const_end, -2);
    EXPECT_TRUE(const_first < const_end);
}
