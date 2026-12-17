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

TEST(ReflectMetaAny, LargeTypeExternalStorageOperations) {
    struct large_value {
        int values[8];
        explicit large_value(int base = 0) {
            for (int i = 0; i < 8; ++i) {
                values[i] = base + i;
            }
        }
    };
    meta_any a(large_value(10));
    EXPECT_TRUE(a.has_value());
    EXPECT_EQ(a.type_id(), type_id_for<large_value>());
    EXPECT_NE(a.raw(), nullptr);
    const meta_any& const_a = a;
    EXPECT_EQ(const_a.raw(), a.raw());
    ASSERT_NE(a.cast<large_value>(), nullptr);
    ASSERT_NE(const_a.cast<large_value>(), nullptr);
    EXPECT_EQ(a.get<large_value>().values[7], 17);
    EXPECT_EQ(const_a.get<large_value>().values[0], 10);
    EXPECT_TRUE(a.can_cast<large_value>());
    EXPECT_FALSE(a.can_cast<int>());

    meta_any copy(a);
    EXPECT_EQ(copy.get<large_value>().values[3], 13);
    meta_any assigned;
    assigned = copy;
    EXPECT_EQ(assigned.get<large_value>().values[4], 14);

    meta_any moved(move(a));
    EXPECT_TRUE(moved.has_value());
    EXPECT_FALSE(a.has_value());
    meta_any move_assigned;
    move_assigned = move(moved);
    EXPECT_EQ(move_assigned.get<large_value>().values[0], 10);

    meta_any emplaced;
    emplaced.emplace<large_value>(20);
    EXPECT_EQ(emplaced.convert<large_value>().values[0], 20);

    meta_any text(string("copy me"));
    meta_any text_copy(text);
    EXPECT_EQ(text_copy.get<string>(), "copy me");
    EXPECT_EQ(text_copy.raw(), text_copy.cast<string>());
}

TEST(ReflectMetaAny, EmptyConstInvalidAndSwapBranches) {
    meta_any empty;
    EXPECT_EQ(empty.raw(), nullptr);
    meta_any empty_for_const;
    const meta_any& const_empty = empty_for_const;
    EXPECT_EQ(const_empty.raw(), nullptr);
    EXPECT_EQ(const_empty.cast<int>(), nullptr);
    EXPECT_EQ(empty.cast<int>(), nullptr);
    EXPECT_THROW((void) empty.get<int>(), typecast_exception);
    EXPECT_THROW((void) const_empty.get<int>(), typecast_exception);
    EXPECT_THROW((void) empty.convert<int>(), typecast_exception);

    meta_any copy_of_empty(empty);
    EXPECT_FALSE(copy_of_empty.has_value());
    meta_any move_of_empty(move(empty));
    EXPECT_FALSE(move_of_empty.has_value());

    meta_any a(1);
    meta_any b(2.5);
    a = a;
    a = move(a);
    swap(a, a);
    EXPECT_EQ(a.get<int>(), 1);
    swap(a, b);
    EXPECT_EQ(a.get<double>(), 2.5);
    EXPECT_EQ(b.get<int>(), 1);

    const meta_any const_value(7);
    EXPECT_EQ(const_value.get<int>(), 7);
    EXPECT_EQ(const_value.convert<int>(), 7);
    EXPECT_THROW((void) const_value.get<double>(), typecast_exception);
    EXPECT_THROW((void) const_value.convert<double>(), typecast_exception);

    meta_any reset_me(9);
    reset_me.reset();
    reset_me.reset();
    EXPECT_FALSE(reset_me.has_value());
}
