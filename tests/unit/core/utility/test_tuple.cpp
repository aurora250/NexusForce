#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/tuple.hpp>
#include <gtest/gtest.h>
#include <helper/utility.hpp>
using namespace test;
using namespace neforce;

namespace {
    struct from_tuple {
        int a;
        double b;
        string c;
        from_tuple(int a_, double b_, string c_) :
        a(a_),
        b(b_),
        c(move(c_)) {}
    };
} // namespace


TEST(TupleEmpty, DefaultConstruction) {
    tuple<> t;
    (void) t;
}

TEST(TupleEmpty, CopyAndMove) {
    tuple<> t1, t2(t1);
    tuple<> t3(move(t1));
    t2 = t1;
    t3 = move(t1);
}

TEST(TupleEmpty, ExactArgConstructTag) {
    tuple<> t(exact_arg_construct_tag{});
    (void) t;
}

TEST(TupleEmpty, Comparison) {
    tuple<> a, b;
    EXPECT_TRUE(a.equal_to(b));
    EXPECT_FALSE(a.less_than(b));
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a < b);
}

TEST(TupleEmpty, Hash) {
    tuple<> t;
    EXPECT_EQ(t.to_hash(), constants::fnv_offset_basis64);
}

TEST(TupleEmpty, Swap) {
    tuple<> a, b;
    a.swap(b);
    b.swap(a);
}

TEST(TupleMain, DefaultConstruction) {
    struct no_default {
        no_default(int) {}
    };

    tuple<int, double> t1;
    EXPECT_EQ(get<0>(t1), 0);
    EXPECT_DOUBLE_EQ(get<1>(t1), 0.0);
    tuple<explicit_default, int> t2;
    (void) t2;
    static_assert(!is_default_constructible_v<tuple<no_default, int>>);
}

TEST(TupleMain, ValueConstructor) {
    tuple<int, string> t1(42, "hello");
    EXPECT_EQ(get<0>(t1), 42);
    EXPECT_EQ(get<1>(t1), "hello");

    tuple<implicit_from_int, double> t2(10, 2.5);
    EXPECT_EQ(get<0>(t2).val, 10);

    static_assert(!is_convertible_v<int, explicit_from_int>);
    tuple<explicit_from_int, int> t3{5, 10};
    EXPECT_EQ(get<0>(t3).val, 5);
}

TEST(TupleMain, PerfectForwardingConstructor) {
    string s = "world";
    tuple<int, string> t(10, move(s));
    EXPECT_EQ(get<1>(t), "world");
    EXPECT_TRUE(s.empty());
}

TEST(TupleMain, CopyConstructorFromSameType) {
    tuple<int, double> a(1, 3.14);
    tuple<int, double> b(a);
    EXPECT_EQ(get<0>(b), 1);
    EXPECT_DOUBLE_EQ(get<1>(b), 3.14);
}

TEST(TupleMain, MoveConstructorFromSameType) {
    tuple<int, double> a(1, 3.14);
    tuple<int, double> b(move(a));
    EXPECT_EQ(get<0>(b), 1);
    EXPECT_DOUBLE_EQ(get<1>(b), 3.14);
}

TEST(TupleMain, CopyConstructorFromDifferentTuple) {
    tuple<int, double> a(1, 3.14);
    tuple<long, float> b(a);
    EXPECT_EQ(get<0>(b), 1L);
    EXPECT_FLOAT_EQ(get<1>(b), 3.14f);
}

TEST(TupleMain, MoveConstructorFromDifferentTuple) {
    tuple<string, int> a("hi", 5);
    tuple<string, int> b(move(a));
    EXPECT_EQ(get<0>(b), "hi");
    EXPECT_EQ(get<1>(b), 5);
}

TEST(TupleMain, ConstructorFromPair) {
    pair<int, double> p(7, 8.8);
    tuple<int, double> t1(p);
    EXPECT_EQ(get<0>(t1), 7);
    EXPECT_DOUBLE_EQ(get<1>(t1), 8.8);

    pair<string, int> p2("a", 1);
    tuple<string, int> t2(move(p2));
    EXPECT_EQ(get<0>(t2), "a");
    EXPECT_EQ(get<1>(t2), 1);
}

TEST(TupleMain, CopyAssignmentSameType) {
    tuple<int, double> a(1, 2.0), b(3, 4.0);
    b = a;
    EXPECT_EQ(get<0>(b), 1);
    EXPECT_DOUBLE_EQ(get<1>(b), 2.0);
}

TEST(TupleMain, MoveAssignmentSameType) {
    tuple<int, double> a(1, 2.0), b(3, 4.0);
    b = move(a);
    EXPECT_EQ(get<0>(b), 1);
    EXPECT_DOUBLE_EQ(get<1>(b), 2.0);
}

