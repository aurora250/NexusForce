#include <NeForce/core/exception/error_condition.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ErrorConditionTest, DefaultConstructsToGenericCategory) {
    const error_condition cond;
    EXPECT_EQ(cond.value(), 0);
    EXPECT_FALSE(cond);
    EXPECT_EQ(&cond.category(), &generic_category());
}

TEST(ErrorConditionTest, ConstructFromValueAndCategory) {
    const error_condition cond(9, generic_category());
    EXPECT_EQ(cond.value(), 9);
    EXPECT_EQ(&cond.category(), &generic_category());
}

TEST(ErrorConditionTest, ConstructFromErrc) {
    const error_condition cond(errc::connection_reset);
    EXPECT_EQ(cond.value(), static_cast<int>(errc::connection_reset));
    EXPECT_EQ(&cond.category(), &generic_category());
}

TEST(ErrorConditionTest, MakeErrorConditionFromErrc) {
    const error_condition cond = make_error_condition(errc::timed_out);
    EXPECT_EQ(cond, error_condition(static_cast<int>(errc::timed_out), generic_category()));
}

TEST(ErrorConditionTest, EqualityAndOrdering) {
    const error_condition a(1, generic_category());
    const error_condition b(1, generic_category());
    const error_condition c(2, generic_category());
    EXPECT_EQ(a, b);
    EXPECT_NE(a, c);
    EXPECT_LT(a, c);
    EXPECT_GT(c, a);
}

TEST(ErrorConditionTest, BoolConversion) {
    EXPECT_FALSE(error_condition());
    EXPECT_TRUE(error_condition(1, generic_category()));
}

TEST(ErrorConditionTest, MessageIsNotEmpty) { EXPECT_FALSE(make_error_condition(errc::io_error).message().empty()); }
