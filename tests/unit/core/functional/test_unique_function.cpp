#include <NeForce/core/functional/unique_function.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    int plus_one(int x) { return x + 1; }
    int twice(int x) { return x * 2; }

    int unique_probe_free(int x) { return x + 3; }

    struct move_only_adder {
        unique_ptr<int> offset;

        explicit move_only_adder(int value) :
        offset(new int(value)) {}

        move_only_adder(move_only_adder&&) = default;
        move_only_adder& operator=(move_only_adder&&) = default;
        move_only_adder(const move_only_adder&) = delete;
        move_only_adder& operator=(const move_only_adder&) = delete;

        int operator()(int x) { return *offset + x; }
    };

    struct const_multiplier {
        int operator()(int x) const { return x * 3; }
    };
    struct mutable_adder {
        int operator()(int x) { return x + 4; }
    };
} // namespace


TEST(UniqueFunctionTest, DefaultConstructedIsEmpty) {
    unique_function<int(int)> f;
    EXPECT_FALSE(static_cast<bool>(f));
    EXPECT_TRUE(f == nullptr);
    EXPECT_TRUE(nullptr == f);
    EXPECT_FALSE(f != nullptr);
    EXPECT_FALSE(nullptr != f);
    EXPECT_EQ(f.target_type(), typeid(void));
    EXPECT_EQ(f.target<int (*)(int)>(), nullptr);
    EXPECT_THROW(f(1), memory_exception);
}

TEST(UniqueFunctionTest, NullptrConstructedIsEmpty) {
    unique_function<int(int)> f(nullptr);
    EXPECT_FALSE(static_cast<bool>(f));
    unique_function<int(int)> g = nullptr;
    EXPECT_FALSE(static_cast<bool>(g));
}

TEST(UniqueFunctionTest, WrapsFunctionPointer) {
    unique_function<int(int)> f = &plus_one;
    ASSERT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(1), 2);
    ASSERT_NE(f.target<int (*)(int)>(), nullptr);
    EXPECT_EQ(*f.target<int (*)(int)>(), &plus_one);
    EXPECT_EQ(f.target_type(), typeid(int (*)(int)));
    EXPECT_EQ(f.target<long (*)(long)>(), nullptr);
}

TEST(UniqueFunctionTest, NullFunctionPointerIsEmpty) {
    int (*pointer)(int) = nullptr;
    unique_function<int(int)> f = pointer;
    EXPECT_FALSE(static_cast<bool>(f));
}

TEST(UniqueFunctionTest, MovesOnlyTargets) {
    unique_function<int(int)> f = move_only_adder(10);
    ASSERT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 15);

    unique_function<int(int)> moved(move(f));
    EXPECT_FALSE(static_cast<bool>(f));
    ASSERT_TRUE(static_cast<bool>(moved));
    EXPECT_EQ(moved(1), 11);

    unique_function<int(int)> assigned;
    assigned = move(moved);
    EXPECT_FALSE(static_cast<bool>(moved));
    ASSERT_TRUE(static_cast<bool>(assigned));
    EXPECT_EQ(assigned(2), 12);
}

TEST(UniqueFunctionTest, StoresSmallTrivialCallableInline) {
    auto subtract_one = [](int x) { return x - 1; };
    unique_function<int(int)> f = subtract_one;
    ASSERT_TRUE(static_cast<bool>(f));
    EXPECT_NE(f.target<decltype(subtract_one)>(), nullptr);
    EXPECT_EQ(f(3), 2);
}

TEST(UniqueFunctionTest, ConstSignatureCallsConstTarget) {
    unique_function<int(int) const> f = const_multiplier{};
    const auto& reference = f;
    EXPECT_EQ(reference(2), 6);
    EXPECT_EQ(f(3), 9);
}

TEST(UniqueFunctionTest, ConstSignatureRejectsNonConstCallable) {
    static_assert(!is_constructible_v<unique_function<int(int) const>, mutable_adder>,
                  "const signature must reject non-const callables");
    static_assert(is_constructible_v<unique_function<int(int) const>, const_multiplier>,
                  "const signature must accept const callables");
    static_assert(is_constructible_v<unique_function<int(int)>, const_multiplier>,
                  "unqualified signature must accept const callables");
}

TEST(UniqueFunctionTest, LvalueSignature) {
    unique_function<int(int)&> f = plus_one;
    EXPECT_EQ(f(1), 2);
    static_assert(is_invocable_v<unique_function<int(int)&>&, int>, "lvalue call must work");
    static_assert(!is_invocable_v<unique_function<int(int)&>&&, int>, "rvalue call must be rejected");
}

TEST(UniqueFunctionTest, RvalueSignatureMovesTarget) {
    auto pointer = unique_ptr<int>(new int(42));
    unique_function<int(int) &&> f = [value = move(pointer)](int add) { return *value + add; };
    EXPECT_EQ(move(f)(1), 43);
    static_assert(is_invocable_v<unique_function<int(int) &&>&&, int>, "rvalue call must work");
    static_assert(!is_invocable_v<unique_function<int(int) &&>&, int>, "lvalue call must be rejected");
}

