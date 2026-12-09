#include <NeForce/tui/dom/element.hpp>
#include <NeForce/tui/dom/style.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiStyleTest, MergeFgOverrides) {
    tui::style base;
    base.fg = color::white();
    base.bg = color::black();

    tui::style over;
    over.fg = color::red();

    auto merged = tui::style::merge(base, over);
    EXPECT_EQ(merged.fg.value(), color::red());
    EXPECT_EQ(merged.bg.value(), color::black());
}

TEST(TuiStyleTest, MergeBoolFlagsPreserve) {
    tui::style base;
    base.bold = true;

    tui::style over;
    over.underline = true;

    auto merged = tui::style::merge(base, over);
    EXPECT_TRUE(merged.bold.value_or(false));
    EXPECT_TRUE(merged.underline.value_or(false));
}

TEST(TuiStyleTest, MergePaddingOverrides) {
    tui::style base;
    using padding = struct style::padding;
    base.padding = padding{1, 1, 1, 1};

    tui::style over;
    over.padding = padding{2, 3, 4, 5};

    auto merged = tui::style::merge(base, over);
    EXPECT_EQ(merged.padding->top, 2);
    EXPECT_EQ(merged.padding->right, 3);
    EXPECT_EQ(merged.padding->bottom, 4);
    EXPECT_EQ(merged.padding->left, 5);
}

TEST(TuiStyleTest, ThemeButtonPrimary) {
    auto s = dark_theme.button_style(style::variant::primary);
    EXPECT_EQ(s.bg.value(), color::cyan());
    EXPECT_TRUE(s.bold.value_or(false));
}

TEST(TuiStyleTest, ThemeButtonDanger) {
    auto s = dark_theme.button_style(style::variant::danger);
    EXPECT_EQ(s.fg.value(), color::red());
    EXPECT_TRUE(s.bold.value_or(false));
}

TEST(TuiStyleTest, ThemeInputFocused) {
    auto s = dark_theme.input_style(true);
    EXPECT_EQ(*s.border, style::border::single);
    EXPECT_EQ(s.borderColor.value(), color::cyan());
}

TEST(TuiStyleTest, ThemeInputUnfocused) {
    auto s = dark_theme.input_style(false);
    EXPECT_EQ(*s.border, style::border::single);
    EXPECT_EQ(s.borderColor.value(), dark_theme.border);
}


TEST(TuiWithStyleTest, MergesForeground) {
    auto el = element::text("test");
    style s;
    s.fg = color::red();
    el.with_style(s);
    EXPECT_EQ(el.style().fg.value(), color::red());
}

TEST(TuiWithStyleTest, DoesNotOverwriteExistingUnrelatedFields) {
    auto el = element::text("test");
    style base;
    base.bold = true;
    el.with_style(base);

    style over;
    over.italic = true;
    el.with_style(over);

    EXPECT_TRUE(el.style().bold.value_or(false));
    EXPECT_TRUE(el.style().italic.value_or(false));
}
