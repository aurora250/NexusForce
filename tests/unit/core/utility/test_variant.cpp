#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/utility/variant.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(VariantTraitsTest, VariantAlternative) {
    EXPECT_TRUE((is_same_v<variant_alternative_t<variant<int, double, string>, 0>, int>) );
    EXPECT_TRUE((is_same_v<variant_alternative_t<variant<int, double, string>, 1>, double>) );
    EXPECT_TRUE((is_same_v<variant_alternative_t<variant<int, double, string>, 2>, string>) );
}

TEST(VariantTraitsTest, VariantIndex) {
    EXPECT_EQ((variant_index_v<variant<int, double, string>, int>), 0u);
    EXPECT_EQ((variant_index_v<variant<int, double, string>, double>), 1u);
    EXPECT_EQ((variant_index_v<variant<int, double, string>, string>), 2u);
}

TEST(VariantTest, DefaultConstructor) {
    variant<int, double> v;
    EXPECT_EQ(v.index(), 0u);
    EXPECT_TRUE(v.holds_alternative<int>());
    EXPECT_EQ(v.get<0>(), 0);
}

TEST(VariantTest, ConstructFromValue) {
    variant<int, double, string> v(3.14);
    EXPECT_EQ(v.index(), 1u);
    EXPECT_TRUE(v.holds_alternative<double>());
    EXPECT_DOUBLE_EQ(v.get<1>(), 3.14);
}

TEST(VariantTest, ConstructFromString) {
    variant<int, string> v(string("hello"));
    EXPECT_EQ(v.index(), 1u);
    EXPECT_EQ(v.get<string>(), "hello");
}

TEST(VariantTest, CopyConstructor) {
    variant<int, string> v1(42);
    variant<int, string> v2(v1);
    EXPECT_EQ(v2.index(), 0u);
    EXPECT_EQ(v2.get<0>(), 42);
}

TEST(VariantTest, CopyAssignment) {
    variant<int, string> v1(string("world"));
    variant<int, string> v2;
    v2 = v1;
    EXPECT_EQ(v2.index(), 1u);
    EXPECT_EQ(v2.get<1>(), "world");
    v2 = v2;
    EXPECT_EQ(v2.get<1>(), "world");
}

TEST(VariantTest, MoveConstructor) {
    variant<int, string> v1(string("move"));
    variant<int, string> v2(move(v1));
    EXPECT_EQ(v2.index(), 1u);
    EXPECT_EQ(v2.get<string>(), "move");
}

TEST(VariantTest, MoveAssignment) {
    variant<int, string> v1(10);
    variant<int, string> v2(string("src"));
    v1 = move(v2);
    EXPECT_EQ(v1.index(), 1u);
    EXPECT_EQ(v1.get<string>(), "src");
    v1 = move(v1);
    EXPECT_EQ(v1.get<string>(), "src");
}

TEST(VariantTest, InPlaceConstruct) {
    variant<int, double, string> v(pass_size_construct_tag<1>{}, 1.0);
    EXPECT_EQ(v.index(), 1u);
    EXPECT_EQ(v.get<1>(), 1.0);
}

TEST(VariantTest, InPlaceConstructWithInitializerList) {
    variant<int, string> v(pass_size_construct_tag<1>{}, std::initializer_list<char>{'a', 'b', 'c'});
    EXPECT_EQ(v.index(), 1u);
    EXPECT_EQ(v.get<1>(), "abc");
}

TEST(VariantTest, GenericConstruction) {
    variant<int, string> v("literal");
    EXPECT_EQ(v.index(), 1u);
    EXPECT_EQ(v.get<string>(), "literal");
}

TEST(VariantTest, VisitMutable) {
    variant<int, double, string> v(42);
    auto result = v.visit([](auto& val) -> string {
        if (is_same_v<decay_t<decltype(val)>, int>) {
            return to_string(val);
        }
        return "other";
    });
    EXPECT_EQ(result, "42");
}

TEST(VariantTest, VisitConst) {
    const variant<int, string> v(string("const"));
    size_t hash = v.visit([](const auto& val) -> size_t { return neforce::hash<decay_t<decltype(val)>>{}(val); });
    EXPECT_NE(hash, 0u);
}

TEST(VariantTest, IndexAndHoldsAlternative) {
    variant<int, double> v(3.14);
    EXPECT_EQ(v.index(), 1u);
    EXPECT_TRUE(v.holds_alternative<double>());
    EXPECT_FALSE(v.holds_alternative<int>());
}

TEST(VariantTest, GetByIndex) {
    variant<int, double> v(10);
    EXPECT_EQ(v.get<0>(), 10);
    v.get<0>() = 20;
    EXPECT_EQ(v.get<0>(), 20);
}

