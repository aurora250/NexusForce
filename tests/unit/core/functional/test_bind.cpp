#include <NeForce/core/functional/bind.hpp>
#include <NeForce/core/memory/unique_ptr.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::placeholders;

// bind is deprecated on purpose: this suite verifies the deprecated compatibility API still works.
#if defined(NEFORCE_COMPILER_CLANG)
#    pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(NEFORCE_COMPILER_GCC)
#    pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(NEFORCE_COMPILER_MSVC)
#    pragma warning(disable : 4996)
#endif

namespace {
    int free_add(int a, int b) { return a + b; }
    int free_add_three(int a, int b, int c) { return a + b + c; }
    string free_concat(const string& a, const string& b) { return a + b; }
    int free_increment(int& x) { return ++x; }
    void free_set(int& out, int val) { out = val; }

    struct bind_test_struct {
        int value;
        bind_test_struct(int v) :
        value(v) {}
        int multiply(int x) const { return value * x; }
        int add(int x) { return value + x; }
        void set_value(int x) { value = x; }
    };

    struct bind_call_counter {
        mutable int count = 0;
        int operator()(int a, int b) {
            count++;
            return a + b;
        }
        int operator()(int a, int b) const {
            count++;
            return a + b;
        }
    };
} // namespace


class BindTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(BindTest, BindFreeFunctionAllArgs) {
    auto bound = bind(free_add, 10, 20);
    EXPECT_EQ(bound(), 30);
}

TEST_F(BindTest, BindFreeFunctionWithPlaceholders) {
    auto bound = bind(free_add, p1, p2);
    EXPECT_EQ(bound(10, 20), 30);
}

TEST_F(BindTest, BindFreeFunctionSinglePlaceholder) {
    auto bound = bind(free_add, p1, 100);
    EXPECT_EQ(bound(50), 150);
}

TEST_F(BindTest, BindFreeFunctionReorderedPlaceholders) {
    auto bound = bind(free_add, p2, p1);
    EXPECT_EQ(bound(100, 200), 300);
}

TEST_F(BindTest, BindFreeFunctionThreeArgsAllBound) {
    auto bound = bind(free_add_three, 1, 2, 3);
    EXPECT_EQ(bound(), 6);
}

TEST_F(BindTest, BindFreeFunctionThreeArgsWithPlaceholders) {
    auto bound = bind(free_add_three, p1, p2, 10);
    EXPECT_EQ(bound(5, 15), 30);
}

TEST_F(BindTest, BindFreeFunctionThreeArgsReordered) {
    auto bound = bind(free_add_three, p3, p1, p2);
    EXPECT_EQ(bound(10, 20, 100), 130);
}

TEST_F(BindTest, BindWithStrings) {
    auto bound = bind(free_concat, p1, string(" World"));
    EXPECT_EQ(bound(string("Hello")), "Hello World");
}

TEST_F(BindTest, BindWithReferenceWrapper) {
    int x = 5;
    auto bound = bind(free_increment, ref(x));
    int result = bound();
    EXPECT_EQ(result, 6);
    EXPECT_EQ(x, 6);
}

TEST_F(BindTest, BindWithConstReferenceWrapper) {
    int x = 42;
    auto lambda = [](const int& val) { return val * 2; };
    auto bound = bind(lambda, cref(x));
    EXPECT_EQ(bound(), 84);
}

TEST_F(BindTest, BindMemberFunction) {
    bind_test_struct obj(10);
    auto bound = bind(&bind_test_struct::multiply, p1, 5);
    EXPECT_EQ(bound(obj), 50);
}

TEST_F(BindTest, BindMemberFunctionWithObject) {
    bind_test_struct obj(10);
    auto bound = bind(&bind_test_struct::multiply, obj, p1);
    EXPECT_EQ(bound(3), 30);
}

TEST_F(BindTest, BindMemberFunctionWithPointer) {
    bind_test_struct obj(7);
    auto bound = bind(&bind_test_struct::multiply, &obj, p1);
    EXPECT_EQ(bound(6), 42);
}

TEST_F(BindTest, BindMemberFunctionWithRefWrapper) {
    bind_test_struct obj(4);
    auto bound = bind(&bind_test_struct::multiply, ref(obj), p1);
    EXPECT_EQ(bound(5), 20);
}

TEST_F(BindTest, BindMemberObject) {
    bind_test_struct obj(100);
    auto bound = bind(&bind_test_struct::value, p1);
    EXPECT_EQ(bound(obj), 100);
}

TEST_F(BindTest, BindMemberObjectWithRefWrapper) {
    bind_test_struct obj(200);
    auto bound = bind(&bind_test_struct::value, ref(obj));
    EXPECT_EQ(bound(), 200);
}

