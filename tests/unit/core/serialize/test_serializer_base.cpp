#include <NeForce/core/serialize/serializer_base.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SerializerBaseTest, ClassifiesCharacterArithmeticAndStringIndependently) {
    using reflect::type_id_for;
    EXPECT_TRUE(serialize::is_arithmetic_type(type_id_for<bool>()));
    EXPECT_TRUE(serialize::is_arithmetic_type(type_id_for<long double>()));
    EXPECT_TRUE(serialize::is_arithmetic_type(type_id_for<char16_t>()));
    EXPECT_TRUE(serialize::is_char_type(type_id_for<char32_t>()));
    EXPECT_FALSE(serialize::is_char_type(type_id_for<unsigned char>()));
    EXPECT_FALSE(serialize::is_arithmetic_type(type_id_for<int*>()));
    EXPECT_TRUE(serialize::is_string_type(type_id_for<string>()));
    EXPECT_FALSE(serialize::is_string_type(type_id_for<string_view>()));
}

TEST(SerializerBaseTest, DefaultContextExcludesTransientFieldsAndUsesVersionZero) {
    const serialize::serialize_context context;
    EXPECT_FALSE(context.include_transient);
    EXPECT_FALSE(context.pretty);
    EXPECT_EQ(context.version, 0u);
}
