#include <NeForce/core/functional/invoke.hpp>
#include <NeForce/core/functional/function.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    int free_func2(int a, int b) { return a + b; }
    int free_func_noexcept2(int a, int b) noexcept { return a + b; }
    void void_free_func2(int& out, int val) { out = val; }

    struct invoke_functor {
        int operator()(int a, int b) const { return a * b; }
    };

    struct invoke_functor_noexcept {
        int operator()(int a, int b) const noexcept { return a + b; }
    };

    struct invoke_overloaded_functor {
        int operator()(int a) const { return a * 2; }
        double operator()(double a) const { return a * 3.0; }
    };

    struct invoke_test_struct {
        int value;

        invoke_test_struct(int v) :
        value(v) {}

        int multiply(int x) const { return value * x; }
        int add(int x) { return value + x; }
        void set_value(int x) { value = x; }
        int& get_ref() { return value; }
        const int& get_const_ref() const { return value; }
    };
} // namespace


class InvokeTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(InvokeTest, InvokeFreeFunction) {
    int result = invoke(free_func2, 3, 4);
    EXPECT_EQ(result, 7);
}

TEST_F(InvokeTest, InvokeLambda) {
    auto lambda = [](int a, int b) { return a + b; };
    int result = invoke(lambda, 10, 20);
    EXPECT_EQ(result, 30);
}

TEST_F(InvokeTest, InvokeFunctor) {
    invoke_functor f;
    int result = invoke(f, 6, 7);
    EXPECT_EQ(result, 42);
}

TEST_F(InvokeTest, InvokeMemberFunctionRef) {
    invoke_test_struct obj(5);
    int result = invoke(&invoke_test_struct::multiply, obj, 3);
    EXPECT_EQ(result, 15);
}

TEST_F(InvokeTest, InvokeMemberFunctionPointer) {
    invoke_test_struct obj(5);
    int result = invoke(&invoke_test_struct::multiply, &obj, 4);
    EXPECT_EQ(result, 20);
}

TEST_F(InvokeTest, InvokeMemberFunctionRefWrapper) {
    invoke_test_struct obj(6);
    int result = invoke(&invoke_test_struct::multiply, ref(obj), 5);
    EXPECT_EQ(result, 30);
}

TEST_F(InvokeTest, InvokeMemberFunctionSharedPtr) {
    auto sp = make_shared<invoke_test_struct>(10);
    int result = invoke(&invoke_test_struct::multiply, sp, 3);
    EXPECT_EQ(result, 30);
}

TEST_F(InvokeTest, InvokeMemberFunctionUniquePtr) {
    auto up = make_unique<invoke_test_struct>(8);
    int result = invoke(&invoke_test_struct::multiply, up, 5);
    EXPECT_EQ(result, 40);
}

TEST_F(InvokeTest, InvokeMemberObjectRef) {
    invoke_test_struct obj(100);
    int result = invoke(&invoke_test_struct::value, obj);
    EXPECT_EQ(result, 100);
}

TEST_F(InvokeTest, InvokeMemberObjectPointer) {
    invoke_test_struct obj(200);
    int result = invoke(&invoke_test_struct::value, &obj);
    EXPECT_EQ(result, 200);
}

TEST_F(InvokeTest, InvokeMemberObjectRefWrapper) {
    invoke_test_struct obj(300);
    int result = invoke(&invoke_test_struct::value, ref(obj));
    EXPECT_EQ(result, 300);
}

TEST_F(InvokeTest, InvokeMemberObjectSharedPtr) {
    auto sp = make_shared<invoke_test_struct>(400);
    int result = invoke(&invoke_test_struct::value, sp);
    EXPECT_EQ(result, 400);
}

TEST_F(InvokeTest, InvokeNonConstMemberFunction) {
    invoke_test_struct obj(10);
    invoke(&invoke_test_struct::set_value, obj, 99);
    EXPECT_EQ(obj.value, 99);
}

