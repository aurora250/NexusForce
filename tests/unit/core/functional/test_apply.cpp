#include <NeForce/core/functional/apply.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    int free_func(int a, int b, int c) { return a + b + c; }
    void void_free_func(int& out, int a, int b) { out = a + b; }
    string string_free_func(const string& a, const string& b) { return a + b; }

    struct apply_functor_mutable {
        int counter = 0;
        int operator()(int x) { return x + counter++; }
    };

    struct apply_move_only_functor {
        unique_ptr<int> ptr;
        int operator()(int x) && { return x + *ptr; }
    };
} // namespace


class ApplyTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(ApplyTest, ApplyWithFreeFunction) {
    auto t = make_tuple(1, 2, 3);
    int result = apply(free_func, t);
    EXPECT_EQ(result, 6);
}

TEST_F(ApplyTest, ApplyWithEmptyTuple) {
    auto t = make_tuple();
    auto lambda = []() { return 42; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 42);
}

TEST_F(ApplyTest, ApplyWithSingleElementTuple) {
    auto t = make_tuple(10);
    auto lambda = [](int x) { return x * 2; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 20);
}

TEST_F(ApplyTest, ApplyWithLambda) {
    auto t = make_tuple(3, 7);
    auto lambda = [](int a, int b) { return a + b; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 10);
}

TEST_F(ApplyTest, ApplyWithFunctor) {
    struct apply_functor {
        int operator()(int x, int y) const { return x * y; }
    };
    apply_functor f;
    auto t = make_tuple(6, 7);
    int result = apply(f, t);
    EXPECT_EQ(result, 42);
}

TEST_F(ApplyTest, ApplyWithMutableFunctor) {
    apply_functor_mutable f;
    auto t = make_tuple(5);
    int r1 = apply(f, t);
    int r2 = apply(f, t);
    int r3 = apply(f, t);
    EXPECT_EQ(r1, 5);
    EXPECT_EQ(r2, 6);
    EXPECT_EQ(r3, 7);
}

TEST_F(ApplyTest, ApplyWithVoidReturn) {
    int out = 0;
    apply(void_free_func, forward_as_tuple(out, 3, 4));
    EXPECT_EQ(out, 7);
}

TEST_F(ApplyTest, ApplyWithString) {
    auto t = make_tuple(string("Hello, "), string("World!"));
    string result = apply(string_free_func, t);
    EXPECT_EQ(result, "Hello, World!");
}

TEST_F(ApplyTest, ApplyWithLvalueTuple) {
    auto t = make_tuple(10, 20);
    auto lambda = [](int a, int b) { return a + b; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 30);
}

TEST_F(ApplyTest, ApplyWithConstTuple) {
    const auto t = make_tuple(5, 15);
    auto lambda = [](int a, int b) { return a + b; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 20);
}

TEST_F(ApplyTest, ApplyWithRvalueTuple) {
    auto lambda = [](int a, int b) { return a + b; };
    int result = apply(lambda, make_tuple(100, 200));
    EXPECT_EQ(result, 300);
}

TEST_F(ApplyTest, ApplyWithTupleOfReferences) {
    int a = 10;
    int b = 20;
    auto t = tie(a, b);
    auto lambda = [](int& x, int& y) {
        x = 100;
        y = 200;
    };
    apply(lambda, t);
    EXPECT_EQ(a, 100);
    EXPECT_EQ(b, 200);
}

TEST_F(ApplyTest, ApplyWithConstTupleOfReferences) {
    int a = 10;
    int b = 20;
    const auto t = tie(a, b);
    auto lambda = [](const int& x, const int& y) { return x + y; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 30);
}

TEST_F(ApplyTest, ApplyWithMixedTypes) {
    auto t = make_tuple(1, 2.5, string("test"));
    auto lambda = [](int i, double d, const string& s) -> string {
        return s + to_string(i) + to_string(static_cast<int>(d));
    };
    string result = apply(lambda, t);
    EXPECT_EQ(result, "test12");
}