TEST(VariantTest, GetByIndexConst) {
    const variant<int, double> v(5);
    EXPECT_EQ(v.get<0>(), 5);
}

TEST(VariantTest, GetByIndexThrows) {
    variant<int, double> v(3.14);
    EXPECT_THROW(v.get<0>(), value_exception);
}

TEST(VariantTest, GetByType) {
    variant<int, string> v(string("type"));
    EXPECT_EQ(v.get<string>(), "type");
}

TEST(VariantTest, GetByTypeConst) {
    const variant<int, string> v(42);
    EXPECT_EQ(v.get<int>(), 42);
}

TEST(VariantTest, GetIfByIndex) {
    variant<int, double> v(3.14);
    EXPECT_EQ(v.get_if<0>(), nullptr);
    auto ptr = v.get_if<1>();
    ASSERT_NE(ptr, nullptr);
    EXPECT_EQ(*ptr, 3.14);
}

TEST(VariantTest, GetIfByIndexConst) {
    const variant<int, double> v(2.71);
    auto ptr = v.get_if<1>();
    ASSERT_NE(ptr, nullptr);
    EXPECT_DOUBLE_EQ(*ptr, 2.71);
}

TEST(VariantTest, GetIfByType) {
    variant<int, string> v(string("test"));
    EXPECT_EQ(v.get_if<int>(), nullptr);
    auto p = v.get_if<string>();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(*p, "test");
}

TEST(VariantTest, EmplaceByIndex) {
    variant<int, string> v(10);
    v.emplace<1>(3, 'x');
    EXPECT_EQ(v.index(), 1u);
    EXPECT_EQ(v.get<1>(), "xxx");
}

TEST(VariantTest, EmplaceByType) {
    variant<int, double> v(3.14);
    v.emplace<int>(42);
    EXPECT_EQ(v.get<int>(), 42);
}

TEST(VariantTest, Swap) {
    variant<int, string> v1(100);
    variant<int, string> v2(string("swap"));
    v1.swap(v2);
    EXPECT_EQ(v1.index(), 1u);
    EXPECT_EQ(v1.get<string>(), "swap");
    EXPECT_EQ(v2.index(), 0u);
    EXPECT_EQ(v2.get<int>(), 100);
    v1.swap(v1);
    EXPECT_EQ(v1.get<string>(), "swap");
}

TEST(VariantTest, Equality) {
    variant<int, string> a(42);
    variant<int, string> b(42);
    EXPECT_TRUE(a == b);
    variant<int, string> c(10);
    EXPECT_FALSE(a == c);
    variant<int, string> d(string("x"));
    EXPECT_FALSE(a == d);
}

TEST(VariantTest, LessThan) {
    variant<int, string> a(10);
    variant<int, string> b(20);
    EXPECT_TRUE(a < b);
    variant<int, string> c(string("a"));
    EXPECT_FALSE(a < c);
}

TEST(VariantTest, Hash) {
    variant<int, string> v1(42);
    variant<int, string> v2(42);
    variant<int, string> v3(43);
    EXPECT_EQ(v1.to_hash(), v2.to_hash());
    EXPECT_NE(v1.to_hash(), v3.to_hash());
}

TEST(VariantExternalGetTest, LvalueRef) {
    variant<int, double> v(3.14);
    auto& val = get<1>(v);
    EXPECT_EQ(val, 3.14);
}

TEST(VariantExternalGetTest, ConstLvalueRef) {
    const variant<int, double> v(2.71);
    auto& val = get<1>(v);
    EXPECT_EQ(val, 2.71);
}

TEST(VariantExternalGetTest, RvalueRef) {
    variant<int, string> source(10);
    auto&& val = get<0>(_NEFORCE move(source));
    static_assert(is_same_v<decltype(val), int&&>);
    EXPECT_EQ(val, 10);
}

TEST(VariantExternalGetTest, ConstRvalueRef) {
    const variant<int, string> v(string("tmp"));
    auto&& val = get<1>(static_cast<const variant<int, string>&&>(v));
    static_assert(is_same_v<decltype(val), const string&&>);
    EXPECT_EQ(val, "tmp");
}

TEST(VariantTest, ConstGetAndGetIfIndexMismatchThrowOrReturnNull) {
    const variant<int, double> value(3.14);
    EXPECT_THROW(value.get<0>(), value_exception);
    EXPECT_EQ(value.get_if<0>(), nullptr);
    ASSERT_NE(value.get_if<1>(), nullptr);
    EXPECT_DOUBLE_EQ(*value.get_if<1>(), 3.14);
}

