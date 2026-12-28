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

using expected_int = expected<int, int>;
using expected_long = expected<long, long>;
using expected_void = expected<void, int>;
using expected_cstr = expected<int, const char*>;
using expected_void_cstr = expected<void, const char*>;

TEST(CoreExpectedTest, UnexpectedAccessSwapAndComparisonCoverAllQualifiers) {
    unexpected<int> first(11);
    const unexpected<int>& const_first = first;
    EXPECT_EQ(first.error(), 11);
    EXPECT_EQ(const_first.error(), 11);
    first.error() = 12;
    EXPECT_EQ(first.error(), 12);
    EXPECT_EQ(static_cast<const unexpected<int>&&>(const_first).error(), 12);
    EXPECT_EQ(static_cast<unexpected<int>&&>(unexpected<int>(13)).error(), 13);

    unexpected<int> second(20);
    first.swap(second);
    EXPECT_EQ(first.error(), 20);
    EXPECT_EQ(second.error(), 12);
    EXPECT_TRUE(first == unexpected<int>(20));
    EXPECT_FALSE(first == second);
}

TEST(CoreExpectedTest, CopyMoveAndConvertingConstructorsCoverBothStates) {
    expected_int value(4);
    expected_int value_copy(value);
    ASSERT_TRUE(value_copy);
    EXPECT_EQ(*value_copy, 4);

    expected_int error(unexpect, 9);
    expected_int error_copy(error);
    ASSERT_FALSE(error_copy);
    EXPECT_EQ(error_copy.error(), 9);

    expected_int value_moved(move(value));
    ASSERT_TRUE(value_moved);
    EXPECT_EQ(*value_moved, 4);
    expected_int error_moved(move(error));
    ASSERT_FALSE(error_moved);
    EXPECT_EQ(error_moved.error(), 9);

    const expected_int const_value(5);
    expected_long converted_value(const_value);
    ASSERT_TRUE(converted_value);
    EXPECT_EQ(*converted_value, 5L);
    const expected_int const_error(unexpect, 10);
    expected_long converted_error(const_error);
    ASSERT_FALSE(converted_error);
    EXPECT_EQ(converted_error.error(), 10L);

    expected_int mutable_value(6);
    expected_long moved_value(move(mutable_value));
    ASSERT_TRUE(moved_value);
    EXPECT_EQ(*moved_value, 6L);
    expected_int mutable_error(unexpect, 11);
    expected_long moved_error(move(mutable_error));
    ASSERT_FALSE(moved_error);
    EXPECT_EQ(moved_error.error(), 11L);

    unexpected<int> unex(7);
    expected_int implicit_const(unex);
    ASSERT_FALSE(implicit_const);
    EXPECT_EQ(implicit_const.error(), 7);
    expected_int implicit_move(unexpected<int>(8));
    ASSERT_FALSE(implicit_move);
    EXPECT_EQ(implicit_move.error(), 8);
}

TEST(CoreExpectedTest, ValueOrRvalueAndVoidEmplaceCoverRemainingBranches) {
    expected_int error(unexpect, 9);
    EXPECT_EQ(move(error).value_or(4), 4);
    expected_void value;
    value.emplace();
    EXPECT_TRUE(value);
    expected_void other_error(unexpect, 10);
    other_error.emplace();
    EXPECT_TRUE(other_error);
}

TEST(CoreExpectedTest, EmplaceCoversValueAndErrorStorage) {
    expected_int value(1);
    EXPECT_EQ(value.emplace(2), 2);
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, 2);

    expected_int error(unexpect, 3);
    EXPECT_EQ(error.emplace(4), 4);
    ASSERT_TRUE(error);
    EXPECT_EQ(*error, 4);
}