TEST_F(ApplyTest, ApplyWithNonCopyableTypes) {
    auto up1 = make_unique<int>(10);
    auto up2 = make_unique<int>(20);
    auto lambda = [](unique_ptr<int> p1, unique_ptr<int> p2) { return *p1 + *p2; };
    auto t = make_tuple(move(up1), move(up2));
    int result = apply(lambda, move(t));
    EXPECT_EQ(result, 30);
}

TEST_F(ApplyTest, ApplyForwardingLvalueTuplePreservesValues) {
    auto t = make_tuple(10, 20, 30);
    auto lambda = [](int a, int b, int c) { return a * b * c; };
    int result = apply(lambda, t);
    EXPECT_EQ(result, 6000);
}

TEST_F(ApplyTest, ApplyWithTupleSizeOne) {
    auto t = make_tuple(42);
    auto lambda = [](int x) { return x; };
    EXPECT_EQ(apply(lambda, t), 42);
}

TEST_F(ApplyTest, ApplyWithTupleSizeFour) {
    auto t = make_tuple(1, 2, 3, 4);
    auto lambda = [](int a, int b, int c, int d) { return a * 1000 + b * 100 + c * 10 + d; };
    EXPECT_EQ(apply(lambda, t), 1234);
}

TEST_F(ApplyTest, ApplyWithTupleSizeFive) {
    auto t = make_tuple(1, 2, 3, 4, 5);
    auto lambda = [](int a, int b, int c, int d, int e) { return a + b + c + d + e; };
    EXPECT_EQ(apply(lambda, t), 15);
}

TEST_F(ApplyTest, ApplyWithMoveOnlyFunctor) {
    apply_move_only_functor f{make_unique<int>(25)};
    auto t = make_tuple(5);
    int result = apply(move(f), t);
    EXPECT_EQ(result, 30);
}

TEST_F(ApplyTest, ApplyWithVectorElements) {
    auto t = make_tuple(vector<int>{1, 2, 3}, vector<int>{4, 5, 6});
    auto lambda = [](const vector<int>& v1, const vector<int>& v2) { return v1.size() + v2.size(); };
    EXPECT_EQ(apply(lambda, t), 6);
}

TEST_F(ApplyTest, ApplyWithPerfectForwarding) {
    struct tracker {
        bool was_moved = false;
        tracker() = default;
        tracker(tracker&& other) noexcept { other.was_moved = true; }
        tracker(const tracker&) = default;
    };
    auto t = make_tuple(tracker{});
    auto lambda = [](tracker&& tr) { return tr.was_moved; };
    bool result = apply(lambda, move(t));
    EXPECT_FALSE(result);
}

TEST_F(ApplyTest, ApplyReturnTypeIsCorrect) {
    auto t = make_tuple(2, 3);
    auto lambda = [](int a, int b) -> double { return static_cast<double>(a) / b; };
    auto result = apply(lambda, t);
    static_assert(is_same_v<decltype(result), double>);
    EXPECT_DOUBLE_EQ(result, 2.0 / 3.0);
}

TEST_F(ApplyTest, ApplyWithConstexprLambda) {
    const auto t = make_tuple(3, 4);
    const auto lambda = [](int a, int b) { return a * b; };
    const int result = apply(lambda, t);
    EXPECT_EQ(result, 12);
}

TEST_F(ApplyTest, ApplyNoexceptGuarantee) {
    auto t = make_tuple(1, 2);
    auto lambda = [](int a, int b) noexcept { return a + b; };
    EXPECT_TRUE(noexcept(apply(lambda, t)));
    EXPECT_EQ(apply(lambda, t), 3);
}

