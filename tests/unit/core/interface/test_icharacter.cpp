#include <NeForce/core/interface/icharacter.hpp>
#include <NeForce/core/string/utf.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ICharacterTest, NullCharacterConvertsToFalseAndOtherCodeUnitsToTrue) {
    const icharacter<package_t<char>, char>& zero = package_t<char>{'\0'};
    const icharacter<package_t<char16_t>, char16_t>& nonzero = package_t<char16_t>{u'\u03A9'};
    EXPECT_FALSE(static_cast<bool>(zero));
    EXPECT_TRUE(static_cast<bool>(nonzero));
}

TEST(ICharacterTest, StringViewConversionPreservesEmbeddedNulAndSupplementaryCharacter) {
    const u16string_view source(u"A\0\U0001F642", 4);
    const u32string converted = neforce::to_u32string(source);
    ASSERT_EQ(converted.size(), 3u);
    EXPECT_EQ(converted[0], U'A');
    EXPECT_EQ(converted[1], U'\0');
    EXPECT_EQ(converted[2], U'\U0001F642');
    EXPECT_EQ(neforce::to_u16string(converted.view()).view(), source);
    EXPECT_TRUE(neforce::to_u32string(u16string_view{}).empty());
}
