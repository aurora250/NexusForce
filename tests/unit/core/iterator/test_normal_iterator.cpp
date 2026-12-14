#include <NeForce/core/iterator/normal_iterator.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(NormalIteratorTest, DereferenceAndArrow) {
    pair<int, int> items[2] = {{1, 2}, {3, 4}};
    normal_iterator<pair<int, int>*> it(items);

    EXPECT_EQ(it->first, 1);
    EXPECT_EQ((*it).second, 2);
}

TEST(NormalIteratorTest, IncrementAndDecrement) {
    int samples[4] = {1, 2, 3, 4};
    normal_iterator<int*> it(samples);

    EXPECT_EQ(*it, 1);
    EXPECT_EQ(*++it, 2);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(*it, 3);
    EXPECT_EQ(*--it, 2);
    EXPECT_EQ(*it--, 2);
    EXPECT_EQ(*it, 1);
}

TEST(NormalIteratorTest, RandomAccessArithmetic) {
    int samples[5] = {0, 1, 2, 3, 4};
    normal_iterator<int*> it(samples);

    EXPECT_EQ(*(it + 3), 3);
    EXPECT_EQ(*(it - 0), 0);
    EXPECT_EQ(it[4], 4);

    it += 2;
    EXPECT_EQ(*it, 2);
    it -= 1;
    EXPECT_EQ(*it, 1);
}

TEST(NormalIteratorTest, DifferenceBetweenIterators) {
    int samples[6] = {0, 1, 2, 3, 4, 5};
    normal_iterator<int*> first(samples);
    normal_iterator<int*> last(samples + 6);

    EXPECT_EQ(last - first, 6);
    EXPECT_EQ(first - last, -6);
}

TEST(NormalIteratorTest, ComparisonOperators) {
    int samples[3] = {0, 1, 2};
    normal_iterator<int*> first(samples);
    normal_iterator<int*> second(samples + 1);
    normal_iterator<int*> first_again(samples);

    EXPECT_TRUE(first == first_again);
    EXPECT_FALSE(first == second);
    EXPECT_TRUE(first != second);
    EXPECT_TRUE(first < second);
    EXPECT_TRUE(second > first);
    EXPECT_TRUE(first <= first_again);
    EXPECT_TRUE(second >= first);
}

TEST(NormalIteratorTest, CrossConstComparison) {
    int samples[3] = {0, 1, 2};
    normal_iterator<int*> mutable_it(samples);
    normal_iterator<const int*> const_it(samples);

    EXPECT_TRUE(mutable_it == const_it);
    EXPECT_FALSE(mutable_it != const_it);
    EXPECT_TRUE(mutable_it <= const_it);
}

TEST(NormalIteratorTest, ConvertingConstructionAddsConstAndPreservesPosition) {
    using mutable_iterator = normal_iterator<int*>;
    using const_iterator = normal_iterator<const int*>;
    static_assert(is_constructible_v<const_iterator, mutable_iterator>, "const iterator accepts a mutable iterator");
    static_assert(!is_constructible_v<mutable_iterator, const_iterator>, "iterator conversion cannot drop const");
    int samples[2] = {4, 5};
    const mutable_iterator at_last(samples + 1);
    const const_iterator readonly(at_last);
    EXPECT_EQ(*readonly, 5);
    EXPECT_EQ(readonly.base(), samples + 1);
    EXPECT_EQ(readonly - at_last, 0);
    EXPECT_EQ(readonly - mutable_iterator(samples), 1);
    EXPECT_EQ(mutable_iterator(samples) - readonly, -1);
}

TEST(NormalIteratorTest, BaseExposesUnderlyingIterator) {
    int samples[2] = {8, 9};
    normal_iterator<int*> it(samples + 1);
    EXPECT_EQ(it.base(), samples + 1);
}

TEST(NormalIteratorTest, TraitsAreInherited) {
    static_assert(is_same_v<iter_value_t<normal_iterator<int*>>, int>, "value type");
    static_assert(is_same_v<iter_reference_t<normal_iterator<int*>>, int&>, "reference type");
    static_assert(is_same_v<iter_difference_t<normal_iterator<int*>>, ptrdiff_t>, "difference type");
    static_assert(is_same_v<iter_category_t<normal_iterator<int*>>, contiguous_iterator_tag>, "category");
}

TEST(NormalIteratorTest, WorksWithContainerIterators) {
    vector<int> vec = {1, 2, 3, 4};
    normal_iterator<vector<int>::iterator> first(vec.begin());
    normal_iterator<vector<int>::iterator> last(vec.end());

    EXPECT_EQ(last - first, 4);
    EXPECT_EQ(*first, 1);
    EXPECT_EQ(first[3], 4);
}
