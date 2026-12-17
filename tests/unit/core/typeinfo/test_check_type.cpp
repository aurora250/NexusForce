#include <NeForce/core/typeinfo/check_type.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct check_type_probe {
        int member;
    };
} // namespace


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

TEST(CheckTypeTest, CoversComplexDeclaratorsAndQualifiers) {
    const auto const_array = check_type<const int[3]>();
    EXPECT_TRUE(const_array.contains("const"));
    EXPECT_TRUE(const_array.contains("[3]"));
    const auto volatile_array = check_type<volatile int[2]>();
    EXPECT_TRUE(volatile_array.contains("volatile"));
    const auto const_volatile_array = check_type<const volatile int[]>();
    EXPECT_TRUE(const_volatile_array.contains("const volatile"));
    EXPECT_TRUE(const_volatile_array.contains("[]"));
    const auto rvalue_ref = check_type<int&&>();
    EXPECT_TRUE(rvalue_ref.contains("&&"));
    const auto pointer_const = check_type<int* const>();
    EXPECT_TRUE(pointer_const.contains("*"));
    EXPECT_TRUE(pointer_const.contains("const"));
    const auto multiple_params = check_type<void(int, double, char)>();
    EXPECT_TRUE(multiple_params.contains("int"));
    EXPECT_TRUE(multiple_params.contains("double"));
    EXPECT_TRUE(multiple_params.contains("char"));
    const auto no_params = check_type<void()>();
    EXPECT_FALSE(no_params.empty());
    const auto pointer_param = check_type<int(double*)>();
    EXPECT_TRUE(pointer_param.contains("*"));
    EXPECT_TRUE(pointer_param.contains("double"));
    const auto member_ptr = check_type<int check_type_probe::*>();
    EXPECT_TRUE(member_ptr.contains("int"));
    EXPECT_TRUE(member_ptr.contains("*"));
}
