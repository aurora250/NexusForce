#include <NeForce/core/string/codepoint.hpp>
#include <NeForce/core/string/width.hpp>
#include <NeForce/tui/dom/text_layout.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiWidthTest, AsciiCountsOneCell) {
    EXPECT_EQ(text_display_width("hello"), 5);
    EXPECT_EQ(text_display_width(""), 0);
    EXPECT_EQ(text_display_width("a b"), 3);
}

TEST(TuiWidthTest, CjkCountsTwoCells) {
    EXPECT_EQ(text_display_width("\xe4\xbd\xa0\xe5\xa5\xbd"), 4);
    EXPECT_EQ(text_display_width("\xe3\x81\x82"), 2);
    EXPECT_EQ(text_display_width("\xed\x95\x9c"), 2);
}

TEST(TuiWidthTest, EmojiPresentationCountsTwoCells) {
    EXPECT_EQ(text_display_width("\xf0\x9f\x98\x80"), 2);
    EXPECT_EQ(text_display_width("\xf0\x9f\x90\x8b"), 2);
    EXPECT_EQ(text_display_width("a\xf0\x9f\x98\x80"
                                 "b"),
              4);
}

TEST(TuiWidthTest, TextDefaultSymbolsCountOneCell) {
    EXPECT_EQ(text_display_width("\xe2\x9a\xa0"), 1);
    EXPECT_EQ(text_display_width("\xe2\x9c\xb3"), 1);
    EXPECT_EQ(text_display_width("\xe2\x9d\xa4"), 1);
    EXPECT_EQ(text_display_width("\xe2\x9c\x82"), 1);
}

TEST(TuiWidthTest, CombiningMarksAndSelectorsAreZeroWidth) {
    EXPECT_EQ(text_display_width("e\xcc\x81"), 1);
    EXPECT_EQ(text_display_width("\xe2\x80\x8b"), 0);
}

TEST(TuiWidthTest, TextDefaultEmojiWithVs16StaysNarrow) {
    // Width is computed per code point; a variation-selector sequence that
    // upgrades a text-default emoji needs grapheme context and is not widened.
    EXPECT_EQ(text_display_width("\xe2\x9d\xa4\xef\xb8\x8f"), 1);
}

TEST(TuiWidthTest, MixedLine) { EXPECT_EQ(text_display_width("\xe4\xbd\xa0 ok \xf0\x9f\x98\x80"), 2 + 4 + 2); }

TEST(TuiWidthTest, LayoutHonoursWideGlyphs) {
    const text_layout lay = layout_text("\xe4\xbd\xa0\xe4\xbd\xa0\xe4\xbd\xa0", 4, style::wrap_mode::character);
    ASSERT_EQ(lay.lines.size(), 2u);
    EXPECT_EQ(lay.lines[0].end, 6u);
}

TEST(TuiWidthTest, LayoutKeepsEmojiOnOneRow) {
    const text_layout lay = layout_text("\xf0\x9f\x98\x80\xf0\x9f\x98\x80", 4, style::wrap_mode::character);
    ASSERT_EQ(lay.lines.size(), 1u);
}

TEST(TextWidthCoreTest, WidthIsUsableWithoutTheTuiLayer) {
    EXPECT_EQ(text_display_width(string_view{"abc"}), 3);
    EXPECT_EQ(text_display_width(string_view{"\xe4\xb8\xad"}), 2);
    EXPECT_EQ(text_display_width(string_view{"e\xcc\x81"}), 1);
    EXPECT_EQ(text_display_width(string_view{}), 0);
}

TEST(TextWidthCoreTest, ControlsAndLongAsciiRuns) {
    EXPECT_EQ(text_display_width("\x01"), 1);
    EXPECT_EQ(text_display_width("\x7f"), 1);
    EXPECT_EQ(text_display_width("\t\n\r"), 3);
    EXPECT_EQ(text_display_width((string(33, 'a')).view()), 33);
    EXPECT_EQ(text_display_width((string(17, 'a')).view()), 17);
    EXPECT_EQ(text_display_width((string(16, 'a')).view()), 16);
    EXPECT_EQ(text_display_width((string(20, 'a') + "\xe4\xbd\xa0").view()), 22);
    EXPECT_EQ(text_display_width(("\xe4\xbd\xa0" + string(20, 'a')).view()), 22);
    EXPECT_EQ(text_display_width((string(600, 'a') + "\xe4\xbd\xa0").view()), 602);
}

TEST(TextWidthCoreTest, CacheReuseAndLongNonAscii) {
    const string cjk = "\xe4\xbd\xa0\xe5\xa5\xbd\xe3\x81\x82";
    EXPECT_EQ(text_display_width(cjk.view()), 6);
    EXPECT_EQ(text_display_width(cjk.view()), 6);
    EXPECT_EQ(text_display_width(string_view("a\xf0\x9f\x98\x80"
                                             "b")),
              4);
    EXPECT_EQ(text_display_width(string_view("a\xf0\x9f\x98\x80"
                                             "b")),
              4);
    const string long_text = string(520, 'x') + "\xe4\xb8\xad";
    EXPECT_EQ(text_display_width(long_text.view()), 522);
}

TEST(TextWidthCoreTest, DisplayTruncateHandlesMarginsAndWideGlyphs) {
    EXPECT_EQ(display_truncate("abc", 0), "");
    EXPECT_EQ(display_truncate("abc", -2), "");
    EXPECT_EQ(display_truncate("", 5), "");
    EXPECT_EQ(display_truncate("hello", 3), "hel");
    EXPECT_EQ(display_truncate("hello", 10), "hello");
    EXPECT_EQ(display_truncate("\xe4\xbd\xa0\xe5\xa5\xbd", 4), "\xe4\xbd\xa0\xe5\xa5\xbd");
    EXPECT_EQ(display_truncate("\xe4\xbd\xa0\xe5\xa5\xbd", 3), "\xe4\xbd\xa0");
    EXPECT_EQ(display_truncate("\xe4\xbd\xa0\xe5\xa5\xbd", 1), "");
    EXPECT_EQ(display_truncate("e\xcc\x81x", 1), "e\xcc\x81");
    EXPECT_EQ(display_truncate("\xf0\x9f\x98\x80x", 1), "");
    EXPECT_EQ(display_truncate("\xf0\x9f\x98\x80x", 2), "\xf0\x9f\x98\x80");
    EXPECT_EQ(display_truncate("\xf0\x9f\x98\x80x", 3), "\xf0\x9f\x98\x80x");
}

TEST(TextWidthCoreTest, DisplayFitPadsAndAligns) {
    EXPECT_EQ(display_fit("abc", 0), "");
    EXPECT_EQ(display_fit("abc", -1, true), "");
    EXPECT_EQ(display_fit("abc", 3), "abc");
    EXPECT_EQ(display_fit("hello", 3), "hel");
    EXPECT_EQ(display_fit("\xe4\xbd\xa0\xe5\xa5\xbd", 3), "\xe4\xbd\xa0");
    EXPECT_EQ(display_fit("ab", 5), "ab   ");
    EXPECT_EQ(display_fit("ab", 5, true), "   ab");
    EXPECT_EQ(display_fit("", 3), "   ");
    EXPECT_EQ(display_fit("", 3, true), "   ");
    EXPECT_EQ(display_fit("e\xcc\x81", 3), "e\xcc\x81  ");
    EXPECT_EQ(display_fit("e\xcc\x81", 1), "e\xcc\x81");
    EXPECT_EQ(display_fit("\xf0\x9f\x98\x80", 4, true), "  \xf0\x9f\x98\x80");
}
