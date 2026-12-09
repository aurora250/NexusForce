#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <NeForce/tui/screen.hpp>
#include <gtest/gtest.h>
#include "tui_snapshot.hpp"
using namespace neforce;
using namespace neforce::tui;

namespace {
    text_span span_of(const string& content, tui::style st = {}) { return text_span{content, _NEFORCE move(st)}; }

    tui::style color_style(const _NEFORCE color& c) {
        tui::style st;
        st.fg = c;
        return st;
    }
} // namespace


TEST(TuiScreenCursorTest, IdleScreenProducesNoOutput) {
    screen scr(10, 3);
    screen prev(10, 3);

    const string out = scr.to_string(prev);
    EXPECT_TRUE(out.empty());
}

TEST(TuiScreenCursorTest, HiddenCursorEmitsHideSequenceWhenContentChanges) {
    screen scr(10, 3);
    screen prev(10, 3);
    scr.fast_cell_at(0, 0).character = "x";

    const string out = scr.to_string(prev);
    EXPECT_TRUE(out.find("\033[?25l"_sv) != string_view::npos);
    EXPECT_TRUE(out.find("\033[?25h"_sv) == string_view::npos);
}

TEST(TuiScreenCursorTest, VisibleCursorEmitsPositionShapeAndShow) {
    screen scr(10, 3);
    screen prev(10, 3);

    cursor c;
    c.x = 2;
    c.y = 1;
    c.shape = cursor::shape::bar_blinking;
    scr.set_cursor(c);

    const string out = scr.to_string(prev);
    EXPECT_TRUE(out.find("\033[2;3H"_sv) != string::npos);
    EXPECT_TRUE(out.find("\033[5 q"_sv) != string::npos);
    EXPECT_TRUE(out.find("\033[?25h"_sv) != string::npos);
}

TEST(TuiScreenCursorTest, CursorPositionIsClampedToSurface) {
    screen scr(4, 2);
    screen prev(4, 2);

    cursor c;
    c.x = 99;
    c.y = 99;
    c.shape = cursor::shape::block;
    scr.set_cursor(c);

    const string out = scr.to_string(prev);
    EXPECT_TRUE(out.find("\033[2;4H"_sv) != string::npos);
}

TEST(TuiScreenHyperlinkTest, RegisterHyperlinkDeduplicates) {
    screen scr(4, 2);

    const uint8_t first = scr.register_hyperlink(string("https://example.com"));
    const uint8_t second = scr.register_hyperlink(string("https://example.com"));
    const uint8_t third = scr.register_hyperlink(string("https://other.example"));

    EXPECT_EQ(first, second);
    EXPECT_NE(first, third);
    EXPECT_EQ(scr.hyperlink(first), "https://example.com"_sv);
    EXPECT_EQ(scr.hyperlink(third), "https://other.example"_sv);
}

TEST(TuiScreenTest, SurfaceDimensions) {
    surface s(80, 24);
    EXPECT_EQ(s.dimx(), 80);
    EXPECT_EQ(s.dimy(), 24);
}

TEST(TuiScreenTest, SurfaceCellAccess) {
    surface s(10, 5);
    s.cell_at(3, 2).character = "X";
    EXPECT_EQ(s.cell_at(3, 2).character, "X");
}

TEST(TuiScreenTest, SurfaceClearResetsCells) {
    surface s(5, 3);
    s.cell_at(1, 1).character = "A";
    s.cell_at(1, 1).bold = true;
    s.clear();
    EXPECT_EQ(s.cell_at(1, 1).character, " ");
    EXPECT_FALSE(s.cell_at(1, 1).bold);
}

TEST(TuiScreenTest, CellVisuallyEqual) {
    cell a, b;
    a.character = "X";
    b.character = "X";
    EXPECT_TRUE(a.visually_equal(b));

    b.bold = true;
    EXPECT_FALSE(a.visually_equal(b));
}

TEST(TuiScreenTest, ScreenCursorDefault) {
    screen scr(10, 10);
    EXPECT_EQ(scr.cursor().x, 0);
    EXPECT_EQ(scr.cursor().y, 0);
}

