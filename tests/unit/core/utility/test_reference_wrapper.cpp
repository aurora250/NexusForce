#include <NeForce/core/functional/invoke.hpp>
#include <NeForce/core/utility/reference_wrapper.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct base {};
    struct derived : base {};

    int free_func(int a) { return a * 2; }
} // namespace


TEST(ReferenceWrapper, ConstructFromLvalue) {
    int x = 42;
    reference_wrapper<int> r(x);
    EXPECT_EQ(r.get(), 42);
    EXPECT_EQ(&r.get(), &x);
}

TEST(ReferenceWrapper, ConstructFromConstLvalue) {
    const int x = 100;
    reference_wrapper<const int> r(x);
    EXPECT_EQ(r.get(), 100);
    EXPECT_EQ(&r.get(), &x);
}

TEST(ReferenceWrapper, ConstructFromDerivedRef) {
    derived d;
    reference_wrapper<base> r(d);
    EXPECT_EQ(&r.get(), &d);
}

TEST(ReferenceWrapper, NoConstructFromRvalue) {
    static_assert(!is_constructible_v<reference_wrapper<int>, int&&>);
    static_assert(!is_constructible_v<reference_wrapper<const int>, const int&&>);
}

TEST(ReferenceWrapper, CopyConstructible) {
    int v = 5;
    reference_wrapper<int> r1(v);
    reference_wrapper<int> r2(r1);
    EXPECT_EQ(&r2.get(), &v);
}

TEST(ReferenceWrapper, NoConstructFromSameReferenceWrapperViaTemplate) {
    static_assert(is_constructible_v<reference_wrapper<int>, reference_wrapper<int>>);
    static_assert(is_copy_constructible_v<reference_wrapper<int>>);
}

TEST(ReferenceWrapper, GetReturnsReference) {
    int x = 7;
    reference_wrapper<int> r(x);
    int& vr = r.get();
    vr = 10;
    EXPECT_EQ(x, 10);
}

TEST(ReferenceWrapper, ImplicitConversion) {
    int x = 20;
    reference_wrapper<int> r(x);
    int& ref = r;
    ref = 30;
    EXPECT_EQ(x, 30);

    const int y = 100;
    reference_wrapper<const int> rc(y);
    const int& cref = rc;
    EXPECT_EQ(cref, 100);
}

TEST(ReferenceWrapper, FunctionArgument) {
    auto add_one = [](int& a) { a++; };
    int val = 0;
    reference_wrapper<int> r(val);
    add_one(r);
    EXPECT_EQ(val, 1);
}

TEST(ReferenceWrapper, CallOperatorLambda) {
    auto f = [](int a, int b) { return a + b; };
    reference_wrapper<decltype(f)> r(f);
    EXPECT_EQ(r(3, 4), 7);
}

TEST(ReferenceWrapper, CallOperatorFreeFunction) {
    reference_wrapper<int(int)> r(free_func);
    EXPECT_EQ(r(5), 10);
}

TEST(ReferenceWrapper, CallOperatorMutableLambda) {
    int counter = 0;
    auto inc = [&counter]() { return ++counter; };
    reference_wrapper<decltype(inc)> r(inc);
    EXPECT_EQ(r(), 1);
    EXPECT_EQ(r(), 2);
}

TEST(Ref, CreateFromLvalue) {
    int a = 5;
    auto r = ref(a);
    EXPECT_TRUE((is_same_v<decltype(r), reference_wrapper<int>>) );
    EXPECT_EQ(r.get(), 5);
}

TEST(Ref, RefuseConstRvalue) { static_assert(!is_invocable_v<reference_wrapper<int>, int&&>); }

TEST(Ref, RewrapReferenceWrapper) {
    int x = 42;
    auto r1 = ref(x);
    auto r2 = ref(r1);
    EXPECT_EQ(&r1.get(), &r2.get());
}

TEST(Cref, CreateFromConstLvalue) {
    int a = 10;
    auto r = cref(a);
    EXPECT_TRUE((is_same_v<decltype(r), reference_wrapper<const int>>) );
    EXPECT_EQ(r.get(), 10);
}

TEST(Cref, RefuseConstRvalue) { static_assert(!is_invocable_v<reference_wrapper<const int>, int&&>); }

TEST(Cref, RewrapReferenceWrapper) {
    int x = 1;
    auto r1 = ref(x);
    auto r2 = cref(r1);
    EXPECT_TRUE((is_same_v<decltype(r2), reference_wrapper<const int>>) );
    EXPECT_EQ(&r1.get(), &r2.get());
}

TEST(UnwrapReference, PlainType) {
    EXPECT_TRUE((is_same_v<unwrap_reference<int>::type, int>) );
    EXPECT_TRUE((is_same_v<unwrap_reference<const double>::type, const double>) );
}

TEST(UnwrapReference, ReferenceWrapper) {
    EXPECT_TRUE((is_same_v<unwrap_reference<reference_wrapper<int>>::type, int&>) );
    EXPECT_TRUE((is_same_v<unwrap_reference<reference_wrapper<const double>>::type, const double&>) );
}

TEST(UnwrapReferenceT, Alias) {
    EXPECT_TRUE((is_same_v<unwrap_reference_t<int>, int>) );
    EXPECT_TRUE((is_same_v<unwrap_reference_t<reference_wrapper<char>>, char&>) );
}

TEST(UnwrapRefDecay, Basic) {
    int x = 0;
    reference_wrapper<int> r(x);
    using T1 = unwrap_ref_decay_t<decltype(r)>;
    EXPECT_TRUE((is_same_v<T1, int&>) );

    using T2 = unwrap_ref_decay_t<const reference_wrapper<int>&>;
    EXPECT_TRUE((is_same_v<T2, int&>) );

    using T3 = unwrap_ref_decay_t<int>;
    EXPECT_TRUE((is_same_v<T3, int>) );

    using T4 = unwrap_ref_decay_t<const int&>;
    EXPECT_TRUE((is_same_v<T4, int>) );
}

TEST(UnwrapRefDecay, ReferenceWrapperConst) {
    int v = 10;
    reference_wrapper<const int> rc(v);
    using T = unwrap_ref_decay_t<decltype(rc)>;
    EXPECT_TRUE((is_same_v<T, const int&>) );
}