TEST_F(InvokeTest, InvokeNonConstMemberFunctionRefWrapper) {
    invoke_test_struct obj(10);
    invoke(&invoke_test_struct::set_value, ref(obj), 50);
    EXPECT_EQ(obj.value, 50);
}

TEST_F(InvokeTest, InvokeVoidFunction) {
    int out = 0;
    invoke(void_free_func2, out, 42);
    EXPECT_EQ(out, 42);
}

TEST_F(InvokeTest, InvokeNoexceptFunction) {
    int result = invoke(free_func_noexcept2, 5, 6);
    EXPECT_EQ(result, 11);
}

TEST_F(InvokeTest, InvokeNoexceptFunctor) {
    invoke_functor_noexcept f;
    int result = invoke(f, 3, 4);
    EXPECT_EQ(result, 7);
}

TEST_F(InvokeTest, InvokeWithMultipleArgs) {
    auto lambda = [](int a, int b, int c, int d) { return a + b + c + d; };
    int result = invoke(lambda, 1, 2, 3, 4);
    EXPECT_EQ(result, 10);
}

TEST_F(InvokeTest, InvokeWithNoArgs) {
    auto lambda = []() { return 42; };
    int result = invoke(lambda);
    EXPECT_EQ(result, 42);
}

TEST_F(InvokeTest, InvokeWithReferences) {
    int x = 10;
    auto lambda = [](int& ref) { ref *= 2; };
    invoke(lambda, x);
    EXPECT_EQ(x, 20);
}

TEST_F(InvokeTest, InvokeWithMoveOnlyType) {
    auto lambda = [](unique_ptr<int> p) { return *p; };
    auto up = make_unique<int>(42);
    int result = invoke(lambda, move(up));
    EXPECT_EQ(result, 42);
}

TEST_F(InvokeTest, InvokeRReturnsCorrectType) {
    long result = invoke_r<long>(free_func2, 10, 20);
    EXPECT_EQ(result, 30L);
}

TEST_F(InvokeTest, InvokeRWithVoidReturn) {
    int out = 0;
    invoke_r<void>(void_free_func2, out, 99);
    EXPECT_EQ(out, 99);
}

TEST_F(InvokeTest, InvokeRWithDoubleConversion) {
    double result = invoke_r<double>(free_func2, 5, 7);
    EXPECT_DOUBLE_EQ(result, 12.0);
}

TEST_F(InvokeTest, IsInvocableFreeFunction) {
    EXPECT_TRUE((is_invocable_v<decltype(free_func2), int, int>) );
    EXPECT_FALSE((is_invocable_v<decltype(free_func2), int>) );
}

TEST_F(InvokeTest, IsInvocableMemberFunction) {
    EXPECT_TRUE((is_invocable_v<decltype(&invoke_test_struct::multiply), invoke_test_struct, int>) );
    EXPECT_TRUE((is_invocable_v<decltype(&invoke_test_struct::multiply), invoke_test_struct*, int>) );
    EXPECT_FALSE((is_invocable_v<decltype(&invoke_test_struct::multiply), int, int>) );
}

TEST_F(InvokeTest, IsInvocableMemberObject) {
    EXPECT_TRUE((is_invocable_v<decltype(&invoke_test_struct::value), invoke_test_struct>) );
    EXPECT_TRUE((is_invocable_v<decltype(&invoke_test_struct::value), invoke_test_struct*>) );
}

TEST_F(InvokeTest, IsInvocableRInt) {
    EXPECT_TRUE((is_invocable_r_v<int, decltype(free_func2), int, int>) );
    EXPECT_TRUE((is_invocable_r_v<void, decltype(free_func2), int, int>) );
}

TEST_F(InvokeTest, IsInvocableRVoid) { EXPECT_TRUE((is_invocable_r_v<void, decltype(void_free_func2), int&, int>) ); }

TEST_F(InvokeTest, IsNothrowInvocable) {
    EXPECT_TRUE((is_nothrow_invocable_v<decltype(free_func_noexcept2), int, int>) );
}

