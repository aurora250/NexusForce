#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/dom/table.hpp>
#include <NeForce/tui/renderer.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiTableTest, FixedColumnWidthsAndAlignment) {
    table t({{"id", "name", "value"}, {"1", "alpha", "42"}, {"22", "b", "7"}});
    t.column_widths({4, 8, 6});
    t.column_aligns({style::align::end, style::align::start, style::align::end});

    const element tree = t.render();
    const auto layout = compute_layout(tree, 30, 5);
    screen scr(30, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 30, 5);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.fast_cell_at(0, 0).character, " ");
    EXPECT_EQ(scr.fast_cell_at(2, 0).character, "i");
    EXPECT_EQ(scr.fast_cell_at(3, 0).character, "d");
    EXPECT_EQ(scr.fast_cell_at(4, 0).character, "n");
    EXPECT_EQ(scr.fast_cell_at(13, 0).character, "v");
    EXPECT_EQ(scr.fast_cell_at(17, 0).character, "e");
    EXPECT_EQ(scr.fast_cell_at(3, 1).character, "1");
    EXPECT_EQ(scr.fast_cell_at(16, 2).character, " ");
    EXPECT_EQ(scr.fast_cell_at(17, 2).character, "7");
}

TEST(TuiTableTest, RendersOneRowPerDataRow) {
    const table t(vector<vector<string>>{{"a", "b"}, {"c", "d"}, {"e", "f"}});
    const element el = t.render();

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].kind(), element::kind::hbox);
    EXPECT_EQ(el.children()[0].children().size(), 2U);
}

TEST(TuiTableTest, CellTextIsPreserved) {
    const table t(vector<vector<string>>{{"Name", "Age"}, {"Alice", "30"}});
    const element el = t.render();

    EXPECT_EQ(el.children()[0].children()[0].text(), "Name");
    EXPECT_EQ(el.children()[1].children()[1].text(), "30");
}

TEST(TuiTableTest, ShortRowsArePaddedToTheWidestRow) {
    const table t(vector<vector<string>>{{"a", "b", "c"}, {"d"}});
    const element el = t.render();

    ASSERT_EQ(el.children().size(), 2U);
    ASSERT_EQ(el.children()[1].children().size(), 3U);
    EXPECT_EQ(el.children()[1].children()[0].text(), "d");
    EXPECT_EQ(el.children()[1].children()[1].text(), "");
    EXPECT_EQ(el.children()[1].children()[2].text(), "");
}

TEST(TuiTableTest, SelectionWithoutBorderAddsNoDecoration) {
    table t(vector<vector<string>>{{"a", "b"}, {"c", "d"}});
    t.select_all();

    const element el = t.render();
    EXPECT_EQ(el.children()[0].children().size(), 2U);
}

TEST(TuiTableTest, BorderDecoratesSelectedCells) {
    table t(vector<vector<string>>{{"a", "b"}, {"c", "d"}});
    t.select_all().border(style::border::single);

    const element el = t.render();
    const auto& row = el.children()[0].children();

    EXPECT_EQ(row[0].text(), "│ ");
    EXPECT_EQ(row[row.size() - 1].text(), " │");
}

TEST(TuiTableTest, DoubleBorderUsesDoubleVerticalBar) {
    table t(vector<vector<string>>{{"a"}});
    t.select_all().border(style::border::double_);

    const element el = t.render();
    EXPECT_EQ(el.children()[0].children()[0].text(), "║ ");
}

TEST(TuiTableTest, SelectRowDecoratesOnlyThatRow) {
    table t(vector<vector<string>>{{"a"}, {"b"}, {"c"}});
    t.select_row(1).border(style::border::single);

    const element el = t.render();

    EXPECT_EQ(el.children()[0].children().size(), 1U);
    EXPECT_GT(el.children()[1].children().size(), 1U);
    EXPECT_EQ(el.children()[2].children().size(), 1U);
}

TEST(TuiTableTest, SelectColumnDecoratesOnlyThatColumn) {
    table t(vector<vector<string>>{{"a", "b"}, {"c", "d"}});
    t.select_column(1).border(style::border::single);

    const element el = t.render();
    EXPECT_EQ(el.children()[0].children().size(), 3U);
    EXPECT_EQ(el.children()[0].children()[2].text(), " │");
}

TEST(TuiTableTest, OutOfRangeSelectionIsClamped) {
    table t(vector<vector<string>>{{"a", "b"}});
    t.select_row(99).select_column(-5).border(style::border::single);

    const element el = t.render();
    EXPECT_GT(el.children()[0].children().size(), 0U);
}

TEST(TuiTableTest, SeparatorInsertsLinesBetweenRows) {
    table t(vector<vector<string>>{{"a"}, {"b"}, {"c"}});
    t.separator();

    const element el = t.render();
    ASSERT_EQ(el.children().size(), 5U);
    EXPECT_EQ(el.children()[1].kind(), element::kind::separator);
    EXPECT_EQ(el.children()[3].kind(), element::kind::separator);
}

TEST(TuiTableTest, SeparatorIsIgnoredForSingleRow) {
    table t(vector<vector<string>>{{"a"}});
    t.separator();

    const element el = t.render();
    EXPECT_EQ(el.children().size(), 1U);
}

TEST(TuiTableTest, DecorateAppliesToEveryCell) {
    table t(vector<vector<string>>{{"a", "b"}, {"c", "d"}});
    t.decorate(bold());

    const element el = t.render();
    for (const auto& row: el.children()) {
        for (const auto& cell: row.children()) {
            EXPECT_TRUE(cell.style().bold.value_or(false));
        }
    }
}

TEST(TuiTableTest, DecorateAlternateRowAppliesEvenAndOddDecorators) {
    table t(vector<vector<string>>{{"even"}, {"odd"}});
    t.decorate_alternate_row(bold(), italic());

    const element el = t.render();

    EXPECT_TRUE(el.children()[0].children()[0].style().bold.value_or(false));
    EXPECT_FALSE(el.children()[0].children()[0].style().italic.value_or(false));

    EXPECT_TRUE(el.children()[1].children()[0].style().italic.value_or(false));
    EXPECT_FALSE(el.children()[1].children()[0].style().bold.value_or(false));
}

TEST(TuiTableTest, ElementDataConstructorKeepsElements) {
    vector<vector<element>> data;
    vector<element> row;
    row.push_back(element::text("custom"));
    data.push_back(move(row));

    const table t(move(data));
    const element el = t.render();

    EXPECT_EQ(el.children()[0].children()[0].text(), "custom");
}

TEST(TuiTableTest, EmptyTableRendersEmptyContainer) {
    const table t(vector<vector<string>>{});
    const element el = t.render();

    EXPECT_EQ(el.kind(), element::kind::vbox);
    EXPECT_TRUE(el.children().empty());
}
