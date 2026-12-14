#include <NeForce/core/utility/integer_sequence.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(IntegerSequenceTest, EmptySingletonAndGeneratedSequencesHaveExactTypes) {
    static_assert(is_same_v<make_index_sequence<0>, index_sequence<>>);
    static_assert(is_same_v<make_index_sequence<1>, index_sequence<0>>);
    static_assert(is_same_v<make_index_sequence<5>, index_sequence<0, 1, 2, 3, 4>>);
    static_assert(is_same_v<make_integer_sequence<short, 3>, integer_sequence<short, 0, 1, 2>>);
    static_assert(is_same_v<index_sequence_for<int, int&, void>, index_sequence<0, 1, 2>>);
    static_assert(is_same_v<build_index_tuple_t<0>, index_tuple<>>);
    static_assert(is_same_v<build_index_tuple_t<3>, index_tuple<0, 1, 2>>);
    using values = integer_sequence<int, -5, 0, 9, 9>;
    EXPECT_EQ(values::size(), 4u);
    EXPECT_EQ(make_index_sequence<129>::size(), 129u);
}
