#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/pair.hpp>
#include <gtest/gtest.h>
#include <helper/utility.hpp>
using namespace test;
using namespace neforce;

namespace {
    struct tracked {
        static int copies;
        static int moves;
        int data;
        tracked() :
        data(0) {}
        explicit tracked(int d) :
        data(d) {}
        tracked(const tracked& other) :
        data(other.data) {
            ++copies;
        }
        tracked(tracked&& other) noexcept :
        data(other.data) {
            other.data = 0;
            ++moves;
        }
        tracked& operator=(const tracked& other) {
            data = other.data;
            ++copies;
            return *this;
        }
        tracked& operator=(tracked&& other) noexcept {
            data = other.data;
            other.data = 0;
            ++moves;
            return *this;
        }
        bool operator==(const tracked& other) const { return data == other.data; }
        bool operator<(const tracked& other) const { return data < other.data; }
    };
    int tracked::copies = 0;
    int tracked::moves = 0;
} // namespace


TEST(PairTypeTraits, FirstSecondType) {
    EXPECT_TRUE((is_same_v<pair<int, double>::first_type, int>) );
    EXPECT_TRUE((is_same_v<pair<int, double>::second_type, double>) );
}

TEST(PairTypeTraits, TupleSize) {
    EXPECT_EQ((tuple_size<pair<int, double>>::value), 2u);
    EXPECT_EQ((tuple_size<pair<tracked, tracked>>::value), 2u);
#ifdef NEFORCE_STANDARD_14
    EXPECT_EQ((tuple_size_v<pair<int, double>>), 2u);
#endif
}

TEST(PairTypeTraits, TupleElement) {
    EXPECT_TRUE((is_same_v<tuple_element_t<0, pair<int, double>>, int>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<1, pair<int, double>>, double>) );
    EXPECT_TRUE((is_same_v<tuple_extract_base_t<0, int, double>, tuple<int, double>>) );
}

TEST(PairTypeTraits, StdTupleSizeAndElement) {
#ifdef NEFORCE_STANDARD_17
    EXPECT_EQ((tuple_size<pair<int, double>>::value), 2u);
    EXPECT_TRUE((is_same_v<tuple_element_t<0, pair<int, double>>, int>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<1, pair<int, double>>, double>) );
#endif
}

TEST(PairConstruction, DefaultConstructorImplicit) {
    struct implicit_default {
        implicit_default() = default;
    };
    pair<implicit_default, implicit_default> p;
    (void) p;
}

TEST(PairConstruction, DefaultConstructorExplicit) {
    static_assert(!is_convertible_v<tuple<>, pair<explicit_default, explicit_default>>);
    pair<explicit_default, explicit_default> p;
    (void) p;
}

TEST(PairConstruction, ValueConstructorImplicit) {
    pair<int, double> p(1, 2.0);
    EXPECT_EQ(p.first, 1);
    EXPECT_DOUBLE_EQ(p.second, 2.0);
    pair<implicit_from_int, implicit_from_int> p2 = {3, 4};
    EXPECT_EQ(p2.first.val, 3);
    EXPECT_EQ(p2.second.val, 4);
}

TEST(PairConstruction, ValueConstructorExplicit) {
    static_assert(!is_convertible_v<int, explicit_from_int>);
    pair<explicit_from_int, explicit_from_int> p{1, 2};
    EXPECT_EQ(p.first.val, 1);
    EXPECT_EQ(p.second.val, 2);
}

TEST(PairConstruction, ValueConstructorPerfectForwarding) {
    string s = "hello";
    pair<string, string> p(move(s), "world");
    EXPECT_EQ(p.first, "hello");
    EXPECT_EQ(p.second, "world");
    EXPECT_TRUE(s.empty());
}

TEST(PairConstruction, CopyConstructorSameType) {
    pair<int, int> p1(10, 20);
    pair<int, int> p2(p1);
    EXPECT_EQ(p2.first, 10);
    EXPECT_EQ(p2.second, 20);
}

TEST(PairConstruction, MoveConstructorSameType) {
    pair<int, int> p1(10, 20);
    pair<int, int> p2(move(p1));
    EXPECT_EQ(p2.first, 10);
    EXPECT_EQ(p2.second, 20);
}