TEST(CoreExpectedTest, DereferenceAndErrorQualifiersCoverAllStates) {
    expected_int value(10);
    const expected_int& const_value = value;
    EXPECT_EQ(*const_value.operator->(), 10);
    EXPECT_EQ(*value.operator->(), 10);
    EXPECT_EQ(*const_value, 10);
    EXPECT_EQ(*value, 10);
    const expected_int const_rvalue(12);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_rvalue), 12);
    EXPECT_EQ(*static_cast<expected_int&&>(expected_int(13)), 13);

    expected_int error(unexpect, 20);
    const expected_int& const_error = error;
    EXPECT_EQ(const_error.error(), 20);
    EXPECT_EQ(error.error(), 20);
    EXPECT_EQ(static_cast<const expected_int&&>(const_error).error(), 20);
    EXPECT_EQ(static_cast<expected_int&&>(expected_int(unexpect, 21)).error(), 21);
}

TEST(CoreExpectedTest, StringErrorValueCoversAllQualifiersAndFailure) {
    const expected_cstr const_value(5);
    EXPECT_EQ(const_value.value(), 5);
    expected_cstr value(6);
    EXPECT_EQ(value.value(), 6);
    const expected_cstr const_rvalue(7);
    EXPECT_EQ(static_cast<const expected_cstr&&>(const_rvalue).value(), 7);
    expected_cstr rvalue(8);
    EXPECT_EQ(static_cast<expected_cstr&&>(rvalue).value(), 8);

    const expected_cstr const_error(unexpect, "error");
    EXPECT_THROW(const_error.value(), expected_exception);
    expected_cstr error(unexpect, "error");
    EXPECT_THROW(error.value(), expected_exception);
    const expected_cstr const_rvalue_error(unexpect, "error");
    EXPECT_THROW(static_cast<const expected_cstr&&>(const_rvalue_error).value(), expected_exception);
    expected_cstr rvalue_error(unexpect, "error");
    EXPECT_THROW(static_cast<expected_cstr&&>(rvalue_error).value(), expected_exception);
}

TEST(CoreExpectedTest, StringErrorVoidValueCoversAllQualifiersAndFailure) {
    const expected_void_cstr const_value;
    EXPECT_NO_THROW(const_value.value());
    expected_void_cstr value;
    EXPECT_NO_THROW(value.value());
    expected_void_cstr rvalue;
    EXPECT_NO_THROW(static_cast<expected_void_cstr&&>(rvalue).value());

    const expected_void_cstr const_error(unexpect, "error");
    EXPECT_THROW(const_error.value(), expected_exception);
    expected_void_cstr error(unexpect, "error");
    EXPECT_THROW(error.value(), expected_exception);
    expected_void_cstr rvalue_error(unexpect, "error");
    EXPECT_THROW(static_cast<expected_void_cstr&&>(rvalue_error).value(), expected_exception);
}