TEST(TuiScreenTest, ScreenSetCursor) {
    screen scr(10, 10);
    cursor c;
    c.x = 5;
    c.y = 3;
    scr.set_cursor(c);
    EXPECT_EQ(scr.cursor().x, 5);
    EXPECT_EQ(scr.cursor().y, 3);
}

TEST(TuiScreenTest, ScreenResize) {
    screen scr(10, 10);
    scr.resize(120, 40);
    EXPECT_EQ(scr.dimx(), 120);
    EXPECT_EQ(scr.dimy(), 40);
}

TEST(TuiScreenTest, ScreenHyperlink) {
    screen scr(10, 10);
    auto id = scr.register_hyperlink("https://example.com");
    EXPECT_GT(id, 0u);
    EXPECT_EQ(scr.hyperlink(id), "https://example.com");
}

TEST(TuiScreenTest, ScreenClearResetsCursor) {
    screen scr(10, 10);
    scr.set_cursor(cursor{3, 5});
    scr.clear();
    EXPECT_EQ(scr.cursor().x, 0);
    EXPECT_EQ(scr.cursor().y, 0);
}


TEST(TuiScreenPlaintextTest, EmptyScreen) {
    screen s(10, 5);
    s.clear();
    string plain = s.to_plaintext();
    EXPECT_TRUE(plain.find_first_not_of('\n') == string::npos);
}

TEST(TuiScreenPlaintextTest, SingleChar) {
    screen s(10, 3);
    s.clear();
    s.fast_cell_at(0, 0).character = "X";
    string plain = s.to_plaintext();
    EXPECT_EQ(plain, "X");
}

TEST(TuiScreenPlaintextTest, MultiLine) {
    screen s(10, 4);
    s.clear();
    s.fast_cell_at(2, 0).character = "A";
    s.fast_cell_at(5, 2).character = "B";
    string plain = s.to_plaintext();
    EXPECT_NE(plain.find("A"), string::npos);
    EXPECT_NE(plain.find("B"), string::npos);
}

TEST(TuiScreenPlaintextTest, TrailingSpacesTrimmed) {
    screen s(20, 2);
    s.clear();
    s.fast_cell_at(0, 0).character = "H";
    s.fast_cell_at(1, 0).character = "i";
    string plain = s.to_plaintext();
    EXPECT_EQ(plain, "Hi");
}

TEST(TuiScreenPlaintextTest, AutomergedCellsSkipped) {
    screen s(10, 2);
    s.clear();
    s.fast_cell_at(0, 0).character = "\xe4\xb8\xad";
    s.fast_cell_at(1, 0).automerge = true;
    string plain = s.to_plaintext();
    EXPECT_EQ(plain, "\xe4\xb8\xad");
}

TEST(TuiRichTextTest, SpansCarryTheirOwnStyle) {
    tui::style bold_style;
    bold_style.bold = true;

    const element el = element::rich_text({span_of("a"), span_of("b", bold_style), span_of("c")});
    ASSERT_EQ(el.kind(), element::kind::rich_text);
    ASSERT_EQ(el.spans().size(), 3U);
    EXPECT_EQ(el.spans()[1].content, "b");
    EXPECT_TRUE(el.spans()[1].style.bold.value());
    EXPECT_FALSE(el.spans()[0].style.bold.has_value());
}

TEST(TuiRichTextTest, LayoutMeasuresConcatenatedWidthAndWraps) {
    const element el = element::rich_text({span_of("abc"), span_of(" def")});

    const auto wide = compute_layout(el, 40, 5);
    ASSERT_EQ(wide.size(), 1U);
    EXPECT_EQ(wide[0].w, 7);
    EXPECT_EQ(wide[0].h, 1);

    const auto narrow = compute_layout(el, 3, 5);
    ASSERT_EQ(narrow.size(), 1U);
    EXPECT_EQ(narrow[0].h, 2);
}

