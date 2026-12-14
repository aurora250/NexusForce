#include <NeForce/core/functional/shared_function.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    int plus_one(int x) { return x + 1; }
    int twice(int x) { return x * 2; }
} // namespace


TEST(SharedFunctionTest, IsFunctionAlias) {
    static_assert(is_same_v<shared_function<int(int)>, function<int(int)>>, "shared_function must alias function");
    static_assert(is_copy_constructible_v<shared_function<int(int)>>, "shared_function must be copyable");
}

TEST(SharedFunctionTest, CopiesShareCallableState) {
    shared_function<int(int)> f = &plus_one;
    shared_function<int(int)> copy = f;
    EXPECT_EQ(f(1), 2);
    EXPECT_EQ(copy(2), 3);

    copy = &twice;
    EXPECT_EQ(f(1), 2);
    EXPECT_EQ(copy(1), 2);
}

TEST(SharedFunctionTest, CopiesOwnIndependentMutableState) {
    shared_function<int()> first([value = 0]() mutable { return ++value; });
    auto second = first;
    EXPECT_EQ(first(), 1);
    EXPECT_EQ(second(), 1);
    first = nullptr;
    EXPECT_FALSE(first);
    ASSERT_TRUE(second);
    EXPECT_EQ(second(), 2);
}

TEST(SharedFunctionTest, MoveAndSwapPreserveIndependentCallableStates) {
    shared_function<int()> active([value = 0]() mutable { return ++value; });
    shared_function<int()> empty;
    empty.swap(active);
    EXPECT_FALSE(active);
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty(), 1);
    auto moved = neforce::move(empty);
    EXPECT_FALSE(empty);
    ASSERT_TRUE(moved);
    EXPECT_EQ(moved(), 2);
}

TEST(SharedFunctionTest, EmptyTargetsAndNullFunctionPointersStayEmpty) {
    shared_function<int(int)> empty;
    int (*null_function)(int) = nullptr;
    empty = null_function;
    EXPECT_FALSE(empty);
    EXPECT_EQ(empty.target_type(), typeid(void));
    EXPECT_EQ(empty.target<int (*)(int)>(), nullptr);
    EXPECT_EQ(empty.target<function<int(int)>>(), nullptr);
    EXPECT_THROW(empty(1), memory_exception);
    shared_function<int(int)> from_null(null_function);
    EXPECT_FALSE(from_null);
    EXPECT_THROW(from_null(2), memory_exception);
}

TEST(SharedFunctionTest, PreservesReferenceReturnsAndMutableTargets) {
    int stored = -8;
    shared_function<int&()> reference = [&stored]() -> int& { return stored; };
    int& observed = reference();
    EXPECT_EQ(&observed, &stored);
    observed = 13;
    EXPECT_EQ(stored, 13);

    auto callable = [value = 4]() mutable { return ++value; };
    shared_function<int()> stateful(callable);
    EXPECT_EQ(stateful(), 5);
    EXPECT_EQ(stateful(), 6);
    ASSERT_NE(stateful.target<decltype(callable)>(), nullptr);
    EXPECT_EQ(stateful.target<decltype(callable)>()->operator()(), 7);
}