TEST(CoreExpectedTest, MonadicOperatorsCoverConstAndRvalueQualifiers) {
    expected_int lvalue_value(2);
    expected_int lvalue_error(unexpect, 3);
    EXPECT_EQ(*lvalue_value.transform([](int& x) { return x + 1; }), 3);
    EXPECT_EQ(lvalue_error.transform([](int& x) { return x + 1; }).error(), 3);
    const expected_int const_value(2);
    const expected_int const_error(unexpect, 3);
    EXPECT_EQ(*const_value.and_then([](const int& x) { return expected_int(x + 1); }), 3);
    EXPECT_EQ(const_error.and_then([](const int& x) { return expected_int(x); }).error(), 3);
    expected_int moved_value(4);
    expected_int moved_error(unexpect, 5);
    EXPECT_EQ(*move(moved_value).and_then([](int&& x) { return expected_int(x + 2); }), 6);
    EXPECT_EQ(move(moved_error).and_then([](int&& x) { return expected_int(x); }).error(), 5);
    const expected_int const_move_value(7);
    const expected_int const_move_error(unexpect, 8);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_move_value)
                       .and_then([](const int&& x) { return expected_int(x + 3); }),
              10);
    EXPECT_EQ(static_cast<const expected_int&&>(const_move_error)
                      .and_then([](const int&& x) { return expected_int(x); })
                      .error(),
              8);

    EXPECT_EQ(*const_value.or_else([](const int& x) { return expected_int(x); }), 2);
    EXPECT_EQ(*const_error.or_else([](const int& x) { return expected_int(x + 1); }), 4);
    expected_int move_or_value(9);
    expected_int move_or_error(unexpect, 10);
    EXPECT_EQ(*move(move_or_value).or_else([](int&& x) { return expected_int(x); }), 9);
    EXPECT_EQ(*move(move_or_error).or_else([](int&& x) { return expected_int(x + 1); }), 11);
    const expected_int const_move_or_value(12);
    const expected_int const_move_or_error(unexpect, 13);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_move_or_value)
                       .or_else([](const int&& x) { return expected_int(x); }),
              12);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_move_or_error)
                       .or_else([](const int&& x) { return expected_int(x + 1); }),
              14);

    EXPECT_EQ(*const_value.transform([](const int& x) { return x + 1; }), 3);
    EXPECT_EQ(const_error.transform([](const int& x) { return x + 1; }).error(), 3);
    expected_int move_transform_value(14);
    expected_int move_transform_error(unexpect, 15);
    EXPECT_EQ(*move(move_transform_value).transform([](int&& x) { return x + 1; }), 15);
    EXPECT_EQ(move(move_transform_error).transform([](int&& x) { return x + 1; }).error(), 15);
    const expected_int const_move_transform_value(16);
    const expected_int const_move_transform_error(unexpect, 17);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_move_transform_value)
                       .transform([](const int&& x) { return x + 1; }),
              17);
    EXPECT_EQ(static_cast<const expected_int&&>(const_move_transform_error)
                      .transform([](const int&& x) { return x + 1; })
                      .error(),
              17);

    EXPECT_EQ(*const_value.transform_error([](const int& x) { return x + 1; }), 2);
    EXPECT_EQ(const_error.transform_error([](const int& x) { return x + 1; }).error(), 4);
    expected_int move_error_transform_value(18);
    expected_int move_error_transform_error(unexpect, 19);
    EXPECT_EQ(*move(move_error_transform_value).transform_error([](int&& x) { return x + 1; }), 18);
    EXPECT_EQ(move(move_error_transform_error).transform_error([](int&& x) { return x + 1; }).error(), 20);
    const expected_int const_move_error_transform_value(21);
    const expected_int const_move_error_transform_error(unexpect, 22);
    EXPECT_EQ(*static_cast<const expected_int&&>(const_move_error_transform_value)
                       .transform_error([](const int&& x) { return x + 1; }),
              21);
    EXPECT_EQ(static_cast<const expected_int&&>(const_move_error_transform_error)
                      .transform_error([](const int&& x) { return x + 1; })
                      .error(),
              23);
}

TEST(CoreExpectedTest, EqualityOperatorsCoverValueErrorAndUnexpected) {
    expected_int value(5);
    expected_int same_value(5);
    expected_int other_value(6);
    expected_int error(unexpect, 7);
    expected_int same_error(unexpect, 7);
    expected_int other_error(unexpect, 8);
    EXPECT_TRUE(value.operator==(same_value));
    EXPECT_FALSE(value.operator==(other_value));
    EXPECT_FALSE(value.operator==(error));
    EXPECT_TRUE(error.operator==(same_error));
    EXPECT_FALSE(error.operator==(other_error));
    EXPECT_FALSE(error.operator==(value));
    EXPECT_TRUE(value == 5);
    EXPECT_FALSE(value == 6);
    EXPECT_FALSE(error == 7);
    EXPECT_TRUE(error == unexpected<int>(7));
    EXPECT_FALSE(error == unexpected<int>(8));
    EXPECT_FALSE(value == unexpected<int>(5));
}

