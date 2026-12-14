#include <NeForce/core/iterator/insert_iterator.hpp>
#include <NeForce/core/container/deque.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BackInsertIteratorTest, AppendsToContainer) {
    vector<int> vec;
    auto inserter = make_back_inserter(vec);

    inserter = 1;
    inserter = 2;
    inserter = 3;

    ASSERT_EQ(vec.size(), 3U);
    EXPECT_EQ(vec[0], 1);
    EXPECT_EQ(vec[1], 2);
    EXPECT_EQ(vec[2], 3);
}

TEST(BackInsertIteratorTest, DereferenceAndIncrementAreNoOps) {
    vector<int> vec;
    auto inserter = make_back_inserter(vec);

    *inserter = 5;
    ++inserter;
    inserter++;
    *inserter = 6;

    ASSERT_EQ(vec.size(), 2U);
    EXPECT_EQ(vec[0], 5);
    EXPECT_EQ(vec[1], 6);
}

TEST(BackInsertIteratorTest, MovesValuesIntoContainer) {
    vector<string> vec;
    auto inserter = make_back_inserter(vec);

    string value = "moved";
    inserter = _NEFORCE move(value);

    ASSERT_EQ(vec.size(), 1U);
    EXPECT_EQ(vec[0], "moved");
}

TEST(BackInsertIteratorTest, CategoryIsOutput) {
    static_assert(is_same_v<back_insert_iterator<vector<int>>::iterator_category, output_iterator_tag>,
                  "back inserter is an output iterator");
    static_assert(is_same_v<back_insert_iterator<vector<int>>::value_type, void>, "output iterators have void value");
}

TEST(FrontInsertIteratorTest, PrependsToContainer) {
    deque<int> values = {3};
    auto inserter = make_front_inserter(values);

    inserter = 2;
    inserter = 1;

    ASSERT_EQ(values.size(), 3U);
    EXPECT_EQ(values[0], 1);
    EXPECT_EQ(values[1], 2);
    EXPECT_EQ(values[2], 3);
}

TEST(FrontInsertIteratorTest, DereferenceAndIncrementAreNoOps) {
    deque<int> values;
    auto inserter = make_front_inserter(values);

    *inserter = 1;
    ++inserter;
    inserter++;
    *inserter = 2;

    ASSERT_EQ(values.size(), 2U);
    EXPECT_EQ(values[0], 2);
    EXPECT_EQ(values[1], 1);
}

TEST(FrontInsertIteratorTest, CategoryIsOutput) {
    static_assert(is_same_v<front_insert_iterator<deque<int>>::iterator_category, output_iterator_tag>,
                  "front inserter is an output iterator");
}

TEST(InsertIteratorTest, InsertsAtPosition) {
    vector<int> vec = {1, 2, 3};
    auto inserter = make_inserter(vec, vec.begin() + 1);

    inserter = 9;
    inserter = 8;

    ASSERT_EQ(vec.size(), 5U);
    EXPECT_EQ(vec[0], 1);
    EXPECT_EQ(vec[1], 9);
    EXPECT_EQ(vec[2], 8);
    EXPECT_EQ(vec[3], 2);
    EXPECT_EQ(vec[4], 3);
}

TEST(InsertIteratorTest, InsertingAtEndAppends) {
    vector<int> vec = {1, 2};
    auto inserter = make_inserter(vec, vec.end());

    inserter = 3;

    ASSERT_EQ(vec.size(), 3U);
    EXPECT_EQ(vec[2], 3);
}

TEST(InsertIteratorTest, InsertionCursorSurvivesCapacityChanges) {
    vector<int> values{1, 2};
    auto inserter = make_inserter(values, values.begin() + 1);
    const auto old_capacity = values.capacity();
    for (int value = 1; static_cast<size_t>(value) <= old_capacity + 1; ++value) {
        *inserter = -value;
    }
    ASSERT_GT(values.capacity(), old_capacity);
    ASSERT_EQ(values.size(), old_capacity + 3);
    EXPECT_EQ(values.front(), 1);
    EXPECT_EQ(values.back(), 2);
    for (size_t index = 1; index <= old_capacity + 1; ++index) {
        EXPECT_EQ(values[index], -static_cast<int>(index));
    }
}

TEST(InsertIteratorTest, DereferenceAndIncrementAreNoOps) {
    vector<int> vec = {1};
    auto inserter = make_inserter(vec, vec.begin());

    *inserter = 0;
    ++inserter;
    inserter++;
    *inserter = 7;

    ASSERT_EQ(vec.size(), 3U);
    EXPECT_EQ(vec[0], 0);
    EXPECT_EQ(vec[1], 7);
    EXPECT_EQ(vec[2], 1);
}

TEST(InsertIteratorTest, CategoryIsOutput) {
    static_assert(is_same_v<insert_iterator<vector<int>>::iterator_category, output_iterator_tag>,
                  "insert iterator is an output iterator");
    static_assert(is_same_v<insert_iterator<vector<int>>::difference_type, ptrdiff_t>, "difference type is ptrdiff_t");
}

TEST(InsertIteratorTest, AllInsertIteratorsShareOutputTraits) {
    static_assert(is_same_v<back_insert_iterator<vector<int>>::pointer, void>, "back inserter pointer is void");
    static_assert(is_same_v<front_insert_iterator<deque<int>>::reference, void>, "front inserter reference is void");
    static_assert(is_same_v<insert_iterator<vector<int>>::value_type, void>, "insert iterator value type is void");
}
