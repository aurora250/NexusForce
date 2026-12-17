#include <NeForce/core/functional/function.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct test_functor {
        int operator()(int x) const { return x * 2; }
    };
    struct test_functor_with_state {
        int multiplier;
        int operator()(int x) const { return x * multiplier; }
    };

    int free_function(int x) { return x + 1; }
    int free_function_noexcept(int x) noexcept { return x + 10; }
} // namespace


class FunctionTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(FunctionTest, DefaultConstructor) {
    function<int(int)> f;
    EXPECT_FALSE(static_cast<bool>(f));
    EXPECT_TRUE(f == nullptr);
    EXPECT_TRUE(nullptr == f);
    EXPECT_FALSE(f != nullptr);
    EXPECT_FALSE(nullptr != f);
}

TEST_F(FunctionTest, NullptrConstructor) {
    function<int(int)> f(nullptr);
    EXPECT_FALSE(static_cast<bool>(f));
}

TEST_F(FunctionTest, ConstructorFromFreeFunction) {
    function<int(int)> f(free_function);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 6);
}

TEST_F(FunctionTest, ConstructorFromLambda) {
    auto lambda = [](int x) { return x * 3; };
    function<int(int)> f(lambda);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(4), 12);
}

TEST_F(FunctionTest, ConstructorFromFunctor) {
    test_functor functor;
    function<int(int)> f(functor);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(7), 14);
}

TEST_F(FunctionTest, ConstructorFromFunctorWithState) {
    test_functor_with_state functor{5};
    function<int(int)> f(functor);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(3), 15);
}

TEST_F(FunctionTest, ConstructorFromLargeFunctor) {
    struct test_large_functor {
        char data[128];
        int operator()(int x) const { return x + static_cast<int>(data[0]); }
    };
    test_large_functor functor;
    functor.data[0] = 3;
    function<int(int)> f(functor);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 8);
}

TEST_F(FunctionTest, ConstructorFromReferenceWrapper) {
    test_functor_with_state functor{4};
    function<int(int)> f(ref(functor));
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(3), 12);
    functor.multiplier = 10;
    EXPECT_EQ(f(3), 30);
}

TEST_F(FunctionTest, ConstructorNoexceptFreeFunction) {
    function<int(int)> f(free_function_noexcept);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(7), 17);
}

TEST_F(FunctionTest, CopyConstructor) {
    function<int(int)> f1(free_function);
    function<int(int)> f2(f1);
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(3), 4);
}

TEST_F(FunctionTest, CopyConstructorFromEmpty) {
    function<int(int)> f1;
    function<int(int)> f2(f1);
    EXPECT_FALSE(static_cast<bool>(f2));
}

TEST_F(FunctionTest, MoveConstructor) {
    function<int(int)> f1(free_function);
    function<int(int)> f2(move(f1));
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(3), 4);
    EXPECT_FALSE(static_cast<bool>(f1));
}

TEST_F(FunctionTest, MoveConstructorFromEmpty) {
    function<int(int)> f1;
    function<int(int)> f2(move(f1));
    EXPECT_FALSE(static_cast<bool>(f2));
    EXPECT_FALSE(static_cast<bool>(f1));
}

TEST_F(FunctionTest, CopyAssignment) {
    function<int(int)> f1(free_function);
    function<int(int)> f2;
    f2 = f1;
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(4), 5);
}

TEST_F(FunctionTest, CopyAssignmentSelf) {
    function<int(int)> f(free_function);
    f = f;
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(4), 5);
}

TEST_F(FunctionTest, MoveAssignment) {
    function<int(int)> f1(free_function);
    function<int(int)> f2;
    f2 = move(f1);
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(4), 5);
    EXPECT_FALSE(static_cast<bool>(f1));
}

TEST_F(FunctionTest, MoveAssignmentSelf) {
    function<int(int)> f(free_function);
    f = move(f);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(4), 5);
}