TEST(TupleMain, CopyAssignmentFromDifferentTuple) {
    tuple<int, double> a(1, 2.5);
    tuple<long, float> b(0L, 0.0f);
    b = a;
    EXPECT_EQ(get<0>(b), 1L);
    EXPECT_FLOAT_EQ(get<1>(b), 2.5f);
}

TEST(TupleMain, MoveAssignmentFromDifferentTuple) {
    tuple<string, int> a("x", 9);
    tuple<string, int> b("y", 0);
    b = move(a);
    EXPECT_EQ(get<0>(b), "x");
    EXPECT_EQ(get<1>(b), 9);
}

TEST(TupleMain, AssignmentFromPair) {
    pair<int, double> p(10, 20.5);
    tuple<int, double> t(0, 0.0);
    t = p;
    EXPECT_EQ(get<0>(t), 10);
    EXPECT_DOUBLE_EQ(get<1>(t), 20.5);

    pair<string, int> p2("hello", 42);
    tuple<string, int> t2("", 0);
    t2 = move(p2);
    EXPECT_EQ(get<0>(t2), "hello");
    EXPECT_EQ(get<1>(t2), 42);
}

TEST(TupleMain, VolatileCopyAssignmentDeleted) {
    using T = tuple<int, double>;
    static_assert(!is_assignable_v<volatile T&, const volatile T&>);
}

TEST(TupleMain, Comparison) {
    tuple<int, string> a(1, "a"), b(1, "a"), c(2, "a"), d(1, "b");
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a != b);
    EXPECT_TRUE(a < c);
    EXPECT_TRUE(a < d);
    EXPECT_FALSE(c < a);
    EXPECT_TRUE(a.less_than(c));
}

TEST(TupleMain, Swap) {
    tuple<int, double> a(1, 1.5), b(2, 3.5);
    a.swap(b);
    EXPECT_EQ(get<0>(a), 2);
    EXPECT_DOUBLE_EQ(get<1>(a), 3.5);
    EXPECT_EQ(get<0>(b), 1);
    EXPECT_DOUBLE_EQ(get<1>(b), 1.5);
}

TEST(TupleMain, GetRest) {
    tuple<int, double, string> t(1, 2.5, "hi");
    auto& rest = t.get_rest();
    EXPECT_EQ(get<0>(rest), 2.5);
    EXPECT_EQ(get<1>(rest), "hi");
    const auto& crest = as_const(t).get_rest();
    EXPECT_EQ(get<0>(crest), 2.5);
}

TEST(TupleGet, Lvalue) {
    tuple<int, double> t(10, 3.14);
    int& a = get<0>(t);
    double& b = get<1>(t);
    a = 100;
    b = 2.71;
    EXPECT_EQ(get<0>(t), 100);
    EXPECT_DOUBLE_EQ(get<1>(t), 2.71);
}

TEST(TupleGet, ConstLvalue) {
    const tuple<int, double> t(10, 3.14);
    const int& a = get<0>(t);
    const double& b = get<1>(t);
    EXPECT_EQ(a, 10);
    EXPECT_DOUBLE_EQ(b, 3.14);
}

TEST(TupleGet, Rvalue) {
    tuple<int, double> t(10, 3.14);
    int&& a = get<0>(move(t));
    double&& b = get<1>(move(t));
    a = 20;
    b = 2.0;
    EXPECT_EQ(a, 20);
    EXPECT_DOUBLE_EQ(b, 2.0);
}

TEST(TupleGet, ConstRvalue) {
    const tuple<int, double> t(30, 6.28);
    const int&& a = get<0>(move(t));
    const double&& b = get<1>(move(t));
    EXPECT_EQ(a, 30);
    EXPECT_DOUBLE_EQ(b, 6.28);
}

TEST(MakeTuple, Basic) {
    auto t = make_tuple(1, 2.5, string("hi"));
    EXPECT_TRUE((is_same_v<decltype(t), tuple<int, double, string>>) );
    EXPECT_EQ(get<0>(t), 1);
    EXPECT_DOUBLE_EQ(get<1>(t), 2.5);
    EXPECT_EQ(get<2>(t), "hi");
}

TEST(MakeTuple, UnwrapReferenceWrapper) {
    int a = 10, b = 20;
    auto t = make_tuple(ref(a), ref(b));
    EXPECT_TRUE((is_same_v<decltype(t), tuple<int&, int&>>) );
    get<0>(t) = 100;
    get<1>(t) = 200;
    EXPECT_EQ(a, 100);
    EXPECT_EQ(b, 200);
}

TEST(MakeTuple, PerfectForwarding) {
    string s = "bye";
    auto t = make_tuple(move(s));
    EXPECT_TRUE((is_same_v<decltype(t), tuple<string>>) );
    EXPECT_EQ(get<0>(t), "bye");
    EXPECT_TRUE(s.empty());
}

