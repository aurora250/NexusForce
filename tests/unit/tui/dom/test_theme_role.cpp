#include <NeForce/tui/dom/theme_role.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiThemeRoleTest, NameRoundTrip) {
    EXPECT_EQ(theme_role_count, 81u);
    EXPECT_EQ(theme_role_name(theme_role::auto_accept), "autoAccept");
    EXPECT_EQ(theme_role_name(theme_role::prompt_border), "promptBorder");
    EXPECT_EQ(theme_role_name(theme_role::rate_limit_fill), "rate_limit_fill");
    EXPECT_EQ(theme_role_name(static_cast<theme_role>(200)), string_view{});
}

TEST(TuiThemeRoleTest, ParseName) {
    const auto role = parse_theme_role("toolCardBackground");
    ASSERT_TRUE(role.has_value());
    EXPECT_EQ(*role, theme_role::tool_card_background);
    EXPECT_EQ(*parse_theme_role("ACCENT"), theme_role::accent);
    EXPECT_FALSE(parse_theme_role("no-such-role").has_value());
}

TEST(TuiThemeRoleTest, PaletteNames) {
    EXPECT_EQ(palette_name(theme_palette_id::dark), "dark");
    EXPECT_EQ(palette_name(theme_palette_id::pink_night), "pink-night");
    EXPECT_EQ(palette_name(theme_palette_id::count_), string_view{});
}