TEST_F(FunctionTest, NullptrAssignment) {
    function<int(int)> f(free_function);
    f = nullptr;
    EXPECT_FALSE(static_cast<bool>(f));
}

TEST_F(FunctionTest, FunctorAssignment) {
    function<int(int)> f;
    f = test_functor{};
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 10);
}

TEST_F(FunctionTest, LambdaAssignment) {
    function<int(int)> f;
    f = [](int x) { return x + 5; };
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(10), 15);
}

TEST_F(FunctionTest, ReferenceWrapperAssignment) {
    test_functor_with_state functor{3};
    function<int(int)> f;
    f = ref(functor);
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 15);
    functor.multiplier = 7;
    EXPECT_EQ(f(5), 35);
}

TEST_F(FunctionTest, BoolConversionNonEmpty) {
    function<int(int)> f(free_function);
    EXPECT_TRUE(static_cast<bool>(f));
}

TEST_F(FunctionTest, BoolConversionEmpty) {
    function<int(int)> f;
    EXPECT_FALSE(static_cast<bool>(f));
}

TEST_F(FunctionTest, InvokeFreeFunction) {
    function<int(int)> f(free_function);
    EXPECT_EQ(f(100), 101);
}

TEST_F(FunctionTest, InvokeLambda) {
    function<int(int, int)> f([](int a, int b) { return a + b; });
    EXPECT_EQ(f(3, 7), 10);
}

TEST_F(FunctionTest, InvokeVoidFunction) {
    int result = 0;
    function<void()> f([&result]() { result = 99; });
    f();
    EXPECT_EQ(result, 99);
}

TEST_F(FunctionTest, InvokeEmptyThrows) {
    function<int(int)> f;
    EXPECT_THROW(f(5), memory_exception);
}

TEST_F(FunctionTest, InvokeAfterMoveAssignment) {
    function<int(int)> f1([](int x) { return x * 2; });
    function<int(int)> f2;
    f2 = move(f1);
    EXPECT_EQ(f2(5), 10);
}

TEST_F(FunctionTest, InvokeAfterCopyAssignment) {
    function<int(int)> f1([](int x) { return x * 3; });
    function<int(int)> f2;
    f2 = f1;
    EXPECT_EQ(f2(6), 18);
}

TEST_F(FunctionTest, InvokeWithMultipleArgs) {
    function<int(int, int, int)> f([](int a, int b, int c) { return a + b + c; });
    EXPECT_EQ(f(1, 2, 3), 6);
}

TEST_F(FunctionTest, InvokeWithReferenceArg) {
    function<void(int&)> f([](int& x) { x = 100; });
    int val = 0;
    f(val);
    EXPECT_EQ(val, 100);
}

TEST_F(FunctionTest, InvokeWithConstReferenceArg) {
    function<int(const int&)> f([](const int& x) { return x * 2; });
    EXPECT_EQ(f(25), 50);
}

TEST_F(FunctionTest, InvokeWithRvalueReferenceArg) {
    function<int(int&&)> f([](int&& x) { return x + 1; });
    EXPECT_EQ(f(5), 6);
}

TEST_F(FunctionTest, Swap) {
    function<int(int)> f1([](int x) { return x + 1; });
    function<int(int)> f2([](int x) { return x + 2; });
    f1.swap(f2);
    EXPECT_EQ(f1(5), 7);
    EXPECT_EQ(f2(5), 6);
}

TEST_F(FunctionTest, SwapWithEmpty) {
    function<int(int)> f1(free_function);
    function<int(int)> f2;
    f1.swap(f2);
    EXPECT_FALSE(static_cast<bool>(f1));
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(3), 4);
}

TEST_F(FunctionTest, SwapBothEmpty) {
    function<int(int)> f1;
    function<int(int)> f2;
    f1.swap(f2);
    EXPECT_FALSE(static_cast<bool>(f1));
    EXPECT_FALSE(static_cast<bool>(f2));
}

