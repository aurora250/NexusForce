#include <NeForce/tui/dom/gauge.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiGaugeTest, PartialProgressFillsProportionalCells) {
    const element half = gauge(0.5F, 10);
    EXPECT_EQ(half.text(), "█████░░░░░");
}

TEST(TuiGaugeTest, ZeroAndFullProgressFillNothingAndEverything) {
    const element empty_bar = gauge(0.0F, 8);
    EXPECT_EQ(empty_bar.text(), "░░░░░░░░");

    const element full_bar = gauge(1.0F, 8);
    EXPECT_EQ(full_bar.text(), "████████");
}

TEST(TuiGaugeTest, ProgressIsClampedAndRounded) {
    const element over = gauge(2.0F, 4);
    EXPECT_EQ(over.text(), "████");

    const element under = gauge(-1.0F, 4);
    EXPECT_EQ(under.text(), "░░░░");
}

TEST(TuiGaugeTest, HorizontalGauge) {
    auto g = gauge(0.5f, 20);
    EXPECT_EQ(g.kind(), element::kind::text);
    EXPECT_FALSE(g.text().empty());
}

TEST(TuiGaugeTest, GaugeDirectionUp) {
    auto g = gauge_direction(0.3f, gauge_direction::up, 8);
    EXPECT_EQ(g.kind(), element::kind::vbox);
    EXPECT_EQ(g.children().size(), 8u);
}

TEST(TuiGaugeTest, LeftDirectionOrdersEmptyBeforeFilled) {
    const element left = gauge_direction(0.5F, gauge_direction::left, 4);
    EXPECT_EQ(left.kind(), element::kind::text);
    EXPECT_EQ(left.text(), "\xe2\x96\x91\xe2\x96\x91\xe2\x96\x88\xe2\x96\x88");

    const element left_full = gauge_direction(1.0F, gauge_direction::left, 3);
    EXPECT_EQ(left_full.text(), "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88");
    const element left_empty = gauge_direction(0.0F, gauge_direction::left, 3);
    EXPECT_EQ(left_empty.text(), "\xe2\x96\x91\xe2\x96\x91\xe2\x96\x91");
}

TEST(TuiGaugeTest, DownDirectionOrdersFilledBeforeEmpty) {
    const element down = gauge_direction(0.5F, gauge_direction::down, 4);
    ASSERT_EQ(down.kind(), element::kind::vbox);
    ASSERT_EQ(down.children().size(), 4U);
    EXPECT_EQ(down.children()[0].text(), "\xe2\x96\x88");
    EXPECT_EQ(down.children()[1].text(), "\xe2\x96\x88");
    EXPECT_EQ(down.children()[2].text(), "\xe2\x96\x91");
    EXPECT_EQ(down.children()[3].text(), "\xe2\x96\x91");
}

TEST(TuiGaugeTest, UpDirectionOrdersEmptyBeforeFilled) {
    const element up = gauge_direction(0.5F, gauge_direction::up, 4);
    ASSERT_EQ(up.kind(), element::kind::vbox);
    ASSERT_EQ(up.children().size(), 4U);
    EXPECT_EQ(up.children()[0].text(), "\xe2\x96\x91");
    EXPECT_EQ(up.children()[1].text(), "\xe2\x96\x91");
    EXPECT_EQ(up.children()[2].text(), "\xe2\x96\x88");
    EXPECT_EQ(up.children()[3].text(), "\xe2\x96\x88");
}

TEST(TuiGaugeTest, ZeroAndNegativeSizesProduceEmptyResults) {
    EXPECT_EQ(gauge(0.5F, 0).text(), "");
    EXPECT_EQ(gauge(0.5F, -3).text(), "");
    EXPECT_EQ(gauge_direction(0.5F, gauge_direction::left, -2).kind(), element::kind::text);
    EXPECT_EQ(gauge_direction(0.5F, gauge_direction::left, -2).text(), "");
    const element down = gauge_direction(0.5F, gauge_direction::down, 0);
    EXPECT_EQ(down.kind(), element::kind::vbox);
    EXPECT_EQ(down.children().size(), 0U);
    const element up = gauge_direction(0.5F, gauge_direction::up, -1);
    EXPECT_EQ(up.children().size(), 0U);
}

TEST(TuiGaugeTest, DirectionalProgressClampsOutOfRange) {
    EXPECT_EQ(gauge_direction(2.0F, gauge_direction::left, 4).text(),
              "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88");
    EXPECT_EQ(gauge_direction(-1.0F, gauge_direction::left, 4).text(),
              "\xe2\x96\x91\xe2\x96\x91\xe2\x96\x91\xe2\x96\x91");
    const element down_full = gauge_direction(2.0F, gauge_direction::down, 3);
    EXPECT_EQ(down_full.children().size(), 3U);
    EXPECT_EQ(down_full.children()[0].text(), "\xe2\x96\x88");
    const element up_empty = gauge_direction(-1.0F, gauge_direction::up, 3);
    EXPECT_EQ(up_empty.children().size(), 3U);
    EXPECT_EQ(up_empty.children()[0].text(), "\xe2\x96\x91");
}
