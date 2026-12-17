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

TEST(CoreExpectedTest, ValueOrErrorOrAndSwapCoverAllBranches) {
    expected<int, int> value(5);
    expected<int, int> error(unexpect, 9);
    expected<int, int> assigned_value(1);
    assigned_value = 2;
    ASSERT_TRUE(assigned_value);
    EXPECT_EQ(*assigned_value, 2);
    EXPECT_EQ(value.value_or(1), 5);
    expected<int, int> value_move(6);
    EXPECT_EQ(move(value_move).value_or(1), 6);
    EXPECT_EQ(error.error_or(-1), 9);
    expected<int, int> error_move(unexpect, 10);
    EXPECT_EQ(move(error_move).error_or(-1), 10);
    EXPECT_EQ(value.error_or(-1), -1);
    expected<int, int> value_move2(8);
    EXPECT_EQ(move(value_move2).error_or(-1), -1);

    expected<int, int> left(1);
    expected<int, int> right(2);
    left.swap(right);
    EXPECT_EQ(*left, 2);
    EXPECT_EQ(*right, 1);
    expected<int, int> first_error(unexpect, 3);
    expected<int, int> second_error(unexpect, 4);
    first_error.swap(second_error);
    EXPECT_EQ(first_error.error(), 4);
    EXPECT_EQ(second_error.error(), 3);
}

TEST(CoreExpectedTest, InPlaceAndMonadicValueBranches) {
    expected<int, int> in_place(inplace_construct_tag{}, 12);
    ASSERT_TRUE(in_place);
    EXPECT_EQ(*in_place, 12);
    int calls = 0;
    auto mapped = in_place.transform_error([&calls](const int code) {
        ++calls;
        return code;
    });
    ASSERT_TRUE(mapped);
    EXPECT_EQ(*mapped, 12);
    EXPECT_EQ(calls, 0);
    auto recovered = in_place.or_else([&calls](const int code) {
        ++calls;
        return expected<int, int>(code);
    });
    ASSERT_TRUE(recovered);
    EXPECT_EQ(*recovered, 12);
    EXPECT_EQ(calls, 0);
    auto transformed = in_place.transform([](int value) { return value * 3; });
    ASSERT_TRUE(transformed);
    EXPECT_EQ(*transformed, 36);
}

TEST(CoreExpectedTest, VoidExpectedCopiesMovesAndAssigns) {
    expected<void, int> success;
    expected<void, int> error(unexpect, 5);
    expected<void, int> copied_success(success);
    expected<void, int> copied_error(error);
    EXPECT_TRUE(copied_success);
    ASSERT_FALSE(copied_error);
    EXPECT_EQ(copied_error.error(), 5);
    expected<void, int> moved_error(static_cast<expected<void, int>&&>(error));
    ASSERT_FALSE(moved_error);
    EXPECT_EQ(moved_error.error(), 5);
    expected<void, int> target;
    target = copied_error;
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), 5);
    target = copied_success;
    EXPECT_TRUE(target);
    target = static_cast<expected<void, int>&&>(moved_error);
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), 5);
    target = neforce::unexpected<int>(7);
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), 7);
    target = expected<void, int>();
    EXPECT_TRUE(target);
}
