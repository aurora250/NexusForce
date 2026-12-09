#include <NeForce/tui/dom/scroll_indicator.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiScrollIndicatorTest, VerticalIndicatorShowsThumbProportionalToVisibleRows) {
    const element el = vscroll_indicator(100, 50, 0, 10);

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 10U);

    size_t thumb_rows = 0;
    for (const auto& row: el.children()) {
        if (row.text() == "█") {
            ++thumb_rows;
        }
    }
    EXPECT_EQ(thumb_rows, 5U);
}

TEST(TuiScrollIndicatorTest, VerticalThumbMovesWithOffset) {
    const element top = vscroll_indicator(100, 50, 0, 10);
    const element bottom = vscroll_indicator(100, 50, 50, 10);

    EXPECT_EQ(top.children()[0].text(), "█");
    EXPECT_EQ(top.children()[9].text(), "│");

    EXPECT_EQ(bottom.children()[0].text(), "│");
    EXPECT_EQ(bottom.children()[9].text(), "█");
}

TEST(TuiScrollIndicatorTest, VerticalIndicatorIsBlankWhenEverythingFits) {
    const element el = vscroll_indicator(5, 10, 0, 4);

    EXPECT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 4U);
    for (const auto& child: el.children()) {
        EXPECT_EQ(child.kind(), element::kind::text);
        EXPECT_EQ(child.text(), " ");
    }
}

TEST(TuiScrollIndicatorTest, HorizontalIndicatorShowsThumbProportionalToVisibleColumns) {
    const element el = hscroll_indicator(100, 50, 0, 10);

    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), "█████─────");
}

TEST(TuiScrollIndicatorTest, HorizontalThumbMovesWithOffset) {
    const element el = hscroll_indicator(100, 50, 50, 10);

    EXPECT_EQ(el.text(), "─────█████");
}

TEST(TuiScrollIndicatorTest, HorizontalIndicatorIsBlankWhenEverythingFits) {
    const element el = hscroll_indicator(4, 10, 0, 6);

    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), string(6, ' '));
}

TEST(TuiScrollIndicatorTest, ThumbIsAtLeastOneCellForTinyVisibleRatio) {
    const element el = vscroll_indicator(1000, 7, 0, 10);

    ASSERT_EQ(el.children().size(), 10U);
    size_t thumb_rows = 0;
    for (const auto& row: el.children()) {
        if (row.text() == "█") {
            ++thumb_rows;
        }
    }
    EXPECT_EQ(thumb_rows, 1U);
}