TEST(UniqueFunctionTest, NoexceptSignature) {
#if defined(NEFORCE_STANDARD_17) || defined(NEFORCE_STANDARD_20) || defined(NEFORCE_STANDARD_23)
    unique_function<int(int) noexcept> f = [](int x) noexcept { return x + 1; };
    EXPECT_EQ(f(1), 2);
    static_assert(noexcept(f(1)), "operator() must be noexcept");
    static_assert(!is_constructible_v<unique_function<int(int) noexcept>, int (*)(int)>,
                  "noexcept signature must reject throwing callables");
    static_assert(is_constructible_v<unique_function<int(int)>, int (*)(int)>,
                  "unqualified signature must accept throwing callables");
#else
    GTEST_SKIP() << "noexcept function types require C++17";
#endif
}

TEST(UniqueFunctionTest, AssignsCallableAndNullptr) {
    unique_function<int(int)> f = &plus_one;
    EXPECT_EQ(f(2), 3);

    f = &twice;
    EXPECT_EQ(f(2), 4);

    f = [](int x) { return x * 5; };
    EXPECT_EQ(f(2), 10);

    f = nullptr;
    EXPECT_FALSE(static_cast<bool>(f));
    EXPECT_THROW(f(1), memory_exception);
}

TEST(UniqueFunctionTest, NestedEmptyUniqueFunctionStaysEmpty) {
    unique_function<int() const> inner;
    unique_function<int()> outer = move(inner);
    EXPECT_FALSE(static_cast<bool>(outer));

    unique_function<int() const> source = []() { return 1; };
    unique_function<int()> target = move(source);
    ASSERT_TRUE(static_cast<bool>(target));
    EXPECT_EQ(target(), 1);
}

TEST(UniqueFunctionTest, SwapsTargets) {
    unique_function<int(int)> first = &plus_one;
    unique_function<int(int)> second = &twice;
    first.swap(second);
    EXPECT_EQ(first(2), 4);
    EXPECT_EQ(second(2), 3);
}

TEST(UniqueFunctionTest, VoidReturnAndMultipleArguments) {
    unique_function<void(int&, int)> writer = [](int& out, int value) { out = value; };
    int out = 0;
    writer(out, 9);
    EXPECT_EQ(out, 9);
}

TEST(UniqueFunctionTest, MoveOnlyTypeTraits) {
    static_assert(!is_constructible_v<unique_function<int(int)>, move_only_adder&>, "must not copy a move-only target");
    static_assert(is_constructible_v<unique_function<int(int)>, move_only_adder&&>, "must move a move-only target");
    static_assert(!is_copy_constructible_v<unique_function<int(int)>>, "must not be copyable");
    static_assert(!is_copy_assignable_v<unique_function<int(int)>>, "must not be copy assignable");
    static_assert(is_move_constructible_v<unique_function<int(int)>>, "must be movable");
    static_assert(is_move_assignable_v<unique_function<int(int)>>, "must be move assignable");
}

TEST(UniqueFunctionTest, MovedFromStateIsEmpty) {
    unique_function<int(int)> f = &plus_one;
    unique_function<int(int)> moved(move(f));
    EXPECT_FALSE(static_cast<bool>(f));
    EXPECT_EQ(f.target<int (*)(int)>(), nullptr);
    EXPECT_EQ(f.target_type(), typeid(void));
    EXPECT_THROW(f(1), memory_exception);
    EXPECT_EQ(moved(1), 2);
}

TEST(UniqueFunctionTest, MoveAssignmentReleasesOldTargetAndTransfersOwnership) {
    int destroyed = 0;
    struct resource {
        int value_;
        int& destroyed_;

        resource(int value, int& count) :
        value_(value),
        destroyed_(count) {}
        ~resource() { ++destroyed_; }
    };

    {
        unique_function<int()> first = [state = make_unique<resource>(8, destroyed)] { return state->value_; };
        unique_function<int()> second = [state = make_unique<resource>(9, destroyed)] { return state->value_; };
        EXPECT_EQ(destroyed, 0);
        first = move(second);
        EXPECT_FALSE(second);
        EXPECT_EQ(destroyed, 1);
        ASSERT_TRUE(first);
        EXPECT_EQ(first(), 9);
        first = nullptr;
        EXPECT_EQ(destroyed, 2);
    }
    EXPECT_EQ(destroyed, 2);
}

TEST(UniqueFunctionTest, FailedInvocationKeepsTargetAndReferenceIdentity) {
    int value = 17;
    const auto callable = [&value](bool fail) -> int& {
        if (fail) {
            throw value_exception("failure");
        }
        return value;
    };
    unique_function<int&(bool)> function(callable);
    EXPECT_THROW(function(true), value_exception);
    ASSERT_TRUE(function);
    EXPECT_EQ(&function(false), &value);
    function(false) = -9;
    EXPECT_EQ(value, -9);
}

TEST(UniqueFunctionTest, TargetTypeAndSelfMoveAssignment) {
    unique_function<int(int)> f = &unique_probe_free;
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f.target_type(), typeid(int (*)(int)));
    EXPECT_NE(f.target<int (*)(int)>(), nullptr);
    EXPECT_EQ(f.target<double>(), nullptr);
    unique_function<int(int)>& alias = f;
    f = move(alias);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(4), 7);
    unique_function<int(int)> empty;
    EXPECT_EQ(empty.target_type(), typeid(void));
    empty = nullptr;
    EXPECT_FALSE(empty);
    empty = &unique_probe_free;
    EXPECT_TRUE(static_cast<bool>(empty));
    empty = nullptr;
    EXPECT_FALSE(empty);
}
