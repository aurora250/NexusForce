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
