#include <NeForce/tui/component/containers.hpp>
#include <NeForce/tui/dom/element.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <NeForce/tui/screen.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

TEST(TuiRenderTest, WordWrapKeepsSingleSpacesBetweenWords) {
    const element tree = element::text(string("aaa bbb ccc"), style{}, style::wrap_mode::word);
    const auto layout = compute_layout(tree, 7, 4);

    screen scr(7, 4);
    tui::renderer r(scr, dark_theme, 7, 4);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.to_plaintext(), "aaa bbb\nccc");
}

TEST(TuiRenderTest, ExplicitNewlinesStartNewLine) {
    const element tree = element::text(string("ab\ncd"), style{}, style::wrap_mode::word);
    const auto layout = compute_layout(tree, 10, 4);
    ASSERT_EQ(layout.size(), 1U);
    EXPECT_EQ(layout[0].h, 2);

    screen scr(10, 4);
    tui::renderer r(scr, dark_theme, 10, 4);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.to_plaintext(), "ab\ncd");
}

TEST(TuiRenderTest, ControlCharactersNeverReachTheGrid) {
    const element tree = element::text(string("a\tb"), style{});
    const auto layout = compute_layout(tree, 10, 2);

    screen scr(10, 2);
    tui::renderer r(scr, dark_theme, 10, 2);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.to_plaintext(), "a b");
}

using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiBandTest, FillsBackgroundAndInsetsChild) {
    tui::style st;
    st.bg = _NEFORCE color{10, 20, 30};
    using padding = struct style::padding;
    st.padding = padding{0, 2, 0, 2};

    const element tree = element::band(element::text("hi"), st);
    const auto layout = compute_layout(tree, 10, 3);

    ASSERT_EQ(layout.size(), 2U);
    EXPECT_EQ(layout[0].w, 10);
    EXPECT_EQ(layout[1].x, 2);

    screen scr(10, 3);
    tui::renderer r(scr, dark_theme, 10, 3);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.fast_cell_at(0, 0).background, (_NEFORCE color{10, 20, 30}));
    EXPECT_EQ(scr.fast_cell_at(9, 2).background, (_NEFORCE color{10, 20, 30}));
    EXPECT_EQ(scr.fast_cell_at(2, 0).character, "h");
    EXPECT_EQ(scr.fast_cell_at(2, 0).background, (_NEFORCE color{10, 20, 30}));
}

TEST(TuiBandTest, TextInsideBandInheritsBandBackground) {
    tui::style band_style;
    band_style.bg = _NEFORCE color{40, 40, 40};

    const element tree = element::band(element::rich_text({text_span{"ab", style{}}}), band_style);
    const auto layout = compute_layout(tree, 6, 2);

    screen scr(6, 2);
    tui::renderer r(scr, dark_theme, 6, 2);
    r.render(tree, layout, false);

    EXPECT_EQ(scr.fast_cell_at(0, 0).character, "a");
    EXPECT_EQ(scr.fast_cell_at(0, 0).background, (_NEFORCE color{40, 40, 40}));
}

TEST(TuiLinkTest, SpanLinkBecomesOscHyperlink) {
    text_span span;
    span.content = "docs";
    span.link = "https://example.com";

    const element tree = element::rich_text({span}, style{}, style::wrap_mode::none);
    const auto layout = compute_layout(tree, 8, 1);

    screen scr(8, 1);
    screen prev(8, 1);
    tui::renderer r(scr, dark_theme, 8, 1);
    r.render(tree, layout, false);

    const uint8_t id = scr.fast_cell_at(0, 0).hyperlink;
    ASSERT_NE(id, 0);
    EXPECT_EQ(scr.hyperlink(id), "https://example.com"_sv);

    const string ansi = scr.to_string(prev);
    EXPECT_TRUE(ansi.view().find("\033]8;;https://example.com"_sv) != string_view::npos);
}


TEST(TuiElementTest, MovedFromElementBehavesAsEmpty) {
    element source = element::text("hello");
    element moved = _NEFORCE move(source);

    EXPECT_EQ(source.kind(), element::kind::empty);
    EXPECT_TRUE(source.children().empty());
    EXPECT_TRUE(source.text().empty());
    EXPECT_TRUE(source.spans().empty());
    EXPECT_EQ(source.key(), 0U);
    EXPECT_EQ(source.owner(), nullptr);

    const auto layout = compute_layout(source, 20, 5);
    EXPECT_TRUE(layout.empty());
    screen scr(20, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 5);
    r.render(source, layout, false);
}