TEST(Tie, Basic) {
    int a = 0;
    double b = 0.0;
    auto t = tie(a, b);
    get<0>(t) = 42;
    get<1>(t) = 3.14;
    EXPECT_EQ(a, 42);
    EXPECT_DOUBLE_EQ(b, 3.14);
    EXPECT_TRUE((is_same_v<decltype(t), tuple<int&, double&>>) );
}

TEST(ForwardAsTuple, Basic) {
    int x = 5;
    string str = "tmp";
    auto t = forward_as_tuple(x, str);
    static_assert(is_same_v<decltype(t), tuple<int&, string&>>);
    get<0>(t) = 10;
    EXPECT_EQ(x, 10);
    string s = get<1>(t);
    EXPECT_EQ(s, "tmp");
}

TEST(TupleCat, Basic) {
    tuple<int, double> t1(1, 2.5);
    tuple<string> t2("hello");
    tuple<char> t3('x');
    auto res = tuple_cat(t1, t2, t3);
    EXPECT_TRUE((is_same_v<decltype(res), tuple<int, double, string, char>>) );
    EXPECT_EQ(get<0>(res), 1);
    EXPECT_DOUBLE_EQ(get<1>(res), 2.5);
    EXPECT_EQ(get<2>(res), "hello");
    EXPECT_EQ(get<3>(res), 'x');
}

TEST(TupleCat, WithEmptyTuples) {
    tuple<> e1, e2;
    tuple<int> t(42);
    auto r1 = tuple_cat(e1, t, e2);
    EXPECT_EQ(get<0>(r1), 42);
    auto r2 = tuple_cat(e1, e2);
    EXPECT_TRUE((is_same_v<decltype(r2), tuple<>>) );
}

TEST(TupleCat, Moving) {
    tuple<string> t("data");
    auto res = tuple_cat(move(t));
    EXPECT_EQ(get<0>(res), "data");
}

TEST(MakeFromTuple, Basic) {
    tuple<int, double, string> t(1, 2.5, "test");
    auto obj = make_from_tuple<from_tuple>(t);
    EXPECT_EQ(obj.a, 1);
    EXPECT_DOUBLE_EQ(obj.b, 2.5);
    EXPECT_EQ(obj.c, "test");
}

TEST(MakeFromTuple, MoveTuple) {
    tuple<int, double, string> t(1, 2.5, "test");
    auto obj = make_from_tuple<from_tuple>(move(t));
    EXPECT_EQ(obj.a, 1);
    EXPECT_DOUBLE_EQ(obj.b, 2.5);
    EXPECT_EQ(obj.c, "test");
}

TEST(TupleTraits, TupleSize) {
    EXPECT_EQ((tuple_size<tuple<>>::value), 0u);
    EXPECT_EQ((tuple_size<tuple<int, double, string>>::value), 3u);
#ifdef NEFORCE_STANDARD_14
    EXPECT_EQ((tuple_size_v<tuple<int, double>>), 2u);
#endif
}

TEST(TupleTraits, TupleElement) {
    EXPECT_TRUE((is_same_v<tuple_element_t<0, tuple<int, double, string>>, int>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<1, tuple<int, double, string>>, double>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<2, tuple<int, double, string>>, string>) );
    using ex_base = tuple_extract_base_t<1, int, double, string>;
    EXPECT_TRUE((is_same_v<ex_base, tuple<double, string>>) );
}

TEST(TupleTraits, StdCompatibility) {
#ifdef NEFORCE_STANDARD_17
    EXPECT_EQ((tuple_size<tuple<int, double>>::value), 2u);
    EXPECT_TRUE((is_same_v<tuple_element_t<0, tuple<int, double>>, int>) );
#endif
}

TEST(TupleStructuredBindings, Basic) {
#ifdef NEFORCE_STANDARD_17
    tuple<int, double, string> t(1, 2.5, "abc");
    auto& [a, b, c] = t;
    EXPECT_EQ(a, 1);
    EXPECT_DOUBLE_EQ(b, 2.5);
    EXPECT_EQ(c, "abc");
    a = 10;
    EXPECT_EQ(get<0>(t), 10);
#endif
}

TEST(TupleMain, EqualTuplesAreNotLess) {
    tuple<int, string> equal_a(1, "a");
    tuple<int, string> equal_b(1, "a");
    EXPECT_FALSE(equal_a.less_than(equal_b));
    EXPECT_FALSE(equal_a < equal_b);
}

TEST(TupleMain, EqualityShortCircuitCoversBothElements) {
    tuple<int, string> a(1, "a");
    tuple<int, string> b(2, "a");
    tuple<int, string> c(1, "b");
    EXPECT_FALSE(a == b);
    EXPECT_FALSE(a == c);
    EXPECT_FALSE(a.equal_to(b));
    EXPECT_FALSE(a.equal_to(c));
}
