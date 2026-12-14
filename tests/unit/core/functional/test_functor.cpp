#include <NeForce/core/functional/functor.hpp>
#include <NeForce/core/utility/pair.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFunctorTest, TypedArithmeticPreservesNegativeAndZeroResults) {
    EXPECT_EQ(plus<int>{}(-4, 4), 0);
    EXPECT_EQ(minus<int>{}(-4, 3), -7);
    EXPECT_EQ(multiplies<int>{}(-4, 0), 0);
    EXPECT_EQ(divides<int>{}(-7, 3), -2);
    EXPECT_EQ(modulus<int>{}(-7, 3), -1);
    EXPECT_EQ(negate<int>{}(-4), 4);
}

TEST(CoreFunctorTest, TransparentArithmeticUsesMixedOperandTypes) {
    static_assert(is_same_v<decltype(plus<void>{}(1, 0.5)), double>);
    EXPECT_DOUBLE_EQ(plus<void>{}(1, 0.5), 1.5);
    EXPECT_DOUBLE_EQ(minus<void>{}(1, 2.5), -1.5);
    EXPECT_DOUBLE_EQ(multiplies<void>{}(2, -0.5), -1.0);
    EXPECT_DOUBLE_EQ(divides<void>{}(1, 4.0), 0.25);
    EXPECT_EQ(modulus<void>{}(15L, 4), 3L);
    EXPECT_DOUBLE_EQ(negate<void>{}(-0.5), 0.5);
}

TEST(CoreFunctorTest, ComparisonsDistinguishEqualityFromStrictOrdering) {
    EXPECT_TRUE(equal_to<int>{}(0, 0));
    EXPECT_TRUE(not_equal_to<void>{}(0, 0.5));
    EXPECT_FALSE(greater<int>{}(-1, -1));
    EXPECT_FALSE(less<void>{}(1, 1.0));
    EXPECT_TRUE(greater_equal<void>{}(1.0, 1));
    EXPECT_TRUE(less_equal<int>{}(-1, -1));
    EXPECT_TRUE(less<void>{}(-1, 0.0));
    EXPECT_TRUE(greater<void>{}(0.0, -1));
}

TEST(CoreFunctorTest, ProjectionsReturnReferencesToOriginalFields) {
    pair<int, long> value{2, 8};
    EXPECT_EQ(&select1st<decltype(value)>{}(value), &value.first);
    EXPECT_EQ(&select2nd<decltype(value)>{}(value), &value.second);
    auto&& alias = identity<int>{}(value.first);
    alias = -8;
    EXPECT_EQ(value.first, -8);
    const auto& view = value;
    static_assert(is_same_v<decltype(identity<int>{}(view.first)), const int&>);
    static_assert(is_same_v<decltype(identity<int>{}(0)), int&&>);
}