TEST(TuiElementTest, NullChildInTreeDoesNotCrashLayoutOrRender) {
    element dead = element::text("dead");
    element keep = _NEFORCE move(dead);
    vector<element> children;
    children.push_back(_NEFORCE move(dead));
    children.push_back(element::text("alive"));
    const element tree = element::vbox(_NEFORCE move(children));

    const auto layout = compute_layout(tree, 20, 5);
    screen scr(20, 5);
    scr.clear();
    tui::renderer r(scr, dark_theme, 20, 5);
    r.render(tree, layout, false);
    EXPECT_NE(scr.to_plaintext().find("alive"), string::npos);
}

using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiElementTest, EmptyElement) {
    auto el = tui::element::empty();
    EXPECT_EQ(el.kind(), element::kind::empty);
}

TEST(TuiElementTest, TextElement) {
    auto el = tui::element::text("hello");
    EXPECT_EQ(el.kind(), element::kind::text);
    EXPECT_EQ(el.text(), "hello");
}

TEST(TuiElementTest, TextElementWithStyle) {
    tui::style s;
    s.fg = color::red();
    s.bold = true;

    auto el = tui::element::text("styled", s);
    EXPECT_EQ(el.style().fg.value(), color::red());
    EXPECT_TRUE(el.style().bold.value_or(false));
}

TEST(TuiElementTest, ButtonElement) {
    int calls = 0;
    auto el = tui::element::button("Click", [&] { ++calls; });
    EXPECT_EQ(el.kind(), element::kind::button);
    EXPECT_EQ(el.text(), "Click");

    el.on_click()();
    EXPECT_EQ(calls, 1);
}

TEST(TuiElementTest, ButtonWithVariant) {
    auto el = tui::element::button("OK", [] {}, {}, style::variant::danger);
    EXPECT_EQ(el.kind(), element::kind::button);
}

TEST(TuiElementTest, SpacerElement) {
    auto el = tui::element::spacer(3);
    EXPECT_EQ(el.kind(), element::kind::spacer);
    EXPECT_EQ(el.flex(), 3);
}

TEST(TuiElementTest, SeparatorElement) {
    auto el = tui::element::separator();
    EXPECT_EQ(el.kind(), element::kind::separator);
}

TEST(TuiElementTest, VBoxStoresChildren) {
    auto child1 = tui::element::text("a");
    auto child2 = tui::element::text("b");
    vector<tui::element> children;
    children.push_back(child1);
    children.push_back(child2);

    auto el = tui::element::vbox(_NEFORCE move(children));
    EXPECT_EQ(el.kind(), element::kind::vbox);
    EXPECT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.layout().dir, style::direction::column);
}

TEST(TuiElementTest, HBoxDirectionIsRow) {
    auto el = tui::element::hbox({});
    EXPECT_EQ(el.kind(), element::kind::hbox);
    EXPECT_EQ(el.layout().dir, style::direction::row);
}

TEST(TuiElementTest, ZStackStoresChildren) {
    auto c1 = tui::element::text("layer1");
    auto c2 = tui::element::text("layer2");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(c2);

    auto el = tui::element::zstack(_NEFORCE move(children));
    EXPECT_EQ(el.kind(), element::kind::zstack);
    EXPECT_EQ(el.children().size(), 2U);
}

TEST(TuiElementTest, WithKey) {
    auto el = tui::element::text("item").with_key(42);
    EXPECT_EQ(el.key(), 42U);
    EXPECT_EQ(el.kind(), element::kind::text);
}

TEST(TuiElementTest, WhenTrue) {
    auto el =
            tui::element::when(true, [] { return tui::element::text("yes"); }, [] { return tui::element::text("no"); });
    EXPECT_EQ(el.kind(), element::kind::when);
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].kind(), element::kind::text);
    EXPECT_EQ(el.children()[0].text(), "yes");
}

TEST(TuiElementTest, WhenFalse) {
    auto el = tui::element::when(
            false, [] { return tui::element::text("yes"); }, [] { return tui::element::text("no"); });
    EXPECT_EQ(el.kind(), element::kind::when);
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].kind(), element::kind::text);
    EXPECT_EQ(el.children()[0].text(), "no");
}

TEST(TuiElementTest, EachEmptyList) {
    vector<int> items;
    auto el = tui::element::each<int>(items, [](const int&, size_t) { return tui::element::text("x"); });
    EXPECT_EQ(el.kind(), element::kind::each);
    EXPECT_EQ(el.children().size(), 0U);
}

TEST(TuiElementTest, EachNonEmptyList) {
    vector<string> items = {"1", "2", "3"};
    auto el = tui::element::each<string>(items, [](const string& v, size_t) { return tui::element::text(v); });
    EXPECT_EQ(el.kind(), element::kind::each);
    EXPECT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "1");
    EXPECT_EQ(el.children()[1].text(), "2");
    EXPECT_EQ(el.children()[2].text(), "3");
}

TEST(TuiElementTest, ScrollViewStoresChild) {
    auto inner = tui::element::text("content");
    auto el = tui::element::scroll_view(inner);
    EXPECT_EQ(el.kind(), element::kind::scroll_view);
    EXPECT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "content");
}

