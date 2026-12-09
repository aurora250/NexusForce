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
