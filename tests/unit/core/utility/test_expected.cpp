#include <NeForce/core/utility/expected.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreExpectedTest, AssignmentTransitionsBetweenValueAndError) {
    expected<int, int> result;
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, 0);
    result = neforce::unexpected<int>(-1);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), -1);
    EXPECT_EQ(result.value_or(42), 42);
    result = neforce::unexpected<int>(-2);
    EXPECT_EQ(result.error(), -2);
    result = 19;
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, 19);
    EXPECT_EQ(result.error_or(-3), -3);
}

TEST(CoreExpectedTest, MixedStateSwapPreservesBothPayloads) {
    expected<int, int> value(5);
    expected<int, int> error(unexpect, -7);
    value.swap(error);
    ASSERT_FALSE(value);
    ASSERT_TRUE(error);
    EXPECT_EQ(value.error(), -7);
    EXPECT_EQ(*error, 5);
    value.swap(error);
    ASSERT_TRUE(value);
    ASSERT_FALSE(error);
    EXPECT_EQ(*value, 5);
    EXPECT_EQ(error.error(), -7);
}

TEST(CoreExpectedTest, MonadicOperationsCallOnlyTheActiveBranch) {
    expected<int, int> value(6);
    expected<int, int> error(unexpect, 17);
    int calls = 0;
    auto multiply = [&calls](int number) {
        ++calls;
        return expected<int, int>(number * 2);
    };
    auto success = value.and_then(multiply);
    auto failure = error.and_then(multiply);
    ASSERT_TRUE(success);
    ASSERT_FALSE(failure);
    EXPECT_EQ(*success, 12);
    EXPECT_EQ(failure.error(), 17);
    EXPECT_EQ(calls, 1);
    auto mapped = error.transform_error([](int code) { return -code; });
    ASSERT_FALSE(mapped);
    EXPECT_EQ(mapped.error(), -17);
    auto recovered = error.or_else([](int code) { return expected<int, int>(code + 1); });
    ASSERT_TRUE(recovered);
    EXPECT_EQ(*recovered, 18);
}

TEST(CoreExpectedTest, VoidSuccessCanBeRestoredAfterError) {
    expected<void, int> result;
    EXPECT_TRUE(result);
    result = neforce::unexpected<int>(8);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), 8);
    auto converted = result.transform([] { return 42; });
    ASSERT_FALSE(converted);
    EXPECT_EQ(converted.error(), 8);
    result.emplace();
    ASSERT_TRUE(result);
    auto success = result.transform([] { return 42; });
    ASSERT_TRUE(success);
    EXPECT_EQ(*success, 42);
}