TEST_F(BindTest, BindNonConstMemberFunction) {
    bind_test_struct obj(5);
    auto bound = bind(&bind_test_struct::set_value, ref(obj), p1);
    bound(99);
    EXPECT_EQ(obj.value, 99);
}

TEST_F(BindTest, BindLambda) {
    auto lambda = [](int a, int b, int c) { return a * b + c; };
    auto bound = bind(lambda, p1, p2, 10);
    EXPECT_EQ(bound(3, 4), 22);
}

TEST_F(BindTest, BindNestedBind) {
    auto inner = bind(free_add, p1, 100);
    auto outer = bind(free_add, p1, inner);
    EXPECT_EQ(outer(50), 200);
}

TEST_F(BindTest, BindNestedBindWithPlaceholders) {
    auto inner = bind(free_add, p1, p2);
    auto outer = bind(free_add, p1, inner);
    EXPECT_EQ(outer(10, 20, 30), 40);
}

TEST_F(BindTest, BindWithNoPlaceholders) {
    auto bound = bind([]() { return 42; });
    EXPECT_EQ(bound(), 42);
}

TEST_F(BindTest, BindCopySemantics) {
    auto bound1 = bind(free_add, p1, 50);
    auto bound2 = bound1;
    EXPECT_EQ(bound1(10), 60);
    EXPECT_EQ(bound2(10), 60);
}

TEST_F(BindTest, BindMoveSemantics) {
    auto bound1 = bind(free_add, p1, 50);
    auto bound2 = move(bound1);
    EXPECT_EQ(bound2(10), 60);
}

TEST_F(BindTest, BindResultTypeCorrect) {
    auto bound = bind(free_add, p1, p2);
    int result = bound(3, 5);
    EXPECT_EQ(result, 8);
}

TEST_F(BindTest, BindVoidFunction) {
    int out = 0;
    auto bound = bind(free_set, ref(out), p1);
    bound(42);
    EXPECT_EQ(out, 42);
}

TEST_F(BindTest, IsPlaceholder) {
    EXPECT_TRUE((is_placeholder_v<placeholder<1>>) == 1);
    EXPECT_TRUE((is_placeholder_v<placeholder<29>>) == 29);
    EXPECT_TRUE((is_placeholder_v<int>) == 0);
    EXPECT_TRUE((is_placeholder_v<string>) == 0);
}

TEST_F(BindTest, IsBindExpression) {
    auto b = bind(free_add, p1, p2);
    EXPECT_TRUE((is_bind_expression_v<decltype(b)>) );
    EXPECT_FALSE((is_bind_expression_v<int>) );
}

TEST_F(BindTest, BindWithMultiplePlaceholdersOfSameNumber) {
    auto bound = bind(free_add, p1, p1);
    EXPECT_EQ(bound(10), 20);
}

TEST_F(BindTest, BindWithHighPlaceholder) {
    auto bound = bind(free_add_three, p5, p1, p3);
    EXPECT_EQ(bound(1, 0, 3, 0, 10), 14);
}

TEST_F(BindTest, BindrerReturnTypeConversion) {
    auto bound = bind<long>(free_add, p1, p2);
    auto result = bound(100000, 200000);
    static_assert(is_same_v<decltype(result), long>);
    EXPECT_EQ(result, 300000L);
}

TEST_F(BindTest, BindrerWithDifferentReturnType) {
    auto bound = bind<double>(free_add, p1, p2);
    auto result = bound(5, 7);
    EXPECT_DOUBLE_EQ(result, 12.0);
}

TEST_F(BindTest, BindFrontFreeFunction) {
    auto bound = bind_front(free_add, 10);
    EXPECT_EQ(bound(20), 30);
}

TEST_F(BindTest, BindFrontMultipleArgs) {
    auto bound = bind_front(free_add_three, 1, 2);
    EXPECT_EQ(bound(3), 6);
}

TEST_F(BindTest, BindFrontAllArgs) {
    auto bound = bind_front(free_add, 10, 20);
    EXPECT_EQ(bound(), 30);
}

TEST_F(BindTest, BindFrontNoArgs) {
    auto bound = bind_front(free_add);
    EXPECT_EQ(bound(10, 20), 30);
}

TEST_F(BindTest, BindFrontLambda) {
    auto lambda = [](int a, int b, int c) { return a + b + c; };
    auto bound = bind_front(lambda, 10, 20);
    EXPECT_EQ(bound(30), 60);
}