TEST(PairConstruction, CopyConstructorDifferentTypeConvertible) {
    pair<int, double> p1(1, 2.5);
    pair<double, int> p2(p1);
    pair<long, float> p3(p1);
    EXPECT_EQ(p3.first, 1L);
    EXPECT_FLOAT_EQ(p3.second, 2.5f);
}

TEST(PairConstruction, CopyConstructorExplicitWhenNarrowing) {
    pair<int, double> p1(1, 2.5);
    pair<char, int> p2(p1);
    EXPECT_EQ(p2.first, 1);
    EXPECT_EQ(p2.second, 2);
}

TEST(PairConstruction, MoveConstructorDifferentType) {
    pair<string, string> p1("a", "b");
    pair<string, string> p2(move(p1));
    EXPECT_EQ(p2.first, "a");
    EXPECT_EQ(p2.second, "b");
    EXPECT_TRUE(p1.first.empty());
}

TEST(PairAssignment, CopyAssignmentSameType) {
    pair<int, int> p1(1, 2);
    pair<int, int> p2(3, 4);
    p2 = p1;
    EXPECT_EQ(p2.first, 1);
    EXPECT_EQ(p2.second, 2);
}

TEST(PairAssignment, MoveAssignmentSameType) {
    pair<int, int> p1(1, 2);
    pair<int, int> p2(3, 4);
    p2 = move(p1);
    EXPECT_EQ(p2.first, 1);
    EXPECT_EQ(p2.second, 2);
}

TEST(PairAssignment, CopyAssignmentDifferentType) {
    pair<int, double> p1(1, 2.5);
    pair<long, float> p2(9L, 9.9f);
    p2 = p1;
    EXPECT_EQ(p2.first, 1L);
    EXPECT_FLOAT_EQ(p2.second, 2.5f);
}

TEST(PairAssignment, MoveAssignmentDifferentType) {
    pair<string, string> p1("x", "y");
    pair<string, string> p2("a", "b");
    p2 = move(p1);
    EXPECT_EQ(p2.first, "x");
    EXPECT_EQ(p2.second, "y");
}

TEST(PairAssignment, VolatileCopyAssignmentDeleted) {
    using VP = pair<int, int>;
    static_assert(!is_assignable_v<volatile VP&, const volatile VP&>);
}

TEST(PairComparison, Equal) {
    pair<int, int> a(1, 2), b(1, 2), c(1, 3);
    EXPECT_EQ(a, b);
    EXPECT_NE(a, c);
    pair<string, int> s1("hi", 1), s2("hi", 1), s3("hi", 2);
    EXPECT_EQ(s1, s2);
    EXPECT_NE(s1, s3);
}

TEST(PairComparison, Less) {
    pair<int, int> a(1, 2), b(1, 3), c(2, 0);
    EXPECT_LT(a, b);
    EXPECT_LT(a, c);
    EXPECT_FALSE(b < a);
    pair<string, int> s1("a", 5), s2("b", 1), s3("a", 10);
    EXPECT_LT(s1, s2);
    EXPECT_LT(s1, s3);
}

TEST(PairSwap, MemberSwap) {
    pair<int, int> a(1, 2), b(3, 4);
    a.swap(b);
    EXPECT_EQ(a.first, 3);
    EXPECT_EQ(a.second, 4);
    EXPECT_EQ(b.first, 1);
    EXPECT_EQ(b.second, 2);
    EXPECT_TRUE(noexcept(a.swap(b)));
}

TEST(MakePair, Basic) {
    auto p = make_pair(1, 2.0);
    EXPECT_TRUE((is_same_v<decltype(p), pair<int, double>>) );
    EXPECT_EQ(p.first, 1);
    EXPECT_DOUBLE_EQ(p.second, 2.0);
    string s = "hello";
    auto p2 = make_pair(move(s), 42);
    EXPECT_TRUE((is_same_v<decltype(p2), pair<string, int>>) );
    EXPECT_EQ(p2.first, "hello");
    EXPECT_EQ(p2.second, 42);
    EXPECT_TRUE(s.empty());
}

TEST(MakePair, ReferenceWrapper) {
    int a = 10, b = 20;
    auto p = make_pair(ref(a), ref(b));
    EXPECT_TRUE((is_same_v<decltype(p), pair<int&, int&>>) );
    p.first = 100;
    EXPECT_EQ(a, 100);
    p.second = 200;
    EXPECT_EQ(b, 200);
}