TEST_F(FunctionTest, TargetOnMatchingType) {
    function<int(int)> f(free_function);
    auto* ptr = f.target<int (*)(int)>();
    EXPECT_NE(ptr, nullptr);
    if (ptr) {
        EXPECT_EQ((*ptr)(10), free_function(10));
    }
}

TEST_F(FunctionTest, TargetOnMismatchedType) {
    function<int(int)> f(free_function);
    auto* ptr = f.target<test_functor>();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(FunctionTest, TargetOnEmptyFunction) {
    function<int(int)> f;
    auto* ptr = f.target<int (*)(int)>();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(FunctionTest, TargetConstOverload) {
    function<int(int)> f(free_function);
    const auto& cf = f;
    auto* ptr = cf.target<int (*)(int)>();
    EXPECT_NE(ptr, nullptr);
}

TEST_F(FunctionTest, TargetTypeFreeFunction) {
    function<int(int)> f(free_function);
    EXPECT_EQ(f.target_type(), typeid(int (*)(int)));
}

TEST_F(FunctionTest, TargetTypeLambda) {
    auto lambda = [](int x) { return x; };
    function<int(int)> f(lambda);
    EXPECT_EQ(f.target_type(), typeid(decltype(lambda)));
}

TEST_F(FunctionTest, TargetTypeEmptyFunction) {
    function<int(int)> f;
    EXPECT_EQ(f.target_type(), typeid(void));
}

TEST_F(FunctionTest, EqualityOperator) {
    function<int(int)> f1;
    function<int(int)> f2(free_function);
    EXPECT_TRUE(f1 == nullptr);
    EXPECT_TRUE(nullptr == f1);
    EXPECT_FALSE(f2 == nullptr);
    EXPECT_FALSE(nullptr == f2);
}

TEST_F(FunctionTest, InequalityOperator) {
    function<int(int)> f1;
    function<int(int)> f2(free_function);
    EXPECT_FALSE(f1 != nullptr);
    EXPECT_FALSE(nullptr != f1);
    EXPECT_TRUE(f2 != nullptr);
    EXPECT_TRUE(nullptr != f2);
}

TEST_F(FunctionTest, ConstructFromNoexceptLambda) {
    function<int(int)> f([](int x) noexcept { return x * 2; });
    EXPECT_TRUE(static_cast<bool>(f));
    EXPECT_EQ(f(5), 10);
}

TEST_F(FunctionTest, ConstructFromMutableLambda) {
    int counter = 0;
    function<int()> f([counter]() mutable { return ++counter; });
    EXPECT_EQ(f(), 1);
    EXPECT_EQ(f(), 2);
}

TEST_F(FunctionTest, ChainOfOperations) {
    function<int(int)> f1([](int x) { return x + 1; });
    function<int(int)> f2(f1);
    function<int(int)> f3(move(f2));
    function<int(int)> f4;
    f4 = f3;
    function<int(int)> f5;
    f5 = move(f4);
    EXPECT_EQ(f5(10), 11);
    EXPECT_FALSE(static_cast<bool>(f2));
    EXPECT_FALSE(static_cast<bool>(f4));
}

TEST_F(FunctionTest, ReassignWithDifferentType) {
    function<int(int)> f([](int x) { return x + 1; });
    EXPECT_EQ(f(5), 6);
    f = [](int x) { return x * 10; };
    EXPECT_EQ(f(5), 50);
    f = free_function_noexcept;
    EXPECT_EQ(f(5), 15);
}

TEST_F(FunctionTest, ReturnTypeVoid) {
    bool called = false;
    function<void()> f([&called]() { called = true; });
    f();
    EXPECT_TRUE(called);
}

TEST_F(FunctionTest, ReturnTypeReference) {
    int val = 42;
    function<int&()> f([&val]() -> int& { return val; });
    int& result = f();
    EXPECT_EQ(result, 42);
    result = 100;
    EXPECT_EQ(val, 100);
}

TEST_F(FunctionTest, ReturnTypeConstReference) {
    int val = 42;
    function<const int&()> f([&val]() -> const int& { return val; });
    const int& result = f();
    EXPECT_EQ(result, 42);
    EXPECT_EQ(&result, &val);
}

TEST_F(FunctionTest, MultipleEmptyAssignments) {
    function<int(int)> f(free_function);
    f = nullptr;
    EXPECT_FALSE(static_cast<bool>(f));
    f = nullptr;
    EXPECT_FALSE(static_cast<bool>(f));
}

TEST_F(FunctionTest, NestedFunctionCall) {
    function<int(int)> outer([&](int x) {
        function<int(int)> inner([](int y) { return y * 2; });
        return inner(x);
    });
    EXPECT_EQ(outer(5), 10);
}

TEST_F(FunctionTest, FunctionReturningFunction) {
    function<function<int(int)>()> factory([]() { return function<int(int)>([](int x) { return x * 3; }); });
    auto f = factory();
    EXPECT_EQ(f(4), 12);
}

TEST_F(FunctionTest, ZeroArguments) {
    function<int()> f([]() { return 42; });
    EXPECT_EQ(f(), 42);
}

TEST_F(FunctionTest, MemFnThroughLambda) {
    struct S {
        int value;
        int get() const { return value; }
    };
    S s{99};
    function<int()> f([&s]() { return s.get(); });
    EXPECT_EQ(f(), 99);
}

TEST_F(FunctionTest, LargeNumberOfArgs) {
    function<int(int, int, int, int, int, int, int, int, int, int)> f(
            [](int a, int b, int c, int d, int e, int f1, int g, int h, int i, int j) {
                return a + b + c + d + e + f1 + g + h + i + j;
            });
    EXPECT_EQ(f(1, 2, 3, 4, 5, 6, 7, 8, 9, 10), 55);
}

TEST_F(FunctionTest, PerfectForwardingOfArgs) {
    function<void(unique_ptr<int>)> f([](unique_ptr<int> p) {
        EXPECT_NE(p, nullptr);
        EXPECT_EQ(*p, 42);
    });
    f(make_unique<int>(42));
}

TEST_F(FunctionTest, SwappedFunctionsRetainCorrectBehavior) {
    function<int(int)> f1([](int x) { return x + 10; });
    function<int(int)> f2([](int x) { return x - 5; });

    EXPECT_EQ(f1(20), 30);
    EXPECT_EQ(f2(20), 15);

    f1.swap(f2);

    EXPECT_EQ(f1(20), 15);
    EXPECT_EQ(f2(20), 30);
}

TEST_F(FunctionTest, CopyAfterAssignmentToNull) {
    function<int(int)> f1([](int x) { return x + 1; });
    function<int(int)> f2 = f1;
    f1 = nullptr;
    EXPECT_FALSE(static_cast<bool>(f1));
    EXPECT_TRUE(static_cast<bool>(f2));
    EXPECT_EQ(f2(5), 6);
}

TEST_F(FunctionTest, MoveAfterSwap) {
    function<int(int)> f1([](int x) { return x * 2; });
    function<int(int)> f2;
    f1.swap(f2);
    function<int(int)> f3(move(f2));
    EXPECT_FALSE(static_cast<bool>(f1));
    EXPECT_FALSE(static_cast<bool>(f2));
    EXPECT_TRUE(static_cast<bool>(f3));
    EXPECT_EQ(f3(10), 20);
}

TEST_F(FunctionTest, DestroyCallsDestructor) {
    static int destruction_count = 0;
    struct DestructorTracker {
        int operator()(int x) const { return x; }
        ~DestructorTracker() { destruction_count++; }
    };
    {
        function<int(int)> f(DestructorTracker{});
        EXPECT_EQ(f(1), 1);
    }
    EXPECT_GT(destruction_count, 0);
}

TEST_F(FunctionTest, LambdaCapturingSharedPtr) {
    auto sp = make_shared<int>(100);
    function<int()> f([sp]() { return *sp; });
    EXPECT_EQ(f(), 100);
    *sp = 200;
    EXPECT_EQ(f(), 200);
}

TEST_F(FunctionTest, TargetWithFunctorType) {
    test_functor_with_state functor{7};
    function<int(int)> f(functor);
    auto* ptr = f.target<test_functor_with_state>();
    EXPECT_NE(ptr, nullptr);
    if (ptr) {
        EXPECT_EQ((*ptr)(3), 21);
    }
}

TEST_F(FunctionTest, TargetWithReferenceWrapper) {
    test_functor_with_state functor{7};
    function<int(int)> f(ref(functor));
    auto* ptr = f.target<test_functor_with_state>();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(FunctionTest, ConstTargetOnNonMatchingTypeReturnsNull) {
    function<int(int)> f([](int x) { return x; });
    const auto& cf = f;
    auto* ptr = cf.target<test_functor>();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(FunctionTest, TargetOnNullFunction) {
    function<int(int)> f;
    auto* ptr = f.target<void>();
    EXPECT_EQ(ptr, nullptr);
}

TEST_F(FunctionTest, TargetTypeAfterReassign) {
    function<int(int)> f([](int x) { return x; });
    const auto& t1 = f.target_type();
    f = free_function_noexcept;
    const auto& t2 = f.target_type();
    EXPECT_NE(t1, t2);
    EXPECT_EQ(t2, typeid(int (*)(int) noexcept));
}

TEST_F(FunctionTest, CallableWithConversion) {
    struct convertible {
        operator int() const { return 42; }
    };

    struct callable {
        convertible operator()() const { return convertible{}; }
    };

    function<int()> f(callable{});
    EXPECT_EQ(f(), 42);
}

TEST_F(FunctionTest, FunctionWithNoArgsAndVoidReturn) {
    int counter = 0;
    function<void()> f([&counter]() { counter++; });
    f();
    f();
    f();
    EXPECT_EQ(counter, 3);
}

TEST_F(FunctionTest, LargeCallableManagerOperationsAndAssignments) {
    struct large_callable {
        int base;
        char padding[96];
        int operator()(int x) const { return x + base + static_cast<int>(padding[0]); }
    };
    large_callable large{5, {}};
    large.padding[0] = 2;
    function<int(int)> f(large);
    EXPECT_EQ(f(3), 10);
    EXPECT_NE(f.target_type(), typeid(void));
    const auto* target = f.target<large_callable>();
    ASSERT_NE(target, nullptr);
    EXPECT_EQ(target->base, 5);
    function<int(int)> copy(f);
    EXPECT_EQ(copy(4), 11);
    EXPECT_EQ(copy.target_type(), f.target_type());
    function<int(int)> assigned;
    assigned = copy;
    EXPECT_EQ(assigned(1), 8);
    assigned = f;
    EXPECT_EQ(assigned(2), 9);
    test_functor_with_state functor{3};
    assigned = ref(functor);
    EXPECT_EQ(assigned(2), 6);
    assigned = nullptr;
    EXPECT_FALSE(assigned);
    assigned = nullptr;
    EXPECT_FALSE(assigned);
    assigned.swap(assigned);
    EXPECT_FALSE(assigned);
    f.swap(copy);
    EXPECT_EQ(f(1), 8);
    EXPECT_EQ(copy(1), 8);
    const function<int(int)> const_f = copy;
    EXPECT_EQ(const_f.target_type(), typeid(large_callable));
}

TEST_F(FunctionTest, EmptyCallThrowsAndBoolOperators) {
    function<int(int)> empty;
    EXPECT_THROW((void) empty(1), memory_exception);
    EXPECT_FALSE(static_cast<bool>(empty));
    function<void()> void_empty;
    EXPECT_THROW(void_empty(), memory_exception);
}