TEST(TuiRichTextTest, RendersMixedStylesIntoDistinctCells) {
    const element tree = element::rich_text({span_of("ERR", color_style(_NEFORCE color::red())), span_of(" ok")},
                                            style{}, style::wrap_mode::word);

    screen scr(10, 1);
    tui::renderer r(scr, dark_theme, 10, 1);
    r.render(tree, compute_layout(tree, 10, 1), false);

    EXPECT_EQ(scr.to_plaintext(), "ERR ok");
    EXPECT_EQ(scr.fast_cell_at(0, 0).foreground, _NEFORCE color::red());
    EXPECT_NE(scr.fast_cell_at(4, 0).foreground, _NEFORCE color::red());
}

TEST(TuiRichTextTest, BaseStyleIsMergedUnderSpanStyle) {
    tui::style base;
    base.italic = true;
    tui::style span;
    span.bold = true;

    const element tree = element::rich_text({span_of("x", span)}, base);
    screen scr(2, 1);
    tui::renderer r(scr, dark_theme, 2, 1);
    r.render(tree, compute_layout(tree, 2, 1), false);

    EXPECT_TRUE(scr.fast_cell_at(0, 0).bold);
    EXPECT_TRUE(scr.fast_cell_at(0, 0).italic);
}


TEST(TuiScreenDiffTest, RelativeCursorMoveAccountsForCursorColumn) {
    screen current(12, 1);
    screen previous(12, 1);
    previous.fast_cell_at(0, 0).character = "a";
    current.fast_cell_at(0, 0).character = "b";
    current.fast_cell_at(5, 0).character = "c";

    const string out = current.to_string(previous);
    // Cursor is at column 1 after "b"; reaching cell 5 needs four columns, not five.
    EXPECT_NE(out.find("\033[4C"), string::npos);
    EXPECT_EQ(out.find("\033[5C"), string::npos);
}

TEST(TuiScreenDiffTest, RelativeCursorMoveAccountsForWideGlyphRun) {
    screen current(12, 1);
    screen previous(12, 1);
    current.fast_cell_at(0, 0).character = "\xe4\xbd\xa0";
    current.fast_cell_at(1, 0).automerge = true;
    current.fast_cell_at(5, 0).character = "c";

    const string out = current.to_string(previous);
    // The wide glyph occupies columns 0-1, so reaching cell 5 needs three columns, not four.
    EXPECT_NE(out.find("\033[3C"), string::npos);
    EXPECT_EQ(out.find("\033[4C"), string::npos);
}

TEST(TuiColorDepthTest, Ansi16UsesBasicSgrCodes) {
    screen scr(2, 1);
    scr.set_color_depth(color_depth::ansi16);
    scr.fast_cell_at(0, 0).foreground = _NEFORCE color::red();
    scr.fast_cell_at(0, 0).character = "x";

    screen prev(2, 1);
    prev.set_color_depth(color_depth::ansi16);
    const string out = scr.to_string(prev);

    EXPECT_TRUE(out.view().find("\033[31m"_sv) != string_view::npos);
}

TEST(TuiColorDepthTest, Ansi256UsesPaletteSgr) {
    screen scr(2, 1);
    scr.fast_cell_at(0, 0).foreground = _NEFORCE color::red();
    scr.fast_cell_at(0, 0).character = "x";

    screen prev(2, 1);
    const string out = scr.to_string(prev);

    EXPECT_TRUE(out.view().find("\033[38;5;"_sv) != string_view::npos);
}

TEST(TuiColorDepthTest, TruecolorEmitsTwentyFourBitSgr) {
    screen scr(2, 1);
    scr.set_color_depth(color_depth::truecolor);
    scr.fast_cell_at(0, 0).foreground = _NEFORCE color{1, 2, 3};
    scr.fast_cell_at(0, 0).character = "x";

    screen prev(2, 1);
    prev.set_color_depth(color_depth::truecolor);
    const string out = scr.to_string(prev);

    EXPECT_TRUE(out.view().find("\033[38;2;1;2;3m"_sv) != string_view::npos);
}
