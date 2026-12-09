#include <NeForce/core/reflect/any.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(ReflectMetaAny, DefaultConstructorEmpty) {
    meta_any a;
    EXPECT_FALSE(a.has_value());
    EXPECT_EQ(a.type_id(), 0u);
}

TEST(ReflectMetaAny, ConstructInt) {
    meta_any a(42);
    EXPECT_TRUE(a.has_value());
    EXPECT_NE(a.type_id(), 0u);
    EXPECT_EQ(a.type_id(), type_id_for<int>());
}

TEST(ReflectMetaAny, ConstructDouble) {
    meta_any a(3.14);
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type_id(), type_id_for<double>());
}

TEST(ReflectMetaAny, ConstructString) {
    meta_any a(string("hello"));
    EXPECT_TRUE(a.has_value());
}

TEST(ReflectMetaAny, CastIntValid) {
    meta_any a(42);
    auto* p = a.cast<int>();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(*p, 42);
}

TEST(ReflectMetaAny, CastIntInvalidType) {
    meta_any a(42);
    auto* p = a.cast<double>();
    EXPECT_EQ(p, nullptr);
}

TEST(ReflectMetaAny, GetInt) {
    meta_any a(100);
    EXPECT_EQ(a.get<int>(), 100);
}

TEST(ReflectMetaAny, ConvertReturnsCopy) {
    meta_any a(50);
    int val = a.convert<int>();
    EXPECT_EQ(val, 50);
}

TEST(ReflectMetaAny, CanCastTrue) {
    meta_any a(3.14);
    EXPECT_TRUE(a.can_cast<double>());
    EXPECT_FALSE(a.can_cast<int>());
}

TEST(ReflectMetaAny, CopyConstruct) {
    meta_any a(42);
    meta_any b(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(b.get<int>(), 42);
    EXPECT_EQ(b.type_id(), a.type_id());
}

TEST(ReflectMetaAny, CopyAssignment) {
    meta_any a(42);
    meta_any b;
    b = a;
    EXPECT_TRUE(b.has_value());
    EXPECT_EQ(b.get<int>(), 42);
}

TEST(ReflectMetaAny, MoveConstruct) {
    meta_any a(string("hello"));
    meta_any b(move(a));
    EXPECT_TRUE(b.has_value());
}

TEST(ReflectMetaAny, MoveAssignment) {
    meta_any a(3.14);
    meta_any b;
    b = move(a);
    EXPECT_TRUE(b.has_value());
    EXPECT_TRUE(b.can_cast<double>());
}

TEST(ReflectMetaAny, ResetClearsValue) {
    meta_any a(42);
    a.reset();
    EXPECT_FALSE(a.has_value());
    EXPECT_EQ(a.type_id(), 0u);
}

TEST(ReflectMetaAny, Swap) {
    meta_any a(42);
    meta_any b(3.14);
    swap(a, b);
    EXPECT_EQ(a.get<double>(), 3.14);
    EXPECT_EQ(b.get<int>(), 42);
}

TEST(ReflectMetaAny, SboSmallType) {
    meta_any a(42);
    EXPECT_TRUE(a.has_value());
    auto* p = a.cast<int>();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(*p, 42);
}