TEST_F(ApplyTest, ApplyWithRefWrapper) {
    int a = 10;
    int b = 20;
    auto t = make_tuple(ref(a), ref(b));
    auto lambda = [](int& x, int& y) {
        x += 5;
        y += 5;
    };
    apply(lambda, t);
    EXPECT_EQ(a, 15);
    EXPECT_EQ(b, 25);
}

TEST_F(ApplyTest, ApplyWithConstRefWrapper) {
    int a = 10;
    int b = 20;
    auto t = make_tuple(cref(a), cref(b));
    auto lambda = [](const int& x, const int& y) { return x + y; };
    EXPECT_EQ(apply(lambda, t), 30);
}

TEST_F(ApplyTest, ApplyNestedTuple) {
    auto t = make_tuple(make_tuple(1, 2), 3);
    auto lambda = [](const auto& inner, int outer) { return get<0>(inner) + get<1>(inner) + outer; };
    EXPECT_EQ(apply(lambda, t), 6);
}

TEST_F(ApplyTest, ApplyWithPairLikeThroughTupleLike) {
    auto t = make_tuple(10, 20);
    auto lambda = [](int first, int second) { return first * 10 + second; };
    EXPECT_EQ(apply(lambda, t), 120);
}

TEST_F(ApplyTest, ApplyWithZeroArgsReturnsValue) {
    auto t = make_tuple();
    auto lambda = []() { return string("no args"); };
    EXPECT_EQ(apply(lambda, t), "no args");
}

TEST_F(ApplyTest, ApplyWithCapturedLambda) {
    int factor = 10;
    auto t = make_tuple(3, 4);
    auto lambda = [factor](int a, int b) { return (a + b) * factor; };
    EXPECT_EQ(apply(lambda, t), 70);
}

TEST_F(ApplyTest, ApplyWithOverloadedCallOperator) {
    struct overloaded {
        int operator()(int a, int b) const { return a + b; }
        double operator()(double a, double b) const { return a * b; }
    };
    overloaded f;
    auto t1 = make_tuple(3, 4);
    auto t2 = make_tuple(2.5, 2.0);
    EXPECT_EQ(apply(f, t1), 7);
    EXPECT_DOUBLE_EQ(apply(f, t2), 5.0);
}

TEST_F(ApplyTest, ApplyWithGenericLambda) {
    auto t = make_tuple(1, 2.5, string("hello"));
    auto lambda = [](auto&&... args) { return sizeof...(args); };
    EXPECT_EQ(apply(lambda, t), 3);
}

TEST_F(ApplyTest, ApplyPreservesValueCategory) {
    struct move_detector {
        bool moved_from = false;
        move_detector() = default;
        move_detector(move_detector&& o) noexcept { o.moved_from = true; }
        move_detector(const move_detector&) = default;
    };

    auto t = make_tuple(move_detector{});
    auto lambda = [](move_detector&& md) { return md.moved_from; };
    EXPECT_FALSE(apply(lambda, move(t)));
}

TEST_F(ApplyTest, ApplyMultipleTimesOnSameTuple) {
    auto t = make_tuple(10, 20);
    auto lambda = [](int a, int b) { return a + b; };
    EXPECT_EQ(apply(lambda, t), 30);
    EXPECT_EQ(apply(lambda, t), 30);
    EXPECT_EQ(apply(lambda, t), 30);
}

TEST_F(ApplyTest, ApplyTupleOfPointers) {
    int a = 5, b = 10;
    auto t = make_tuple(&a, &b);
    auto lambda = [](int* pa, int* pb) { return *pa + *pb; };
    EXPECT_EQ(apply(lambda, t), 15);
}

TEST_F(ApplyTest, ApplyWithMemberFunctionPointerViaLambda) {
    struct S {
        int value;
        int add(int x) const { return value + x; }
    };
    S s{100};
    auto t = make_tuple(s, 50);
    auto lambda = [](const S& obj, int x) { return obj.add(x); };
    EXPECT_EQ(apply(lambda, t), 150);
}