TEST(CoreExpectedTest, VoidExpectedQualifiersAndSwapsCoverBothStates) {
    expected_void value;
    expected_void error(unexpect, 4);
    const expected_void& const_error = error;
    EXPECT_EQ(const_error.error(), 4);
    EXPECT_EQ(error.error(), 4);
    EXPECT_EQ(static_cast<const expected_void&&>(const_error).error(), 4);
    EXPECT_EQ(static_cast<expected_void&&>(expected_void(unexpect, 7)).error(), 7);

    EXPECT_EQ(value.error_or(10), 10);
    EXPECT_EQ(move(value).error_or(11), 11);
    EXPECT_EQ(error.error_or(12), 4);
    expected_void moved_error(unexpect, 13);
    EXPECT_EQ(move(moved_error).error_or(14), 13);

    expected_void left_value;
    expected_void right_value;
    left_value.swap(right_value);
    EXPECT_TRUE(left_value);
    EXPECT_TRUE(right_value);
    expected_void left_error(unexpect, 15);
    expected_void right_error(unexpect, 16);
    left_error.swap(right_error);
    EXPECT_EQ(left_error.error(), 16);
    EXPECT_EQ(right_error.error(), 15);
    expected_void mixed_value;
    expected_void mixed_error(unexpect, 17);
    mixed_value.swap(mixed_error);
    EXPECT_FALSE(mixed_value);
    EXPECT_TRUE(mixed_error);
    EXPECT_EQ(mixed_value.error(), 17);
    mixed_value.swap(mixed_error);
    EXPECT_TRUE(mixed_value);
    EXPECT_FALSE(mixed_error);
    EXPECT_EQ(mixed_error.error(), 17);
}

TEST(CoreExpectedTest, VoidExpectedMonadicOperatorsCoverAllQualifiers) {
    const expected_void const_value;
    const expected_void const_error(unexpect, 2);
    EXPECT_TRUE(const_value.and_then([] { return expected_void(); }));
    EXPECT_FALSE(const_value.and_then([] { return expected_void(unexpect, 1); }));
    EXPECT_EQ(const_error.and_then([] { return expected_void(); }).error(), 2);
    EXPECT_TRUE(const_value.or_else([](const int& x) { return expected_void(unexpect, x); }));
    EXPECT_EQ(const_error.or_else([](const int& x) { return expected_void(unexpect, x + 1); }).error(), 3);
    auto const_transformed = const_value.transform([] { return 3; });
    ASSERT_TRUE(const_transformed);
    EXPECT_EQ(*const_transformed, 3);
    EXPECT_EQ(const_error.transform([] { return 0; }).error(), 2);
    EXPECT_TRUE(const_value.transform_error([](const int& x) { return x + 1; }));
    EXPECT_EQ(const_error.transform_error([](const int& x) { return x + 1; }).error(), 3);

    expected_void mutable_value;
    expected_void mutable_error(unexpect, 4);
    EXPECT_TRUE(mutable_value.and_then([] { return expected_void(); }));
    EXPECT_EQ(mutable_error.and_then([] { return expected_void(); }).error(), 4);
    EXPECT_TRUE(mutable_value.or_else([](int& x) { return expected_void(unexpect, x); }));
    EXPECT_EQ(mutable_error.or_else([](int& x) { return expected_void(unexpect, x + 1); }).error(), 5);
    auto mutable_transformed = mutable_value.transform([] { return 6; });
    ASSERT_TRUE(mutable_transformed);
    EXPECT_EQ(*mutable_transformed, 6);
    EXPECT_EQ(mutable_error.transform([] { return 0; }).error(), 4);
    EXPECT_TRUE(mutable_value.transform_error([](int& x) { return x + 1; }));
    EXPECT_EQ(mutable_error.transform_error([](int& x) { return x + 1; }).error(), 5);

    expected_void moved_value;
    expected_void moved_error(unexpect, 6);
    EXPECT_TRUE(move(moved_value).and_then([] { return expected_void(); }));
    EXPECT_EQ(move(moved_error).and_then([] { return expected_void(); }).error(), 6);
    EXPECT_TRUE(move(moved_value).or_else([](int&& x) { return expected_void(unexpect, x); }));
    EXPECT_EQ(move(moved_error).or_else([](int&& x) { return expected_void(unexpect, x + 1); }).error(), 7);
    auto moved_transformed = move(moved_value).transform([] { return 8; });
    ASSERT_TRUE(moved_transformed);
    EXPECT_EQ(*moved_transformed, 8);
    EXPECT_EQ(move(moved_error).transform([] { return 0; }).error(), 6);
    EXPECT_TRUE(move(moved_value).transform_error([](int&& x) { return x + 1; }));
    EXPECT_EQ(move(moved_error).transform_error([](int&& x) { return x + 1; }).error(), 7);

    const expected_void const_move_value;
    const expected_void const_move_error(unexpect, 8);
    EXPECT_TRUE(static_cast<const expected_void&&>(const_move_value).and_then([] {
        return expected_void();
    }));
    EXPECT_EQ(static_cast<const expected_void&&>(const_move_error)
                      .and_then([] { return expected_void(); })
                      .error(),
              8);
    EXPECT_TRUE(static_cast<const expected_void&&>(const_move_value)
                        .or_else([](const int&& x) { return expected_void(unexpect, x); }));
    EXPECT_EQ(static_cast<const expected_void&&>(const_move_error)
                      .or_else([](const int&& x) { return expected_void(unexpect, x + 1); })
                      .error(),
              9);
    auto const_moved_transformed = static_cast<const expected_void&&>(const_move_value).transform([] {
        return 10;
    });
    ASSERT_TRUE(const_moved_transformed);
    EXPECT_EQ(*const_moved_transformed, 10);
    EXPECT_EQ(static_cast<const expected_void&&>(const_move_error)
                      .transform([] { return 0; })
                      .error(),
              8);
    EXPECT_TRUE(static_cast<const expected_void&&>(const_move_value).transform_error([](const int&& x) {
        return x + 1;
    }));
    EXPECT_EQ(static_cast<const expected_void&&>(const_move_error)
                      .transform_error([](const int&& x) { return x + 1; })
                      .error(),
              9);
}

