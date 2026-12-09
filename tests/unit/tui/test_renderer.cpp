#include <NeForce/tui/component/renderer.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct generic_test_component : component<> {
        int renderCount = 0;

        element render() override {
            ++renderCount;
            return element::text("hello");
        }

        template <typename T>
        state<T>& createPublicState(serial_executor& s, reactor& c, T initial) {
            strand_ = &s;
            ctx_ = &c;
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    struct focus_test_comp : component_base {
        element render() override { return element::text("f"); }
        bool focusable() const override { return true; }
        void collectPublicFocusable(vector<component_base*>& out) { collect_focusable(out); }
    };
} // namespace


TEST(TuiRendererTest, StandaloneRenderer) {
    using components::renderer;
    auto r = renderer([] { return element::text("custom"); });
    auto el = r->render();
    EXPECT_EQ(el.text(), "custom");
}

TEST(TuiRendererTest, RendererWithChild) {
    using components::renderer;
    auto child = make_unique<focus_test_comp>();
    auto r = renderer(move(child), [] { return element::text("wrapped"); });
    auto el = r->render();
    EXPECT_EQ(el.text(), "wrapped");
}

TEST(TuiRendererTest, RenderSingleText) {
    using tui::renderer;
    screen scr(80, 24);
    scr.clear();
    tui::renderer r(scr, dark_theme, 80, 24);
    auto tree = element::text("hello");
    auto layout = compute_layout(tree, 80, 24);
    r.render(tree, layout, false);
    EXPECT_EQ(scr.fast_cell_at(0, 0).character, "h");
    EXPECT_EQ(scr.fast_cell_at(1, 0).character, "e");
}

TEST(TuiRendererTest, RenderTextBlockNoWrap) {
    using tui::renderer;
    screen scr(40, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 10);
    int end_x = 0, end_y = 0;
    r.render_text_block(0, 0, 10, 2, "hello world", style{}, style::wrap_mode::none, &end_x, &end_y);
    EXPECT_GT(end_x, 0);
    EXPECT_EQ(end_y, 0);
}

TEST(TuiRendererTest, RenderTextBlockCharWrap) {
    using tui::renderer;
    screen scr(40, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 10);
    int end_y = 0;
    r.render_text_block(0, 0, 3, 10, "abcdef", style{}, style::wrap_mode::character, nullptr, &end_y);
    EXPECT_GT(end_y, 0);
}

TEST(TuiRendererTest, RenderTextBlockWordWrap) {
    using tui::renderer;
    screen scr(40, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 10);
    int end_y = 0;
    r.render_text_block(0, 0, 5, 10, "hello world foo", style{}, style::wrap_mode::word, nullptr, &end_y);
    EXPECT_GT(end_y, 0);
}

TEST(TuiRendererTest, ApplyBorderSingle) {
    using tui::renderer;
    screen scr(20, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 10);
    r.apply_border(0, 0, 5, 3, style::border::single, color::white());
    EXPECT_NE(scr.fast_cell_at(0, 0).character, " ");
    EXPECT_NE(scr.fast_cell_at(4, 2).character, " ");
}

TEST(TuiRendererTest, ApplyBorderDouble) {
    using tui::renderer;
    screen scr(20, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 10);
    r.apply_border(0, 0, 5, 3, style::border::double_, color::white());
    EXPECT_NE(scr.fast_cell_at(0, 0).character, " ");
}

TEST(TuiRendererTest, ApplyBorderRounded) {
    using tui::renderer;
    screen scr(20, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 10);
    r.apply_border(0, 0, 5, 3, style::border::rounded, color::white());
    EXPECT_NE(scr.fast_cell_at(0, 0).character, " ");
}

TEST(TuiRendererTest, ApplyBorderNoneNoop) {
    using tui::renderer;
    screen scr(20, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 10);
    r.apply_border(0, 0, 5, 3, style::border::none, color::white());
    EXPECT_EQ(scr.fast_cell_at(0, 0).character, " ");
}

TEST(TuiRendererTest, ApplyStyleToCellFg) {
    using tui::renderer;
    screen scr(1, 1);
    cell c;
    tui::renderer r(scr, dark_theme, 1, 1);
    style s;
    s.fg = color::red();
    r.apply_style_to_cell(c, s);
    EXPECT_EQ(c.foreground, color::red());
}

TEST(TuiRendererTest, ApplyStyleToCellBold) {
    using tui::renderer;
    screen scr(1, 1);
    cell c;
    tui::renderer r(scr, dark_theme, 1, 1);
    style s;
    s.bold = true;
    r.apply_style_to_cell(c, s);
    EXPECT_TRUE(c.bold);
}

TEST(TuiRendererTest, RenderButton) {
    using tui::renderer;
    screen scr(30, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 30, 10);
    r.render_button(0, 0, 10, 3, "OK", style{}, dark_theme, style::variant::primary);
    EXPECT_NE(scr.fast_cell_at(0, 0).character, " ");
}

