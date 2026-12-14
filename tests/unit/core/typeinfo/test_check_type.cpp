#include <NeForce/core/typeinfo/check_type.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CheckTypeTest, PreservesCvAndReferenceQualifiers) {
    const auto unqualified = check_type<int>();
    EXPECT_FALSE(unqualified.empty());
    const auto qualified = check_type<const volatile int*&>();
    EXPECT_TRUE(qualified.contains(unqualified));
    EXPECT_TRUE(qualified.contains("const volatile"));
    EXPECT_TRUE(qualified.contains("*"));
    EXPECT_TRUE(qualified.contains("&"));
    EXPECT_NE(check_type<int&>(), check_type<int&&>());
}

TEST(CheckTypeTest, DistinguishesIncompleteAndNestedArrayBounds) {
    const auto unbounded = check_type<int[]>();
    EXPECT_TRUE(unbounded.contains("[]"));
    EXPECT_FALSE(unbounded.contains("[3]"));
    const auto nested = check_type<int[2][3]>();
    EXPECT_TRUE(nested.contains("[2]"));
    EXPECT_TRUE(nested.contains("[3]"));
    EXPECT_NE(nested, (check_type<int[3][2]>()));
}

TEST(CheckTypeTest, IdentifiesFunctionPointerAndParameterTypes) {
    const auto function = check_type<int(double, char)>();
    const auto pointer = check_type<int (*)(double, char)>();
    EXPECT_TRUE(function.contains(check_type<int>()));
    EXPECT_TRUE(function.contains(check_type<double>()));
    EXPECT_TRUE(function.contains(check_type<char>()));
    EXPECT_TRUE(pointer.contains("*"));
    EXPECT_NE(function, pointer);
}