TEST(VariantTest, ComparingDifferentActiveIndicesIsNeverEqualOrLess) {
    variant<int, string> integer_value(3);
    variant<int, string> string_value(string("three"));
    EXPECT_FALSE(integer_value.equal_to(string_value));
    EXPECT_FALSE(integer_value.less_than(string_value));
    EXPECT_FALSE(integer_value == string_value);
    EXPECT_FALSE(integer_value < string_value);
    EXPECT_NE(integer_value, string_value);
}

TEST(VariantTest, EqualVariantsAreNotLess) {
    variant<int, string> equal_a(10);
    variant<int, string> equal_b(10);
    EXPECT_FALSE(equal_a.less_than(equal_b));
    EXPECT_FALSE(equal_a < equal_b);
}

TEST(VariantTest, CopyMoveAssignmentAndVisitCoverEveryAlternative) {
    variant<int, double, string> int_value(1);
    variant<int, double, string> int_copy(int_value);
    EXPECT_EQ(int_copy.get<0>(), 1);
    variant<int, double, string> int_moved(move(int_copy));
    EXPECT_EQ(int_moved.get<0>(), 1);

    variant<int, double, string> double_value(2.5);
    variant<int, double, string> double_copy(double_value);
    EXPECT_DOUBLE_EQ(double_copy.get<1>(), 2.5);
    variant<int, double, string> double_moved(move(double_copy));
    EXPECT_DOUBLE_EQ(double_moved.get<1>(), 2.5);

    variant<int, double, string> string_value(string("text"));
    variant<int, double, string> string_copy(string_value);
    EXPECT_EQ(string_copy.get<2>(), "text");
    variant<int, double, string> string_moved(move(string_copy));
    EXPECT_EQ(string_moved.get<2>(), "text");

    variant<int, double, string> assigned(0);
    assigned = int_value;
    EXPECT_EQ(assigned.get<0>(), 1);
    assigned = double_value;
    EXPECT_DOUBLE_EQ(assigned.get<1>(), 2.5);
    assigned = string_value;
    EXPECT_EQ(assigned.get<2>(), "text");

    variant<int, double, string> move_assigned(0);
    move_assigned = move(int_value);
    EXPECT_EQ(move_assigned.get<0>(), 1);
    move_assigned = move(double_value);
    EXPECT_DOUBLE_EQ(move_assigned.get<1>(), 2.5);
    move_assigned = move(string_value);
    EXPECT_EQ(move_assigned.get<2>(), "text");

    variant<int, double, string> defaulted;
    EXPECT_EQ(defaulted.index(), 0u);
    EXPECT_EQ(defaulted.get<0>(), 0);

    variant<int, double, string> in_place(pass_size_construct_tag<1>{}, 3.5);
    EXPECT_DOUBLE_EQ(in_place.get<1>(), 3.5);
    variant<int, double, string> emplaced(1);
    emplaced.emplace<1>(4.5);
    EXPECT_DOUBLE_EQ(emplaced.get<1>(), 4.5);
    emplaced.emplace<2>(3, 'x');
    EXPECT_EQ(emplaced.get<2>(), "xxx");

    variant<int, double, string> equal_a(1);
    variant<int, double, string> equal_b(1);
    EXPECT_TRUE(equal_a.equal_to(equal_b));
    variant<int, double, string> double_a(2.0);
    variant<int, double, string> double_b(2.0);
    EXPECT_TRUE(double_a.equal_to(double_b));
    variant<int, double, string> string_a(string("a"));
    variant<int, double, string> string_b(string("a"));
    EXPECT_TRUE(string_a.equal_to(string_b));
    variant<int, double, string> string_less(string("a"));
    variant<int, double, string> string_more(string("b"));
    EXPECT_TRUE(string_less.less_than(string_more));
    variant<int, double, string> double_less(1.5);
    variant<int, double, string> double_more(2.5);
    EXPECT_TRUE(double_less.less_than(double_more));
}