TEST_F(InvokeTest, IsNothrowInvocableFalse) {
    auto lambda = [](int a, int b) { return a + b; };
    EXPECT_FALSE((is_nothrow_invocable_v<decltype(lambda), int, int>) );
}

TEST_F(InvokeTest, IsNothrowInvocableFunctor) {
    EXPECT_TRUE((is_nothrow_invocable_v<invoke_functor_noexcept, int, int>) );
    EXPECT_FALSE((is_nothrow_invocable_v<invoke_functor, int, int>) );
}

TEST_F(InvokeTest, InvokeResultTypeFreeFunction) {
    using result = invoke_result_t<decltype(free_func2), int, int>;
    static_assert(is_same_v<decay_t<result>, int>);
    EXPECT_EQ(invoke(free_func2, -4, 4), 0);
}

TEST_F(InvokeTest, InvokeResultTypeMemberFunction) {
    using result = invoke_result_t<decltype(&invoke_test_struct::multiply), invoke_test_struct, int>;
    static_assert(is_same_v<result, int>);
    const invoke_test_struct object{7};
    EXPECT_EQ(invoke(&invoke_test_struct::multiply, object, -2), -14);
}

TEST_F(InvokeTest, InvokeResultTypeMemberObject) {
    using result = invoke_result_t<decltype(&invoke_test_struct::value), invoke_test_struct>;
    static_assert(is_same_v<result, int&&>);
    invoke_test_struct object{9};
    auto& member = invoke(&invoke_test_struct::value, object);
    EXPECT_EQ(&member, &object.value);
    member = -19;
    EXPECT_EQ(object.value, -19);
}

TEST_F(InvokeTest, InvokeResultTypeLambda) {
    auto lambda = [](int a) -> double { return a * 1.5; };
    using result = invoke_result_t<decltype(lambda), int>;
    static_assert(is_same_v<result, double>);
    EXPECT_DOUBLE_EQ(invoke(lambda, -3), -4.5);
}

TEST_F(InvokeTest, InvokeResultWithRefWrapper) {
    invoke_test_struct obj(5);
    using result = invoke_result_t<decltype(&invoke_test_struct::multiply), reference_wrapper<invoke_test_struct>, int>;
    static_assert(is_same_v<result, int>);
    int val = invoke(&invoke_test_struct::multiply, ref(obj), 4);
    EXPECT_EQ(val, 20);
}

TEST_F(InvokeTest, InvokeResultWithPointer) {
    invoke_test_struct obj(5);
    using result = invoke_result_t<decltype(&invoke_test_struct::multiply), invoke_test_struct*, int>;
    static_assert(is_same_v<result, int>);
    int val = invoke(&invoke_test_struct::multiply, &obj, 4);
    EXPECT_EQ(val, 20);
}

TEST_F(InvokeTest, InvokeOverloadedFunctorInt) {
    invoke_overloaded_functor f;
    int result = invoke(f, 5);
    EXPECT_EQ(result, 10);
}

TEST_F(InvokeTest, InvokeOverloadedFunctorDouble) {
    invoke_overloaded_functor f;
    double result = invoke(f, 2.5);
    EXPECT_DOUBLE_EQ(result, 7.5);
}

TEST_F(InvokeTest, InvokeWithCapturedLambda) {
    int factor = 10;
    auto lambda = [factor](int x) { return x * factor; };
    int result = invoke(lambda, 5);
    EXPECT_EQ(result, 50);
}

TEST_F(InvokeTest, InvokeMutatingLambda) {
    auto lambda = [count = 0]() mutable { return ++count; };
    EXPECT_EQ(invoke(lambda), 1);
    EXPECT_EQ(invoke(lambda), 2);
    EXPECT_EQ(invoke(lambda), 3);
}

