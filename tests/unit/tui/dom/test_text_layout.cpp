#include <NeForce/tui/dom/text_layout.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiTextLayoutTest, WordWrapBreaksAtSpacesAndDropsThem) {
    const auto lay = layout_text("aaa bbb ccc"_sv, 7, style::wrap_mode::word);

    ASSERT_EQ(lay.lines.size(), 2U);
    EXPECT_EQ(lay.lines[0].begin, 0U);
    EXPECT_EQ(lay.lines[0].end, 7U);
    EXPECT_EQ(lay.lines[1].begin, 8U);
    EXPECT_EQ(lay.lines[1].end, 11U);
}

TEST(TuiTextLayoutTest, CharacterWrapBreaksAnywhere) {
    const auto lay = layout_text("abcdefgh"_sv, 3, style::wrap_mode::character);

    ASSERT_EQ(lay.lines.size(), 3U);
    EXPECT_EQ(lay.lines[0].end, 3U);
    EXPECT_EQ(lay.lines[1].begin, 3U);
    EXPECT_EQ(lay.lines[2].end, 8U);
}

TEST(TuiTextLayoutTest, NoneModeOnlyBreaksAtNewlines) {
    const auto lay = layout_text("abcdef\ngh"_sv, 2, style::wrap_mode::none);

    ASSERT_EQ(lay.lines.size(), 2U);
    EXPECT_EQ(lay.lines[0].end, 6U);
    EXPECT_EQ(lay.lines[1].begin, 7U);
}

TEST(TuiTextLayoutTest, WideCharactersCountTwoColumns) {
    const auto lay = layout_text("中文测试"_sv, 4, style::wrap_mode::character);

    ASSERT_EQ(lay.lines.size(), 2U);
    EXPECT_EQ(lay.lines[0].end, 6U);
    EXPECT_EQ(lay.lines[1].end, 12U);
}

TEST(TuiTextLayoutTest, CaretPositionMapsOffsetToRowAndColumn) {
    const auto lay = layout_text("aaa bbb ccc"_sv, 7, style::wrap_mode::word);

    int row = 0;
    int col = 0;
    caret_position(lay, "aaa bbb ccc"_sv, 0, row, col);
    EXPECT_EQ(row, 0);
    EXPECT_EQ(col, 0);

    caret_position(lay, "aaa bbb ccc"_sv, 3, row, col);
    EXPECT_EQ(row, 0);
    EXPECT_EQ(col, 3);

    caret_position(lay, "aaa bbb ccc"_sv, 8, row, col);
    EXPECT_EQ(row, 1);
    EXPECT_EQ(col, 0);

    caret_position(lay, "aaa bbb ccc"_sv, 11, row, col);
    EXPECT_EQ(row, 1);
    EXPECT_EQ(col, 3);
}