TEST(VariantTest, CopyMoveEmplaceAndComparisonCoverEveryVariantAlternativeSet) {
    variant<int, double> int_double_value(1);
    variant<int, double> int_double_copy(int_double_value);
    EXPECT_EQ(int_double_copy.get<0>(), 1);
    variant<int, double> int_double_moved(move(int_double_copy));
    EXPECT_EQ(int_double_moved.get<0>(), 1);
    variant<int, double> double_double_value(2.5);
    variant<int, double> double_double_copy(double_double_value);
    EXPECT_DOUBLE_EQ(double_double_copy.get<1>(), 2.5);
    variant<int, double> double_double_moved(move(double_double_copy));
    EXPECT_DOUBLE_EQ(double_double_moved.get<1>(), 2.5);

    variant<int, string> int_string_value(1);
    variant<int, string> int_string_copy(int_string_value);
    EXPECT_EQ(int_string_copy.get<0>(), 1);
    variant<int, string> int_string_moved(move(int_string_copy));
    EXPECT_EQ(int_string_moved.get<0>(), 1);
    variant<int, string> string_string_value(string("v"));
    variant<int, string> string_string_copy(string_string_value);
    EXPECT_EQ(string_string_copy.get<1>(), "v");
    variant<int, string> string_string_moved(move(string_string_copy));
    EXPECT_EQ(string_string_moved.get<1>(), "v");

    variant<int, double> assign_int(0);
    assign_int = int_double_value;
    EXPECT_EQ(assign_int.get<0>(), 1);
    assign_int = double_double_value;
    EXPECT_DOUBLE_EQ(assign_int.get<1>(), 2.5);
    variant<int, double> move_assign_int(0);
    move_assign_int = move(int_double_value);
    EXPECT_EQ(move_assign_int.get<0>(), 1);
    move_assign_int = move(double_double_value);
    EXPECT_DOUBLE_EQ(move_assign_int.get<1>(), 2.5);

    variant<int, string> assign_string(0);
    assign_string = int_string_value;
    EXPECT_EQ(assign_string.get<0>(), 1);
    assign_string = string_string_value;
    EXPECT_EQ(assign_string.get<1>(), "v");
    variant<int, string> move_assign_string(0);
    move_assign_string = move(int_string_value);
    EXPECT_EQ(move_assign_string.get<0>(), 1);
    move_assign_string = move(string_string_value);
    EXPECT_EQ(move_assign_string.get<1>(), "v");

    variant<int, double> in_place_double(pass_size_construct_tag<1>{}, 3.5);
    EXPECT_DOUBLE_EQ(in_place_double.get<1>(), 3.5);
    variant<int, string> in_place_string(pass_size_construct_tag<1>{}, 2, 'x');
    EXPECT_EQ(in_place_string.get<1>(), "xx");
    variant<int, string> in_place_list(pass_size_construct_tag<1>{}, std::initializer_list<char>{'a', 'b'});
    EXPECT_EQ(in_place_list.get<1>(), "ab");
    variant<int, double, string> in_place_full_list(pass_size_construct_tag<2>{},
                                                    std::initializer_list<char>{'q', 'r'});
    EXPECT_EQ(in_place_full_list.get<2>(), "qr");

    variant<int, double> emplaced_double(1);
    emplaced_double.emplace<1>(4.5);
    EXPECT_DOUBLE_EQ(emplaced_double.get<1>(), 4.5);
    emplaced_double.emplace<0>(5);
    EXPECT_EQ(emplaced_double.get<0>(), 5);

    variant<int, string> emplaced_string(1);
    emplaced_string.emplace<1>(3, 'y');
    EXPECT_EQ(emplaced_string.get<1>(), "yyy");
    emplaced_string.emplace<0>(6);
    EXPECT_EQ(emplaced_string.get<0>(), 6);

    variant<int, double, string> emplaced_full(1);
    emplaced_full.emplace<0>(7);
    EXPECT_EQ(emplaced_full.get<0>(), 7);
    emplaced_full.emplace<1>(8.5);
    EXPECT_DOUBLE_EQ(emplaced_full.get<1>(), 8.5);
    emplaced_full.emplace<2>(3, 'z');
    EXPECT_EQ(emplaced_full.get<2>(), "zzz");

    const variant<int, double> const_int_double(int_double_moved);
    const variant<int, double> const_double_double(double_double_moved);
    const variant<int, string> const_int_string(int_string_moved);
    const variant<int, string> const_string_string(string_string_moved);
    EXPECT_TRUE(const_int_double.equal_to(variant<int, double>(1)));
    EXPECT_TRUE(const_double_double.equal_to(variant<int, double>(2.5)));
    EXPECT_TRUE(const_int_string.equal_to(variant<int, string>(1)));
    EXPECT_TRUE(const_string_string.equal_to(variant<int, string>(string("v"))));
    EXPECT_TRUE(const_int_double.less_than(variant<int, double>(2)));
    EXPECT_TRUE(const_double_double.less_than(variant<int, double>(3.0)));
    EXPECT_TRUE(const_int_string.less_than(variant<int, string>(2)));
    EXPECT_TRUE(const_string_string.less_than(variant<int, string>(string("w"))));
}

TEST(VariantTest, IntegerLessThanCoversThreeAlternativeVisitorBranch) {
    variant<int, double, string> smaller(1);
    variant<int, double, string> larger(2);
    EXPECT_TRUE(smaller.less_than(larger));
    EXPECT_FALSE(larger.less_than(smaller));
}