TEST_F(InvokeTest, InvokeWithTupleLikeObjectViaRef) {
    invoke_test_struct obj(25);
    int& ref = invoke(&invoke_test_struct::get_ref, obj);
    EXPECT_EQ(ref, 25);
    ref = 100;
    EXPECT_EQ(obj.value, 100);
}

TEST_F(InvokeTest, InvokeWithTupleLikeObjectViaPointer) {
    invoke_test_struct obj(25);
    int& ref = invoke(&invoke_test_struct::get_ref, &obj);
    EXPECT_EQ(ref, 25);
    ref = 200;
    EXPECT_EQ(obj.value, 200);
}

TEST_F(InvokeTest, InvokeConstMemberFunction) {
    const invoke_test_struct obj(15);
    int result = invoke(&invoke_test_struct::multiply, obj, 2);
    EXPECT_EQ(result, 30);
}

TEST_F(InvokeTest, InvokeConstMemberFunctionPointer) {
    const invoke_test_struct obj(20);
    int result = invoke(&invoke_test_struct::multiply, &obj, 3);
    EXPECT_EQ(result, 60);
}

TEST_F(InvokeTest, InvokeDerivedClassMemberFunction) {
    struct Derived : invoke_test_struct {
        Derived(int v) :
        invoke_test_struct(v) {}
    };
    Derived d(8);
    int result = invoke(&invoke_test_struct::multiply, d, 3);
    EXPECT_EQ(result, 24);
}

TEST_F(InvokeTest, InvokeDerivedClassMemberObject) {
    struct Derived : invoke_test_struct {
        Derived(int v) :
        invoke_test_struct(v) {}
    };
    Derived d(50);
    int result = invoke(&invoke_test_struct::value, d);
    EXPECT_EQ(result, 50);
}

TEST_F(InvokeTest, InvokeRWithVoidFunctionVoidReturn) {
    int out = 0;
    invoke_r<void>(void_free_func2, out, 77);
    EXPECT_EQ(out, 77);
}

TEST_F(InvokeTest, InvokeWithStdFunction) {
    function<int(int, int)> f = [](int a, int b) { return a + b; };
    int result = invoke(f, 3, 4);
    EXPECT_EQ(result, 7);
}

TEST_F(InvokeTest, IsInvocableWithBaseClass) {
    struct Base {};
    struct Derived : Base {
        int member = 42;
    };
    Derived d;
    EXPECT_TRUE((is_invocable_v<decltype(&Derived::member), Derived>) );
}

TEST_F(InvokeTest, InvokeResultWithBaseClass) {
    struct Base {
        int value = 10;
    };
    struct Derived : Base {};
    Derived d;
    int result = invoke(&Base::value, d);
    EXPECT_EQ(result, 10);
}

TEST_F(InvokeTest, PointerObjectsConstAndInvokeRValueConversions) {
    invoke_test_struct obj(12);
    invoke_test_struct* const pointer = &obj;
    EXPECT_EQ(invoke(&invoke_test_struct::multiply, pointer, 2), 24);
    const invoke_test_struct* const const_pointer = &obj;
    EXPECT_EQ(invoke(&invoke_test_struct::multiply, const_pointer, 3), 36);
    EXPECT_EQ(invoke(&invoke_test_struct::value, obj), 12);
    EXPECT_EQ(invoke(&invoke_test_struct::value, &obj), 12);
    unique_ptr<invoke_test_struct> owned(new invoke_test_struct(5));
    EXPECT_EQ(invoke(&invoke_test_struct::multiply, owned, 4), 20);
    EXPECT_EQ(invoke(&invoke_test_struct::value, owned), 5);
    shared_ptr<invoke_test_struct> shared = make_shared<invoke_test_struct>(7);
    EXPECT_EQ(invoke(&invoke_test_struct::multiply, shared, 2), 14);
    EXPECT_EQ(invoke_r<int>(free_func2, 1, 2), 3);
    int out = 0;
    invoke_r<void>(void_free_func2, out, 31);
    EXPECT_EQ(out, 31);
}
