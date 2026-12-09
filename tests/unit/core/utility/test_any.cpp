#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/any.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct small_type {
        int x;
        small_type(int val = 0) :
        x(val) {}
        bool operator==(const small_type& other) const { return x == other.x; }
    };

    struct large_type {
        double a, b, c, d, e, f, g, h;
        large_type(double v = 0.0) :
        a(v),
        b(v),
        c(v),
        d(v),
        e(v),
        f(v),
        g(v),
        h(v) {}
        bool operator==(const large_type& other) const { return a == other.a; }
    };
} // namespace


TEST(AnyTest, DefaultConstructor) {
    any a;
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, ConstructorFromInt) {
    any a(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(int));
    EXPECT_EQ(any_cast<int>(a), 42);
}

TEST(AnyTest, ConstructorFromString) {
    any a(string("hello"));
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(string));
    EXPECT_EQ(any_cast<string>(a), "hello");
}

TEST(AnyTest, CopyConstructor) {
    any a(10);
    any b(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 10);
    EXPECT_EQ(any_cast<int>(a), 10);
}

TEST(AnyTest, CopyConstructorEmpty) {
    any a;
    any b(a);
    EXPECT_FALSE(b.has_value());
}

TEST(AnyTest, CopyAssignment) {
    any a(3.14);
    any b;
    b = a;
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<double>(b), 3.14);
    b = b;
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<double>(b), 3.14);
}

TEST(AnyTest, MoveConstructor) {
    any a(100);
    any b(move(a));
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 100);
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, MoveAssignment) {
    any a(200);
    any b;
    b = move(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 200);
    EXPECT_FALSE(a.has_value());
    b = move(b);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(any_cast<int>(b), 200);
}

TEST(AnyTest, InPlaceConstruct) {
    any a = make_any<string>(string("world"));
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<string>(a), "world");
}

TEST(AnyTest, InPlaceConstructMultipleArgs) {
    any a(pass_template_construct_tag<vector<int>>{}, vector<int>{1, 2, 3});
    EXPECT_TRUE(a.has_value());
    auto vec = any_cast<vector<int>>(a);
    EXPECT_EQ(vec, (vector<int>{1, 2, 3}));
}

TEST(AnyTest, InPlaceConstructWithInitializerList) {
    any a(pass_template_construct_tag<vector<int>>{}, std::initializer_list<int>{5, 6, 7});
    EXPECT_TRUE(a.has_value());
    auto vec = any_cast<vector<int>>(a);
    EXPECT_EQ(vec, (vector<int>{5, 6, 7}));
}

TEST(AnyTest, Emplace) {
    any a;
    auto& ref = a.emplace<small_type>(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type(), typeid(small_type));
    EXPECT_EQ(ref.x, 42);
    int& int_ref = a.emplace<int>(100);
    EXPECT_EQ(int_ref, 100);
}

TEST(AnyTest, EmplaceWithInitializerList) {
    any a;
    auto& ref = a.emplace<vector<int>>(std::initializer_list<int>{8, 9});
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(ref, (vector<int>{8, 9}));
}

TEST(AnyTest, Reset) {
    any a(5);
    EXPECT_TRUE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, HasValue) {
    any a;
    EXPECT_FALSE(a.has_value());
    a = 10;
    EXPECT_TRUE(a.has_value());
    a.reset();
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, Type) {
    any a(1.2f);
    EXPECT_EQ(a.type(), typeid(float));
    any b;
    EXPECT_EQ(b.type(), typeid(void));
}

TEST(AnyTest, Swap) {
    any a(1);
    any b(string("swap"));
    a.swap(b);
    EXPECT_EQ(any_cast<string>(a), "swap");
    EXPECT_EQ(any_cast<int>(b), 1);
    any empty;
    a.swap(empty);
    EXPECT_FALSE(a.has_value());
    EXPECT_EQ(any_cast<string>(empty), "swap");
    empty.swap(empty);
    EXPECT_TRUE(empty.has_value());
}

TEST(AnyTest, MakeAny) {
    auto a = make_any<small_type>(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<small_type>(a).x, 42);
}

TEST(AnyTest, MakeAnyWithInitializerList) {
    auto a = make_any<vector<int>>(std::initializer_list<int>{10, 11});
    EXPECT_EQ(any_cast<vector<int>>(a), (vector<int>{10, 11}));
}

TEST(AnyTest, AnyCastPointer) {
    any a(3.14);
    const any* ca = &a;
    const double* d = any_cast<double>(ca);
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(*d, 3.14);

    const int* i = any_cast<int>(ca);
    EXPECT_EQ(i, nullptr);
}

TEST(AnyTest, AnyCastNullptr) {
    any* p = nullptr;
    EXPECT_EQ(any_cast<int>(p), nullptr);
}

TEST(AnyTest, AnyCastReferenceSuccess) {
    any a(string("success"));
    string s = any_cast<string>(a);
    EXPECT_EQ(s, "success");
}

TEST(AnyTest, AnyCastReferenceWrongType) {
    any a(10);
    EXPECT_THROW(any_cast<string>(a), anycast_exception);
}

TEST(AnyTest, AnyCastReferenceEmpty) {
    any a;
    EXPECT_THROW(any_cast<int>(a), anycast_exception);
}

TEST(AnyTest, AnyCastNonCopyable) {
    any a(pass_template_construct_tag<double>{}, 5.0);
    double ref = any_cast<double>(a);
}

TEST(AnyTest, LargeObjectHeapStorage) {
    large_type big(1.0);
    any a(big);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<large_type>(a).a, 1.0);
    any b(a);
    EXPECT_EQ(any_cast<large_type>(b).a, 1.0);
    any c(move(a));
    EXPECT_EQ(any_cast<large_type>(c).a, 1.0);
    EXPECT_FALSE(a.has_value());
}

TEST(AnyTest, SmallObjectInlineStorage) {
    small_type s(10);
    any a(s);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(any_cast<small_type>(a).x, 10);
    any b(a);
    EXPECT_EQ(any_cast<small_type>(b).x, 10);
}

TEST(AnyTest, AssignmentFromValue) {
    any a;
    a = 42;
    EXPECT_EQ(any_cast<int>(a), 42);
    a = string("assign");
    EXPECT_EQ(any_cast<string>(a), "assign");
}

TEST(AnyTest, ClearViaAssignEmpty) {
    any a(100);
    any b;
    a = b;
    EXPECT_FALSE(a.has_value());
}