TEST(TuiElementTest, CopyElement) {
    auto el1 = tui::element::text("original");
    auto el2 = el1;
    EXPECT_EQ(el1.text(), el2.text());
    EXPECT_EQ(el2.kind(), element::kind::text);
}

TEST(TuiElementTest, MoveElement) {
    auto el1 = tui::element::text("move");
    auto el2 = _NEFORCE move(el1);
    EXPECT_EQ(el2.kind(), element::kind::text);
    EXPECT_EQ(el2.text(), "move");
}


TEST(TuiDecoratorTest, PipeOperatorAppliesDecorator) {
    decorator d = bold();
    auto el = element::text("hi") | d;
    EXPECT_TRUE(el.style().bold.value_or(false));
}

TEST(TuiDecoratorTest, PipeAssignModifiesInPlace) {
    auto el = element::text("hi");
    el |= bold();
    EXPECT_TRUE(el.style().bold.value_or(false));
}

TEST(TuiDecoratorTest, DecoratorComposition) {
    auto both = bold() | tui::color(color::red());
    auto el = element::text("styled") | both;
    EXPECT_TRUE(el.style().bold.value_or(false));
    EXPECT_EQ(el.style().fg.value(), color::red());
}

TEST(TuiDecoratorTest, StyleDecoratorBold) {
    auto el = element::text("bold") | bold();
    EXPECT_TRUE(el.style().bold.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorDim) {
    auto el = element::text("dim") | dim();
    EXPECT_TRUE(el.style().dim.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorItalic) {
    auto el = element::text("italic") | italic();
    EXPECT_TRUE(el.style().italic.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorUnderlined) {
    auto el = element::text("ul") | underlined();
    EXPECT_TRUE(el.style().underline.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorUnderlinedDouble) {
    auto el = element::text("ul2") | underlined_double();
    EXPECT_TRUE(el.style().underlined_double.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorBlink) {
    auto el = element::text("blink") | blink();
    EXPECT_TRUE(el.style().blink.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorStrikethrough) {
    auto el = element::text("strike") | strikethrough();
    EXPECT_TRUE(el.style().strikethrough.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorInverted) {
    auto el = element::text("inv") | inverted();
    EXPECT_TRUE(el.style().reverse.value_or(false));
}

TEST(TuiDecoratorTest, StyleDecoratorColor) {
    auto el = element::text("red") | tui::color(color::red());
    EXPECT_EQ(el.style().fg.value(), color::red());
}

TEST(TuiDecoratorTest, StyleDecoratorBgcolor) {
    auto el = element::text("bg") | bgcolor(color::blue());
    EXPECT_EQ(el.style().bg.value(), color::blue());
}

TEST(TuiDecoratorTest, StyleDecoratorBorder) {
    auto el = element::text("border") | border(style::border::double_);
    EXPECT_EQ(el.style().border.value(), style::border::double_);
}

TEST(TuiDecoratorTest, ChainMultipleDecorators) {
    auto el = element::text("multi") | bold() | tui::color(color::green()) | underlined();
    EXPECT_TRUE(el.style().bold.value_or(false));
    EXPECT_EQ(el.style().fg.value(), color::green());
    EXPECT_TRUE(el.style().underline.value_or(false));
}


namespace {
    struct FocusTestComp : component_base {
        element render() override { return element::text("f"); }
        bool focusable() const override { return true; }
        void collectPublicFocusable(vector<component_base*>& out) { collect_focusable(out); }
    };
} // namespace


TEST(TuiContainerTest, VerticalCreatesChildren) {
    auto c1 = make_unique<FocusTestComp>();
    auto c2 = make_unique<FocusTestComp>();
    vector<unique_ptr<component_base>> children;
    children.push_back(move(c1));
    children.push_back(move(c2));
    auto v = container::vertical(move(children));
    EXPECT_EQ(v->child_count(), 2u);
}

TEST(TuiContainerTest, HorizontalCreatesChildren) {
    auto c1 = make_unique<FocusTestComp>();
    vector<unique_ptr<component_base>> children;
    children.push_back(move(c1));
    auto h = container::horizontal(move(children));
    EXPECT_EQ(h->child_count(), 1u);
    EXPECT_TRUE(h->focusable());
}

TEST(TuiContainerTest, TabWithExternalSelector) {
    int selected = 1;
    auto c0 = make_unique<FocusTestComp>();
    auto c1 = make_unique<FocusTestComp>();
    auto c2 = make_unique<FocusTestComp>();
    vector<unique_ptr<component_base>> children;
    children.push_back(move(c0));
    children.push_back(move(c1));
    children.push_back(move(c2));
    auto tab = container::tab(move(children), &selected);
    EXPECT_EQ(tab->child_count(), 3u);
}
