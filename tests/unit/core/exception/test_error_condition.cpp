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

TEST(ErrorConditionTest, ErrcComparisonOperators) {
    const error_condition exists(errc::file_exists);
    const error_condition io(errc::io_error);
    EXPECT_TRUE(exists == errc::file_exists);
    EXPECT_FALSE(exists != errc::file_exists);
    EXPECT_FALSE(io == errc::file_exists);
    EXPECT_TRUE(io != errc::file_exists);
    EXPECT_TRUE(errc::file_exists == exists);
    EXPECT_FALSE(errc::file_exists != exists);
    EXPECT_FALSE(errc::file_exists == io);
    EXPECT_TRUE(errc::file_exists != io);
}

TEST(ErrorConditionTest, EqualityAndOrderingAcrossCategories) {
    const error_condition generic_zero(0, generic_category());
    const error_condition system_zero(0, system_category());
    EXPECT_FALSE(generic_zero == system_zero);
    EXPECT_TRUE(generic_zero != system_zero);
    EXPECT_FALSE(generic_zero.equal_to(system_zero));

    const bool generic_before_system = generic_category().less_than(system_category());
    EXPECT_EQ(generic_zero.less_than(system_zero), generic_before_system);
    EXPECT_EQ(system_zero.less_than(generic_zero), !generic_before_system);
    EXPECT_FALSE(generic_zero.less_than(generic_zero));

    const error_condition low(1, generic_category());
    const error_condition high(2, generic_category());
    EXPECT_TRUE(low.less_than(high));
    EXPECT_FALSE(high.less_than(low));
    EXPECT_FALSE(low.less_than(low));
}