TEST(PairGet, IndexNonConstLvalue) {
    pair<int, int> p(1, 2);
    int& a = get<0>(p);
    int& b = get<1>(p);
    a = 10;
    b = 20;
    EXPECT_EQ(p.first, 10);
    EXPECT_EQ(p.second, 20);
}

TEST(PairGet, IndexConstLvalue) {
    const pair<int, int> p(1, 2);
    const int& a = get<0>(p);
    const int& b = get<1>(p);
    EXPECT_EQ(a, 1);
    EXPECT_EQ(b, 2);
}

TEST(PairGet, IndexRvalue) {
    pair<int, int> p(1, 2);
    int&& a = get<0>(move(p));
    int&& b = get<1>(move(p));
    a = 10;
    b = 20;
    EXPECT_EQ(a, 10);
    EXPECT_EQ(b, 20);
}

TEST(PairGet, IndexConstRvalue) {
    const pair<int, int> p(1, 2);
    const int&& a = get<0>(move(p));
    const int&& b = get<1>(move(p));
    EXPECT_EQ(a, 1);
    EXPECT_EQ(b, 2);
}

TEST(PairGet, TypeNonConstLvalue) {
    pair<int, double> p(1, 2.5);
    int& a = get<int>(p);
    double& b = get<double>(p);
    a = 10;
    b = 3.14;
    EXPECT_EQ(p.first, 10);
    EXPECT_DOUBLE_EQ(p.second, 3.14);
}

TEST(PairGet, TypeConstLvalue) {
    const pair<int, double> p(1, 2.5);
    const int& a = get<int>(p);
    const double& b = get<double>(p);
    EXPECT_EQ(a, 1);
    EXPECT_DOUBLE_EQ(b, 2.5);
}

TEST(PairGet, TypeRvalue) {
    pair<string, string> p("hello", "world");
    string&& a = get<0>(move(p));
    EXPECT_EQ(a, "hello");
    string&& b = get<1>(move(p));
    EXPECT_EQ(b, "world");
    a.clear();
    b.clear();
}

TEST(PairGet, TypeConstRvalue) {
    const pair<string, int> p("hi", 7);
    const string&& a = get<string>(move(p));
    const int&& b = get<int>(move(p));
    EXPECT_EQ(a, "hi");
    EXPECT_EQ(b, 7);
}

TEST(PairStructuredBinding, Basic) {
#ifdef NEFORCE_STANDARD_17
    pair<int, double> p(42, 3.14);
    auto& [a, b] = p;
    EXPECT_EQ(a, 42);
    EXPECT_DOUBLE_EQ(b, 3.14);
    a = 100;
    EXPECT_EQ(p.first, 100);
#endif
}

TEST(PairTupleAlias, TupleElementT) {
    EXPECT_TRUE((is_same_v<tuple_element_t<0, pair<int, double>>, int>) );
    EXPECT_TRUE((is_same_v<tuple_element_t<1, pair<int, double>>, double>) );
}

TEST(PairComparison, EqualPairsAreNotLess) {
    pair<int, int> equal_a(1, 2);
    pair<int, int> equal_b(1, 2);
    EXPECT_FALSE(equal_a.less_than(equal_b));
    EXPECT_FALSE(equal_a < equal_b);
}

TEST(PairComparison, EqualityShortCircuitAndReverseOrderCoverRemainingBranches) {
    pair<int, int> base(1, 2);
    pair<int, int> first_different(2, 2);
    pair<int, int> second_different(1, 3);
    pair<int, int> same(1, 2);
    EXPECT_FALSE(base.equal_to(first_different));
    EXPECT_FALSE(base.equal_to(second_different));
    EXPECT_TRUE(base.equal_to(same));
    EXPECT_FALSE(first_different < base);
    EXPECT_FALSE(first_different.less_than(base));
}

TEST(PairConstruction, ConstLvaluesAndCopiesCoverConstructors) {
    const int first = 1;
    const double second = 2.0;
    pair<int, double> copied(first, second);
    EXPECT_EQ(copied.first, 1);
    EXPECT_DOUBLE_EQ(copied.second, 2.0);
    pair<int, double> defaulted;
    EXPECT_EQ(defaulted.first, 0);
    EXPECT_DOUBLE_EQ(defaulted.second, 0.0);
    pair<int, double> copied_pair(copied);
    pair<int, double> moved_pair(move(copied_pair));
    EXPECT_EQ(moved_pair.first, 1);
}