TEST(TuiRendererTest, RenderCheckbox) {
    using tui::renderer;
    screen scr(20, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 5);
    r.render_checkbox(0, 0, 10, 1, "Option", true, style{});
    string plain = scr.to_plaintext();
    EXPECT_NE(plain.find("[x]"), string::npos);
}

TEST(TuiRendererTest, RenderSeparator) {
    using tui::renderer;
    screen scr(20, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 5);
    r.render_separator(0, 0, 10);
    EXPECT_EQ(scr.fast_cell_at(0, 0).character, "-");
    EXPECT_EQ(scr.fast_cell_at(5, 0).character, "-");
}

TEST(TuiRendererTest, RenderVBox) {
    using tui::renderer;
    screen scr(40, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 10);
    auto tree = element::vbox({element::text("A"), element::text("B")});
    auto layout = compute_layout(tree, 40, 10);
    r.render(tree, layout, false);
    string plain = scr.to_plaintext();
    EXPECT_NE(plain.find("A"), string::npos);
    EXPECT_NE(plain.find("B"), string::npos);
}

TEST(TuiRendererTest, ScrollViewClipsBandBackground) {
    using tui::renderer;
    screen scr(20, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 10);
    tui::style band_style;
    band_style.bg = neforce::color{200, 10, 10};
    tui::style::size_hint height;
    height.mode = tui::style::size_hint::fixed;
    height.value = 20;
    band_style.height = height;
    auto band = element::band(element::text("background"), band_style);
    auto sv = element::scroll_view(move(band), tui::style{}, 0, 5);
    auto layout = compute_layout(sv, 20, 10);
    r.render(sv, layout, false);
    // The band starts above the viewport;
    // its background must not paint the scroll-view border or the chart area above it.
    EXPECT_NE(scr.fast_cell_at(2, 0).background, (neforce::color{200, 10, 10}));
    EXPECT_NE(scr.fast_cell_at(2, 0).character, string{"b"});
}

TEST(TuiRendererTest, TextDoesNotPaintBackgroundOnlyBehindGlyphs) {
    using tui::renderer;
    screen scr(24, 4);
    scr.clear();
    tui::renderer r(scr, dark_theme, 24, 4);
    auto tree = element::vbox({element::text("AB"), element::text("  ")});
    auto layout = compute_layout(tree, 24, 4);
    r.render(tree, layout, false);
    EXPECT_EQ(scr.fast_cell_at(0, 0).background.A(), 0);
    EXPECT_EQ(scr.fast_cell_at(2, 0).background.A(), 0);
    EXPECT_EQ(scr.fast_cell_at(0, 1).background.A(), 0);
}

TEST(TuiRendererTest, BandBackgroundAppliesBehindText) {
    using tui::renderer;
    screen scr(24, 4);
    scr.clear();
    tui::renderer r(scr, dark_theme, 24, 4);
    tui::style band;
    band.bg = neforce::color{40, 40, 40};
    auto tree = element::band(element::text("AB"), band);
    auto layout = compute_layout(tree, 24, 4);
    r.render(tree, layout, false);
    EXPECT_EQ(scr.fast_cell_at(0, 0).background, (neforce::color{40, 40, 40}));
    EXPECT_EQ(scr.fast_cell_at(2, 0).background, (neforce::color{40, 40, 40}));
}

TEST(TuiRendererTest, ScrollbarHitsCollected) {
    using tui::renderer;
    screen scr(40, 20);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 20);
    auto inner = element::vbox({element::text(string(100, 'x'))});
    auto sv = element::scroll_view(move(inner));
    auto layout = compute_layout(sv, 40, 20);
    r.render(sv, layout, false);
    EXPECT_FALSE(r.scrollbar_hits().empty());
}

TEST(TuiRendererTest, EmptyTreeNoop) {
    using tui::renderer;
    screen scr(40, 10);
    scr.clear();
    tui::renderer r(scr, dark_theme, 40, 10);
    auto tree = element::empty();
    auto layout = compute_layout(tree, 40, 10);
    r.render(tree, layout, false);
    string plain = scr.to_plaintext();
    EXPECT_TRUE(plain.find_first_not_of('\n') == string::npos);
}


TEST(TuiRendererHitTest, FindElementAtText) {
    auto tree = element::text("hello");
    auto layout = compute_layout(tree, 80, 24);
    int idx = 0;
    auto* hit = find_element_at(layout, tree, 0, 0, idx);
    EXPECT_NE(hit, nullptr);
}

TEST(TuiRendererHitTest, FindElementAtMiss) {
    auto tree = element::text("hello");
    auto layout = compute_layout(tree, 80, 24);
    int idx = 0;
    auto* hit = find_element_at(layout, tree, 100, 100, idx);
    EXPECT_EQ(hit, nullptr);
}

TEST(TuiRendererHitTest, HitTestAtReturnsOwner) {
    auto tree = element::text("hello");
    generic_test_component comp;
    tree.set_owner(&comp);
    auto layout = compute_layout(tree, 80, 24);
    int idx = 0;
    auto* hit = hit_test_at(layout, tree, 0, 0, idx, nullptr);
    EXPECT_EQ(hit, &comp);
}
