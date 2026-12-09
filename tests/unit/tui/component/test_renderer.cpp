#include <NeForce/tui/component/renderer.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct focusable_leaf : component<> {
        element render() override { return element::text("leaf"); }

        NEFORCE_NODISCARD bool focusable() const override { return true; }
    };
} // namespace


TEST(TuiRendererHitTestTest, CanvasDoesNotDesynchronizeHitTesting) {
    style canvas_style;
    canvas_style.height = style::size_hint{style::size_hint::fixed, 2};
    int clicked = 0;

    element tree = element::vbox({
            element::canvas([](int, int, int, int) {}, canvas_style),
            element::button("ok", [&clicked] { ++clicked; }),
    });

    const auto layout = compute_layout(tree, 20, 10);
    ASSERT_EQ(layout.size(), 2U);

    int idx = 0;
    const element* hit = find_element_at(layout, tree, layout[1].x, layout[1].y, idx);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->kind(), element::kind::button);

    idx = 0;
    const element* canvas_hit = find_element_at(layout, tree, layout[0].x, layout[0].y, idx);
    ASSERT_NE(canvas_hit, nullptr);
    EXPECT_EQ(canvas_hit->kind(), element::kind::canvas);
}

TEST(TuiRendererHitTestTest, CanvasDoesNotDesynchronizeHitTestAt) {
    style canvas_style;
    canvas_style.height = style::size_hint{style::size_hint::fixed, 2};

    element tree = element::vbox({
            element::canvas([](int, int, int, int) {}, canvas_style),
            element::button("ok", [] {}),
    });

    const auto layout = compute_layout(tree, 20, 10);
    ASSERT_EQ(layout.size(), 2U);

    screen scr(20, 10);
    tui::renderer r(scr, dark_theme, 20, 10);
    r.render(tree, layout, false);

    focusable_leaf fallback;
    int idx = 0;
    EXPECT_EQ(hit_test_at(layout, tree, layout[1].x, layout[1].y, idx, &fallback), &fallback);
}