TEST_F(BindTest, BindFrontMemberFunction) {
    bind_test_struct obj(5);
    auto bound = bind_front(&bind_test_struct::multiply, obj);
    EXPECT_EQ(bound(4), 20);
}

TEST_F(BindTest, BindFrontMemberFunctionWithPointer) {
    bind_test_struct obj(5);
    auto bound = bind_front(&bind_test_struct::multiply, &obj);
    EXPECT_EQ(bound(6), 30);
}

TEST_F(BindTest, BindFrontCopySemantics) {
    auto bound1 = bind_front(free_add, 10);
    auto bound2 = bound1;
    EXPECT_EQ(bound1(20), 30);
    EXPECT_EQ(bound2(20), 30);
}

TEST_F(BindTest, BindFrontMoveSemantics) {
    auto bound1 = bind_front(free_add, 10);
    auto bound2 = move(bound1);
    EXPECT_EQ(bound2(20), 30);
}

TEST_F(BindTest, BindFrontLvalueRefQualified) {
    auto bound = bind_front(free_add, 10);
    EXPECT_EQ(bound(20), 30);
}

TEST_F(BindTest, BindFrontRvalueRefQualified) {
    auto bound = bind_front(free_add, 10);
    auto result = move(bound)(20);
    EXPECT_EQ(result, 30);
}

TEST_F(BindTest, BindFrontConstLvalueRefQualified) {
    const auto bound = bind_front(free_add, 10);
    EXPECT_EQ(bound(20), 30);
}

TEST_F(BindTest, BindFrontConstRvalueRefQualified) {
    const auto bound = bind_front(free_add, 10);
    auto result = move(bound)(20);
    EXPECT_EQ(result, 30);
}

TEST_F(BindTest, BindFrontWithString) {
    auto bound = bind_front(free_concat, string("Hello, "));
    EXPECT_EQ(bound(string("World")), "Hello, World");
}

TEST_F(BindTest, BindFrontWithMoveOnlyType) {
    auto lambda = [](unique_ptr<int> p, int x) { return *p + x; };
    auto up = make_unique<int>(10);
    auto bound = bind_front(lambda, move(up));
    EXPECT_EQ(move(bound)(5), 15);
}

TEST_F(BindTest, BindFrontWithReferenceWrapper) {
    int x = 100;
    auto lambda = [](int& ref, int add) { ref += add; };
    auto bound = bind_front(lambda, ref(x));
    bound(50);
    EXPECT_EQ(x, 150);
}

TEST_F(BindTest, BindFrontReturnType) {
    auto bound = bind_front(free_add, 10);
    int result = bound(20);
    EXPECT_EQ(result, 30);
}

TEST_F(BindTest, BindMultipleCalls) {
    bind_call_counter counter;
    auto bound = bind(ref(counter), p1, p2);
    EXPECT_EQ(bound(1, 2), 3);
    EXPECT_EQ(bound(3, 4), 7);
    EXPECT_EQ(bound(5, 6), 11);
    EXPECT_EQ(counter.count, 3);
}

TEST_F(BindTest, BindConstCallOperator) {
    bind_call_counter counter;
    auto bound = bind(ref(counter), p1, p2);
    const auto& cbound = bound;
    EXPECT_EQ(cbound(1, 2), 3);
    EXPECT_EQ(cbound(3, 4), 7);
}

TEST_F(BindTest, BindMemFuncBaseWithRefWrapper) {
    bind_test_struct obj(3);
    auto bound = bind(&bind_test_struct::value, ref(obj));
    EXPECT_EQ(bound(), 3);
    obj.value = 10;
    EXPECT_EQ(bound(), 10);
}

TEST_F(BindTest, BindFrontMultipleCalls) {
    auto bound = bind_front(free_add, 5);
    EXPECT_EQ(bound(10), 15);
    EXPECT_EQ(bound(20), 25);
    EXPECT_EQ(bound(30), 35);
}

TEST_F(BindTest, BindFrontLvalueAssignment) {
    auto bound1 = bind_front(free_add, 10);
    decltype(bound1) bound2 = bind_front(free_add, 20);
    bound1 = bound2;
    EXPECT_EQ(bound1(5), 25);
}

TEST_F(BindTest, BindFrontMoveAssignment) {
    auto bound1 = bind_front(free_add, 10);
    auto bound2 = bind_front(free_add, 20);
    bound1 = move(bound2);
    EXPECT_EQ(bound1(5), 25);
}

TEST_F(BindTest, BinderFrontTypeAlias) {
    using BinderType = binder_front_type<decltype(free_add), int>;
    auto bound = BinderType(0, free_add, 10);
    EXPECT_EQ(bound(20), 30);
}