TEST(CoreExpectedTest, VoidExpectedConversionsAndEqualityCoverBothStates) {
    const expected<void, long> source_value;
    expected_void converted_copied_value(source_value);
    EXPECT_TRUE(converted_copied_value);
    const expected<void, long> source_error(unexpect, 5L);
    expected_void converted_copied_error(source_error);
    EXPECT_FALSE(converted_copied_error);
    EXPECT_EQ(converted_copied_error.error(), 5);
    expected<void, long> mutable_value;
    expected_void converted_moved_value(move(mutable_value));
    EXPECT_TRUE(converted_moved_value);
    expected<void, long> mutable_error(unexpect, 6L);
    expected_void converted_moved_error(move(mutable_error));
    EXPECT_FALSE(converted_moved_error);
    EXPECT_EQ(converted_moved_error.error(), 6);
    unexpected<long> unexpected_value(7L);
    expected<void, long> unexpected_copied(unexpected_value);
    EXPECT_EQ(unexpected_copied.error(), 7L);
    expected<void, long> unexpected_moved(unexpected<long>(8L));
    EXPECT_EQ(unexpected_moved.error(), 8L);

    expected_void value;
    expected_void same_value;
    expected_void error(unexpect, 9);
    expected_void same_error(unexpect, 9);
    expected_void other_error(unexpect, 10);
    EXPECT_TRUE(value.operator==(same_value));
    EXPECT_FALSE(value.operator==(error));
    EXPECT_TRUE(error.operator==(same_error));
    EXPECT_FALSE(error.operator==(other_error));
    EXPECT_FALSE(error.operator==(value));
    EXPECT_TRUE(error == unexpected<int>(9));
    EXPECT_FALSE(error == unexpected<int>(10));
    EXPECT_FALSE(value == unexpected<int>(9));
}

TEST(CoreExpectedTest, MoveAssignmentAndVoidMoveCoverEveryState) {
    expected_int value_source(25);
    expected_int value_target(1);
    value_target = move(value_source);
    ASSERT_TRUE(value_target);
    EXPECT_EQ(*value_target, 25);

    expected_int error_source(unexpect, 26);
    expected_int error_target(2);
    error_target = move(error_source);
    ASSERT_FALSE(error_target);
    EXPECT_EQ(error_target.error(), 26);

    expected_void success_source;
    expected_void moved_success(move(success_source));
    EXPECT_TRUE(moved_success);
}

TEST(CoreExpectedTest, ValueFailureExceptionCloneCoversExceptionFactoryPath) {
    const expected_cstr error(unexpect, "error");
    try {
        (void) error.value();
        FAIL();
    } catch (const exception& caught) {
        auto* copy = caught.clone();
        ASSERT_NE(copy, nullptr);
        delete copy;
    }
}
