#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/dom/text_layout.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
using namespace test;
using namespace neforce;
using namespace neforce::tui;

namespace {
    using tui_padding = struct style::padding;
    using tui_margin = struct style::margin;
} // namespace


TEST(TuiLayoutRectTest, DefaultsToZero) {
    const layout_rect rect;

    EXPECT_EQ(rect.x, 0);
    EXPECT_EQ(rect.y, 0);
    EXPECT_EQ(rect.w, 0);
    EXPECT_EQ(rect.h, 0);
}

TEST(TuiLayoutRectTest, AggregateInitialization) {
    const layout_rect rect{3, 4, 10, 6};

    EXPECT_EQ(rect.x, 3);
    EXPECT_EQ(rect.y, 4);
    EXPECT_EQ(rect.w, 10);
    EXPECT_EQ(rect.h, 6);
}

TEST(TuiLayoutRectTest, DimensionsAreMutable) {
    layout_rect rect;
    rect.w = 12;
    rect.h = 5;

    EXPECT_EQ(rect.w, 12);
    EXPECT_EQ(rect.h, 5);
}

TEST(TuiLayoutTest, EmptyElement) {
    auto el = tui::element::empty();
    auto result = compute_layout(el, 80, 24);
    EXPECT_EQ(result.size(), 0U);
}

TEST(TuiLayoutTest, SingleText) {
    auto el = tui::element::text("hello");
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result[0].w, 5);
    EXPECT_EQ(result[0].h, 1);
}

TEST(TuiLayoutTest, VBoxMultipleChildren) {
    auto c1 = tui::element::text("line1");
    auto c2 = tui::element::text("line2");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(c2);

    auto el = tui::element::vbox(_NEFORCE move(children));
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 2U);
    EXPECT_EQ(result[0].h, 1);
    EXPECT_EQ(result[1].h, 1);
    EXPECT_EQ(result[0].y + result[0].h, result[1].y);
}

TEST(TuiLayoutTest, VBoxWithGap) {
    auto c1 = tui::element::text("a");
    auto c2 = tui::element::text("b");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(c2);

    tui::box_props props;
    props.gap = 2;

    auto el = tui::element::vbox(_NEFORCE move(children), props);
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 2U);
    EXPECT_EQ(result[0].y + result[0].h + 2, result[1].y);
}

TEST(TuiLayoutTest, HBoxMultipleChildren) {
    auto c1 = tui::element::text("ab");
    auto c2 = tui::element::text("cd");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(c2);

    auto el = tui::element::hbox(_NEFORCE move(children));
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 2U);
    EXPECT_EQ(result[0].h, 1);
    EXPECT_EQ(result[1].h, 1);
    EXPECT_EQ(result[0].x + result[0].w, result[1].x);
}

TEST(TuiLayoutTest, HBoxWithGap) {
    auto c1 = tui::element::text("a");
    auto c2 = tui::element::text("b");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(c2);

    tui::box_props props;
    props.gap = 3;

    auto el = tui::element::hbox(_NEFORCE move(children), props);
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 2U);
    EXPECT_EQ(result[0].x + result[0].w + 3, result[1].x);
}

TEST(TuiLayoutTest, NestedLayout) {
    auto inner1 = tui::element::text("1");
    auto inner2 = tui::element::text("2");
    vector<tui::element> innerChildren;
    innerChildren.push_back(inner1);
    innerChildren.push_back(inner2);

    auto hbox = tui::element::hbox(_NEFORCE move(innerChildren));
    auto outerText = tui::element::text("top");

    vector<tui::element> outerChildren;
    outerChildren.push_back(outerText);
    outerChildren.push_back(hbox);

    auto vbox = tui::element::vbox(_NEFORCE move(outerChildren));
    auto result = compute_layout(vbox, 80, 24);
    ASSERT_EQ(result.size(), 3U);
}

TEST(TuiLayoutTest, SpacerElement) {
    auto c1 = tui::element::text("a");
    auto sp = tui::element::spacer(1);
    auto c2 = tui::element::text("b");
    vector<tui::element> children;
    children.push_back(c1);
    children.push_back(sp);
    children.push_back(c2);

    auto el = tui::element::hbox(_NEFORCE move(children));
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 3U);
    EXPECT_GT(result[1].w, 0);
}

TEST(TuiLayoutTest, PaddingOffsetsChildren) {
    auto inner = tui::element::text("hello");
    vector<tui::element> children;
    children.push_back(inner);

    tui::box_props props;
    using padding = struct style::padding;
    props.padding = padding{2, 3, 1, 4};

    auto el = tui::element::vbox(_NEFORCE move(children), props);
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result[0].x, 4);
    EXPECT_EQ(result[0].y, 2);
}

TEST(TuiLayoutTest, FixedWidth) {
    tui::style s;
    s.width = style::size_hint{style::size_hint::fixed, 10};

    auto el = tui::element::text("hello", s);
    auto result = compute_layout(el, 80, 24);
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result[0].w, 10);
}


TEST(TuiLayoutCacheTest, InitialDirty) {
    auto tree = element::text("hello");
    EXPECT_TRUE(tree.is_layout_dirty());
}

TEST(TuiLayoutCacheTest, CacheAfterCompute) {
    auto tree = element::text("hello");
    auto result = compute_layout(tree, 80, 24);
    EXPECT_FALSE(tree.is_layout_dirty());
    EXPECT_EQ(tree.cached_constraint_w(), 80);
    EXPECT_EQ(tree.cached_constraint_h(), 24);
}

TEST(TuiLayoutCacheTest, CacheReused) {
    auto tree = element::text("hello");
    auto r1 = compute_layout(tree, 80, 24);
    auto r2 = compute_layout(tree, 80, 24);
    EXPECT_EQ(r1.size(), r2.size());
    EXPECT_FALSE(tree.is_layout_dirty());
}

TEST(TuiLayoutCacheTest, ConstraintChangeInvalidates) {
    auto tree = element::text("hello");
    auto r1 = compute_layout(tree, 80, 24);
    EXPECT_FALSE(tree.is_layout_dirty());
    EXPECT_EQ(tree.cached_constraint_w(), 80);
    EXPECT_EQ(tree.cached_constraint_h(), 24);
    auto r2 = compute_layout(tree, 40, 10);
    EXPECT_FALSE(tree.is_layout_dirty());
    EXPECT_EQ(tree.cached_constraint_w(), 40);
    EXPECT_EQ(tree.cached_constraint_h(), 10);
}

TEST(TuiLayoutCacheTest, WithStyleMarksDirty) {
    auto tree = element::text("hello");
    compute_layout(tree, 80, 24);
    EXPECT_FALSE(tree.is_layout_dirty());

    style s;
    s.bold = true;
    tree = tree | bold();
    EXPECT_TRUE(tree.is_layout_dirty());
}

TEST(TuiLayoutCacheTest, EmptyElementCache) {
    auto tree = element::empty();
    auto result = compute_layout(tree, 80, 24);
    EXPECT_TRUE(result.empty());
    EXPECT_FALSE(tree.is_layout_dirty());
}

TEST(TuiLayoutCacheTest, NestedLayoutCache) {
    auto tree = element::vbox({element::text("A"), element::text("B")});
    auto result = compute_layout(tree, 80, 24);
    EXPECT_EQ(result.size(), 2u);
    EXPECT_FALSE(tree.is_layout_dirty());
}

TEST(TuiLayoutMeasureTest, TextRichTextAndLeafKindsShrinkToContent) {
    const element text = element::text("hello");
    auto lt = compute_layout(text, 20, 5);
    ASSERT_EQ(lt.size(), 1U);
    EXPECT_EQ(lt[0].w, 5);
    EXPECT_EQ(lt[0].h, 1);

    const element empty_rich = element::rich_text({}, style{}, style::wrap_mode::none);
    auto le = compute_layout(empty_rich, 5, 3);
    ASSERT_EQ(le.size(), 1U);
    EXPECT_EQ(le[0].w, 5);
    EXPECT_EQ(le[0].h, 1);

    element spans;
    vector<text_span> parts;
    parts.push_back(text_span{"ab", style{}});
    parts.push_back(text_span{"cde", style{}});
    spans = element::rich_text(parts, style{}, style::wrap_mode::none);
    auto ls = compute_layout(spans, 20, 5);
    ASSERT_EQ(ls.size(), 1U);
    EXPECT_EQ(ls[0].w, 5);
    EXPECT_EQ(ls[0].h, 1);

    vector<text_span> newline_parts;
    newline_parts.push_back(text_span{"a\nb", style{}});
    const element multiline = element::rich_text(newline_parts, style{}, style::wrap_mode::none);
    auto lm = compute_layout(multiline, 20, 5);
    ASSERT_EQ(lm.size(), 1U);
    EXPECT_EQ(lm[0].h, 2);

    element button = element::button("go", [] {});
    auto lb = compute_layout(button, 20, 5);
    ASSERT_EQ(lb.size(), 1U);
    EXPECT_EQ(lb[0].w, 4);
    EXPECT_EQ(lb[0].h, 1);

    leaf_component holder;
    auto& checked = holder.make_state<bool>(false);
    const element box = element::checkbox("label", checked);
    auto lc = compute_layout(box, 20, 5);
    ASSERT_EQ(lc.size(), 1U);
    EXPECT_EQ(lc[0].w, 5);
    EXPECT_EQ(lc[0].h, 1);

    const element sep = element::separator();
    auto lsep = compute_layout(element::vbox({sep, element::text("x")}), 20, 5);
    ASSERT_EQ(lsep.size(), 2U);
    EXPECT_EQ(lsep[0].w, 20);
    EXPECT_EQ(lsep[0].h, 1);

    const element sp = element::spacer(0);
    auto lsp = compute_layout(element::vbox({sp, element::text("x")}), 20, 5);
    ASSERT_EQ(lsp.size(), 2U);
    EXPECT_EQ(lsp[0].w, 20);
    EXPECT_EQ(lsp[0].h, 0);
    EXPECT_EQ(lsp[1].y, 0);

    const element sp_flex = element::spacer(1);
    auto lspf = compute_layout(element::vbox({sp_flex, element::text("x")}), 20, 5);
    ASSERT_EQ(lspf.size(), 2U);
    EXPECT_EQ(lspf[0].w, 20);
    EXPECT_EQ(lspf[0].h, 4);
    EXPECT_EQ(lspf[1].y, 4);

    style canvas_style;
    canvas_style.width = style::size_hint{style::size_hint::fixed, 4};
    canvas_style.height = style::size_hint{style::size_hint::fixed, 2};
    const element canvas = element::canvas([](int, int, int, int) {}, canvas_style);
    auto lcan = compute_layout(canvas, 20, 10);
    ASSERT_EQ(lcan.size(), 1U);
    EXPECT_EQ(lcan[0].w, 4);
    EXPECT_EQ(lcan[0].h, 2);

    const element plain_canvas = element::canvas([](int, int, int, int) {});
    auto lplain = compute_layout(plain_canvas, 20, 10);
    ASSERT_EQ(lplain.size(), 1U);
    EXPECT_EQ(lplain[0].w, 20);
    EXPECT_EQ(lplain[0].h, 10);
}

TEST(TuiLayoutMeasureTest, TextInputMeasuresAndWraps) {
    leaf_component holder;
    auto& empty_text = holder.make_state<string>("");
    style no_wrap_style;
    no_wrap_style.text_wrap = style::wrap_mode::none;
    const element empty_no_wrap = element::text_input(empty_text, no_wrap_style);
    auto l1 = compute_layout(empty_no_wrap, 20, 5);
    ASSERT_EQ(l1.size(), 1U);
    EXPECT_EQ(l1[0].w, 10);
    EXPECT_EQ(l1[0].h, 1);

    const element empty_wrap = element::text_input(empty_text);
    auto l2 = compute_layout(empty_wrap, 20, 5);
    ASSERT_EQ(l2.size(), 1U);
    EXPECT_EQ(l2[0].w, 10);
    EXPECT_EQ(l2[0].h, 1);

    auto& short_text = holder.make_state<string>("hi");
    const element short_input = element::text_input(short_text, no_wrap_style);
    auto l3 = compute_layout(short_input, 20, 5);
    ASSERT_EQ(l3.size(), 1U);
    EXPECT_EQ(l3[0].w, 4);
    EXPECT_EQ(l3[0].h, 1);

    auto& wrapped_text = holder.make_state<string>("hello world foo bar");
    const element wrapped_input = element::text_input(wrapped_text);
    auto l4 = compute_layout(wrapped_input, 10, 10);
    ASSERT_EQ(l4.size(), 1U);
    EXPECT_EQ(l4[0].w, 10);
    EXPECT_EQ(l4[0].h, 5);

    auto& short_wrapped = holder.make_state<string>("hi");
    const element short_wrapped_input = element::text_input(short_wrapped);
    auto l5 = compute_layout(short_wrapped_input, 20, 5);
    ASSERT_EQ(l5.size(), 1U);
    EXPECT_EQ(l5[0].w, 4);
    EXPECT_EQ(l5[0].h, 1);

    auto& zero_text = holder.make_state<string>("hi");
    style zero_style;
    zero_style.width = style::size_hint{style::size_hint::fixed, 0};
    const element zero_input = element::text_input(zero_text, zero_style);
    auto l6 = compute_layout(zero_input, 0, 5);
    ASSERT_EQ(l6.size(), 1U);
    EXPECT_EQ(l6[0].w, 0);
    EXPECT_EQ(l6[0].h, 1);
}

TEST(TuiLayoutMeasureTest, RichTextWrapsAndHangs) {
    vector<text_span> spans;
    spans.push_back(text_span{"hello world", style{}});
    const element wrapped = element::rich_text(spans, style{}, style::wrap_mode::word);
    auto lw = compute_layout(wrapped, 5, 10);
    ASSERT_EQ(lw.size(), 1U);
    EXPECT_EQ(lw[0].w, 5);
    EXPECT_EQ(lw[0].h, 2);

    vector<text_span> hang_spans;
    hang_spans.push_back(text_span{"alpha beta gamma", style{}});
    element hung = element::rich_text(hang_spans, style{}, style::wrap_mode::word);
    vector<text_span> prefix;
    prefix.push_back(text_span{"> ", style{}});
    hung.with_hang(prefix);
    auto lh = compute_layout(hung, 4, 8);
    ASSERT_EQ(lh.size(), 1U);
    EXPECT_EQ(lh[0].w, 4);
    const int expected =
            max(1, static_cast<int>(layout_text_hang("alpha beta gamma", 4, style::wrap_mode::word, 2).lines.size()));
    EXPECT_EQ(lh[0].h, expected);
    EXPECT_GT(lh[0].h, 1);
}

TEST(TuiLayoutMeasureTest, TextWrappingModesAndWrapOnButton) {
    const element word = element::text("hello world", style{}, style::wrap_mode::word);
    auto lw = compute_layout(word, 5, 10);
    ASSERT_EQ(lw.size(), 1U);
    EXPECT_EQ(lw[0].w, 5);
    EXPECT_EQ(lw[0].h, 2);

    const element chars = element::text("abcdef", style{}, style::wrap_mode::character);
    auto lc = compute_layout(chars, 2, 10);
    ASSERT_EQ(lc.size(), 1U);
    EXPECT_EQ(lc[0].w, 2);
    EXPECT_EQ(lc[0].h, 3);

    const element zero_width = element::text("hello world", style{}, style::wrap_mode::word);
    auto lz = compute_layout(zero_width, 0, 5);
    ASSERT_EQ(lz.size(), 1U);
    EXPECT_EQ(lz[0].h, 1);

    const element newlines = element::text("a\nb\nc", style{}, style::wrap_mode::none);
    auto ln = compute_layout(newlines, 5, 10);
    ASSERT_EQ(ln.size(), 1U);
    EXPECT_EQ(ln[0].h, 3);

    style button_style;
    button_style.text_wrap = style::wrap_mode::word;
    const element button = element::button("abcdef", [] {}, button_style);
    auto lb = compute_layout(button, 2, 10);
    ASSERT_EQ(lb.size(), 1U);
    EXPECT_EQ(lb[0].h, 1);
}

TEST(TuiLayoutMeasureTest, VirtualListEstimatesAndClampsHeight) {
    element small = element::virtual_list(3, 2, [](size_t) { return element::text("x"); });
    auto l1 = compute_layout(element::vbox({small}), 20, 20);
    ASSERT_EQ(l1.size(), 1U);
    EXPECT_EQ(l1[0].h, 6);

    element zero_height = element::virtual_list(3, 0, [](size_t) { return element::text("x"); });
    auto l2 = compute_layout(element::vbox({zero_height}), 20, 20);
    ASSERT_EQ(l2.size(), 1U);
    EXPECT_EQ(l2[0].h, 3);

    element huge = element::virtual_list(100000, 2, [](size_t) { return element::text("x"); });
    auto l3 = compute_layout(element::vbox({huge}), 20, 20000);
    ASSERT_EQ(l3.size(), 1U);
    EXPECT_EQ(l3[0].h, 10000);

    vector<int> heights;
    heights.push_back(2);
    heights.push_back(2);
    element variable = element::virtual_list(2, 0, &heights, [](size_t) { return element::text("x"); });
    auto l4 = compute_layout(element::vbox({variable}), 20, 20);
    ASSERT_EQ(l4.size(), 1U);
    EXPECT_EQ(l4[0].h, 2);

    element vlist = element::virtual_list(2, 1, [](size_t) { return element::text("x"); });
    auto l5 = compute_layout(element::hbox({vlist, element::text("Z")}), 20, 5);
    ASSERT_EQ(l5.size(), 2U);
    EXPECT_EQ(l5[0].w, 0);
    EXPECT_EQ(l5[1].x, 0);
}

TEST(TuiLayoutMeasureTest, ContainerIntrinsicWidthsAndHeightSums) {
    box_props row_props;
    row_props.dir = style::direction::row;
    row_props.gap = 2;
    const element inner_row = element::hbox({element::text("ab"), element::text("cde")}, row_props);
    auto l1 = compute_layout(element::hbox({inner_row, element::text("Z")}), 20, 4);
    ASSERT_EQ(l1.size(), 3U);
    EXPECT_EQ(l1[0].x, 0);
    EXPECT_EQ(l1[0].w, 2);
    EXPECT_EQ(l1[1].x, 4);
    EXPECT_EQ(l1[1].w, 3);
    EXPECT_EQ(l1[2].x, 7);
    EXPECT_EQ(l1[2].w, 1);

    const element inner_col = element::vbox({element::text("ab"), element::text("cde")});
    auto l2 = compute_layout(element::hbox({inner_col, element::text("Z")}), 20, 4);
    ASSERT_EQ(l2.size(), 3U);
    EXPECT_EQ(l2[0].w, 2);
    EXPECT_EQ(l2[1].w, 3);
    EXPECT_EQ(l2[1].y, 1);
    EXPECT_EQ(l2[2].x, 3);

    box_props flex_props;
    flex_props.dir = style::direction::row;
    flex_props.wrap = true;
    flex_props.gap = 1;
    const element wrapped_flex = element::flexbox({element::text("ab"), element::text("cde")}, flex_props);
    auto l3 = compute_layout(element::hbox({wrapped_flex, element::text("Z")}), 20, 4);
    ASSERT_EQ(l3.size(), 3U);
    EXPECT_EQ(l3[0].w, 2);
    EXPECT_EQ(l3[1].x, 0);
    EXPECT_EQ(l3[1].y, 1);
    EXPECT_EQ(l3[2].x, 3);

    flex_props.wrap = false;
    const element plain_flex = element::flexbox({element::text("ab"), element::text("cde")}, flex_props);
    auto l4 = compute_layout(element::hbox({plain_flex, element::text("Z")}), 20, 4);
    ASSERT_EQ(l4.size(), 3U);
    EXPECT_EQ(l4[0].w, 2);
    EXPECT_EQ(l4[1].x, 3);
    EXPECT_EQ(l4[2].x, 6);

    const element stacked = element::zstack({element::text("ab"), element::text("cde")});
    auto l5 = compute_layout(element::hbox({stacked, element::text("Z")}), 20, 4);
    ASSERT_EQ(l5.size(), 3U);
    EXPECT_EQ(l5[0].x, 0);
    EXPECT_EQ(l5[1].x, 0);
    EXPECT_EQ(l5[2].x, 3);

    element grid = element::gridbox({{element::text("aa"), element::text("b")}});
    auto l6 = compute_layout(element::hbox({grid, element::text("Z")}), 20, 4);
    ASSERT_EQ(l6.size(), 3U);
    EXPECT_EQ(l6[0].x, 0);
    EXPECT_EQ(l6[0].w, 2);
    EXPECT_EQ(l6[1].x, 2);
    EXPECT_EQ(l6[1].w, 1);
    EXPECT_EQ(l6[2].x, 3);

    const element sv = element::scroll_view(element::text("abc"));
    auto l7 = compute_layout(element::hbox({sv, element::text("Z")}), 20, 4);
    ASSERT_EQ(l7.size(), 3U);
    EXPECT_EQ(l7[0].w, 3);
    EXPECT_EQ(l7[1].x, 1);
    EXPECT_EQ(l7[1].y, 1);
    EXPECT_EQ(l7[2].x, 3);

    element empty_sv = element::scroll_view(element::empty());
    auto l8 = compute_layout(element::vbox({empty_sv}), 10, 5);
    ASSERT_EQ(l8.size(), 1U);
    EXPECT_EQ(l8[0].h, 0);

    element bare_sv = element::scroll_view(element::text("abc"));
    bare_sv.children().clear();
    auto l9 = compute_layout(element::hbox({bare_sv, element::text("Z")}), 20, 4);
    ASSERT_EQ(l9.size(), 2U);
    EXPECT_EQ(l9[0].w, 0);
    EXPECT_EQ(l9[1].x, 0);
}

TEST(TuiLayoutMeasureTest, EachWhenAndEmptyChildrenMeasure) {
    vector<string> items;
    items.push_back("abc");
    items.push_back("defgh");
    const element each = element::each<string>(items, [](const string& v, size_t) { return element::text(v); });
    auto l1 = compute_layout(each, 20, 10);
    ASSERT_EQ(l1.size(), 2U);
    EXPECT_EQ(l1[0].w, 3);
    EXPECT_EQ(l1[0].y, 0);
    EXPECT_EQ(l1[1].w, 5);
    EXPECT_EQ(l1[1].y, 1);

    auto l2 = compute_layout(element::hbox({each, element::text("Z")}), 20, 4);
    ASSERT_EQ(l2.size(), 3U);
    EXPECT_EQ(l2[2].x, 5);

    auto l3 = compute_layout(element::vbox({each}), 20, 10);
    ASSERT_EQ(l3.size(), 2U);
    EXPECT_EQ(l3[1].y, 1);

    const element when = element::when(true, [] { return element::text("yes"); });
    auto l4 = compute_layout(element::hbox({when, element::text("Z")}), 20, 4);
    ASSERT_EQ(l4.size(), 2U);
    EXPECT_EQ(l4[0].w, 3);
    EXPECT_EQ(l4[1].x, 3);

    const element empty_when = element::when(false, [] { return element::text("yes"); });
    auto l5 = compute_layout(empty_when, 20, 5);
    EXPECT_TRUE(l5.empty());

    const element empty_vbox = element::vbox({});
    auto l6 = compute_layout(empty_vbox, 10, 5);
    EXPECT_TRUE(l6.empty());

    const element with_empty = element::vbox({element::empty(), element::text("hi")});
    auto l7 = compute_layout(with_empty, 10, 5);
    ASSERT_EQ(l7.size(), 1U);
    EXPECT_EQ(l7[0].y, 0);
    EXPECT_EQ(l7[0].w, 2);
}

TEST(TuiLayoutTest, PanelAndBandMeasurements) {
    style panel_style;
    panel_style.border = style::border::single;
    panel_style.padding = tui_padding{1, 1, 1, 1};
    const element panel = element::panel(element::text("abc"), panel_style);
    auto lh = compute_layout(element::hbox({panel}), 20, 10);
    ASSERT_EQ(lh.size(), 2U);
    EXPECT_EQ(lh[0].w, 7);
    EXPECT_EQ(lh[1].x, 2);
    EXPECT_EQ(lh[1].y, 2);
    EXPECT_EQ(lh[1].w, 3);
    auto lv = compute_layout(element::vbox({panel}), 20, 10);
    ASSERT_EQ(lv.size(), 2U);
    EXPECT_EQ(lv[0].h, 5);
    EXPECT_EQ(lv[1].y, 2);
    EXPECT_EQ(lv[1].w, 3);

    style no_border_style;
    no_border_style.border = style::border::none;
    const element no_border = element::panel(element::text("ab"), no_border_style);
    auto l2 = compute_layout(element::vbox({no_border}), 20, 10);
    ASSERT_EQ(l2.size(), 2U);
    EXPECT_EQ(l2[0].h, 1);
    EXPECT_EQ(l2[1].x, 0);
    EXPECT_EQ(l2[1].y, 0);
    EXPECT_EQ(l2[1].w, 2);

    const element default_panel = element::panel(element::text("ab"));
    auto l3 = compute_layout(element::hbox({default_panel}), 20, 10);
    ASSERT_EQ(l3.size(), 2U);
    EXPECT_EQ(l3[0].w, 2);

    style band_style;
    band_style.border = style::border::single;
    band_style.padding = tui_padding{0, 2, 0, 2};
    const element band = element::band(element::text("ab"), band_style);
    auto l4 = compute_layout(element::hbox({band}), 20, 10);
    ASSERT_EQ(l4.size(), 2U);
    EXPECT_EQ(l4[0].w, 6);
    EXPECT_EQ(l4[0].w, 6);
    EXPECT_EQ(l4[1].x, 2);
    EXPECT_EQ(l4[1].y, 0);

    element bare_panel = element::panel(element::text("x"), panel_style);
    bare_panel.children().clear();
    auto l5 = compute_layout(element::hbox({bare_panel, element::text("Z")}), 20, 4);
    ASSERT_EQ(l5.size(), 2U);
    EXPECT_EQ(l5[0].w, 4);
    EXPECT_EQ(l5[1].x, 4);
    auto l6 = compute_layout(bare_panel, 10, 5);
    ASSERT_EQ(l6.size(), 1U);

    element bare_band = element::band(element::text("x"), band_style);
    bare_band.children().clear();
    auto l7 = compute_layout(element::hbox({bare_band, element::text("Z")}), 20, 4);
    ASSERT_EQ(l7.size(), 2U);
    EXPECT_EQ(l7[0].w, 4);
    EXPECT_EQ(l7[1].x, 4);

    const element empty_child_panel = element::panel(element::empty());
    auto l8 = compute_layout(empty_child_panel, 10, 5);
    ASSERT_EQ(l8.size(), 1U);
    EXPECT_EQ(l8[0].w, 10);
}

TEST(TuiLayoutTest, ScrollViewAppliesOffsetsPaddingAndClip) {
    vector<element> lines;
    for (int i = 0; i < 5; ++i) {
        lines.push_back(element::text("abcdefghij"));
    }
    style sv_style;
    sv_style.padding = tui_padding{1, 2, 1, 2};
    const element sv = element::scroll_view(element::vbox(move(lines)), sv_style, 1, 2);
    auto lay = compute_layout(sv, 12, 6);
    ASSERT_EQ(lay.size(), 5U);
    EXPECT_EQ(lay[0].w, 12);
    EXPECT_EQ(lay[0].h, 6);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(lay[static_cast<size_t>(i + 1)].x, 2);
        EXPECT_EQ(lay[static_cast<size_t>(i + 1)].y, i);
        EXPECT_EQ(lay[static_cast<size_t>(i + 1)].w, 10);
        EXPECT_EQ(lay[static_cast<size_t>(i + 1)].h, 1);
    }
}

TEST(TuiLayoutTest, JustifyModesPositionChildren) {
    struct expectation {
        style::justify justify;
        int first_x;
        int second_x;
    };
    const expectation cases[] = {
            {style::justify::start, 0, 3},         {style::justify::center, 2, 5},       {style::justify::end, 5, 8},
            {style::justify::space_between, 0, 8}, {style::justify::space_around, 1, 6},
    };
    for (const auto& item: cases) {
        box_props props;
        props.dir = style::direction::row;
        props.gap = 1;
        props.justify = item.justify;
        const element tree = element::hbox({element::text("ab"), element::text("cd")}, props);
        auto lay = compute_layout(tree, 10, 3);
        ASSERT_EQ(lay.size(), 2U) << static_cast<int>(item.justify);
        EXPECT_EQ(lay[0].x, item.first_x);
        EXPECT_EQ(lay[1].x, item.second_x);
        EXPECT_EQ(lay[0].w, 2);
        EXPECT_EQ(lay[1].w, 2);
    }

    box_props vprops;
    vprops.gap = 1;
    vprops.justify = style::justify::center;
    const element vertical = element::vbox({element::text("a"), element::text("b")}, vprops);
    auto vl = compute_layout(vertical, 5, 8);
    ASSERT_EQ(vl.size(), 2U);
    EXPECT_EQ(vl[0].y, 2);
    EXPECT_EQ(vl[1].y, 4);
}

TEST(TuiLayoutTest, OverflowShrinksNonFlexChildren) {
    box_props props;
    props.dir = style::direction::row;
    props.gap = 1;
    const element shrink = element::hbox({element::text("aaaa"), element::text("bbbb")}, props);
    auto l1 = compute_layout(shrink, 6, 2);
    ASSERT_EQ(l1.size(), 2U);
    EXPECT_EQ(l1[0].x, 0);
    EXPECT_EQ(l1[0].w, 2);
    EXPECT_EQ(l1[1].x, 3);
    EXPECT_EQ(l1[1].w, 3);

    const element gap_over = element::hbox({element::text(""), element::text("")}, props);
    auto l2 = compute_layout(gap_over, 0, 2);
    ASSERT_EQ(l2.size(), 2U);
    EXPECT_EQ(l2[0].w, 0);
    EXPECT_EQ(l2[1].x, 1);
    EXPECT_EQ(l2[1].w, 0);

    style grow_style;
    grow_style.flex_grow = 1.0F;
    const element flex = element::hbox({element::text("aaaa"), element::text("x", grow_style)});
    auto l3 = compute_layout(flex, 2, 2);
    ASSERT_EQ(l3.size(), 2U);
    EXPECT_EQ(l3[0].w, 2);
    EXPECT_EQ(l3[0].x, 0);
    EXPECT_EQ(l3[1].w, 0);
    EXPECT_EQ(l3[1].x, 2);
}

TEST(TuiLayoutTest, FlexWrapJustifyAndAlignContent) {
    struct expectation {
        style::justify justify;
        int line1_first;
        int line1_second;
        int line2_first;
    };
    const expectation cases[] = {
            {style::justify::start, 0, 5, 0},        {style::justify::center, 1, 6, 2},
            {style::justify::end, 2, 7, 4},          {style::justify::space_between, 0, 7, 0},
            {style::justify::space_around, 0, 6, 2},
    };
    for (const auto& item: cases) {
        box_props props;
        props.dir = style::direction::row;
        props.wrap = true;
        props.gap = 1;
        props.align_content = style::align::start;
        props.justify = item.justify;
        const element tree =
                element::flexbox({element::text("aaaa"), element::text("bbb"), element::text("cccccc")}, props);
        auto lay = compute_layout(tree, 10, 6);
        ASSERT_EQ(lay.size(), 3U) << static_cast<int>(item.justify);
        EXPECT_EQ(lay[0].x, item.line1_first);
        EXPECT_EQ(lay[1].x, item.line1_second);
        EXPECT_EQ(lay[2].x, item.line2_first);
    }

    struct align_expectation {
        enum style::align align_content;
        int y0;
        int y1;
        int y2;
    };
    const align_expectation aligns[] = {
            {style::align::start, 0, 2, 4},
            {style::align::center, 2, 4, 6},
            {style::align::end, 5, 7, 9},
            {style::align::stretch, 0, 3, 6},
    };
    for (const auto& item: aligns) {
        box_props props;
        props.dir = style::direction::row;
        props.wrap = true;
        props.cross_gap = 1;
        props.align_content = item.align_content;
        const element tree =
                element::flexbox({element::text("aaaa"), element::text("bbbb"), element::text("cccc")}, props);
        auto lay = compute_layout(tree, 4, 10);
        ASSERT_EQ(lay.size(), 3U) << static_cast<int>(item.align_content);
        EXPECT_EQ(lay[0].y, item.y0);
        EXPECT_EQ(lay[1].y, item.y1);
        EXPECT_EQ(lay[2].y, item.y2);
    }

    box_props exact;
    exact.dir = style::direction::row;
    exact.wrap = true;
    exact.cross_gap = 1;
    exact.align_content = style::align::stretch;
    const element exact_tree =
            element::flexbox({element::text("aaaa"), element::text("bbbb"), element::text("cccc")}, exact);
    auto exact_lay = compute_layout(exact_tree, 4, 5);
    ASSERT_EQ(exact_lay.size(), 3U);
    EXPECT_EQ(exact_lay[0].y, 0);
    EXPECT_EQ(exact_lay[1].y, 2);
    EXPECT_EQ(exact_lay[2].y, 4);
}

TEST(TuiLayoutTest, FlexWrapChildAlignmentAndColumnWrap) {
    style center_style;
    center_style.align = style::align::center;
    style end_style;
    end_style.align = style::align::end;
    style stretch_style;
    stretch_style.align = style::align::stretch;
    box_props row_props;
    row_props.dir = style::direction::row;
    row_props.wrap = true;
    const element row = element::flexbox({element::text("aa", center_style), element::text("bb", end_style),
                                          element::text("cc", stretch_style), element::text("dd")},
                                         row_props);
    auto lr = compute_layout(row, 20, 4);
    ASSERT_EQ(lr.size(), 4U);
    EXPECT_EQ(lr[0].x, 0);
    EXPECT_EQ(lr[1].x, 2);
    EXPECT_EQ(lr[2].x, 4);
    EXPECT_EQ(lr[3].x, 6);
    for (size_t i = 0; i < lr.size(); ++i) {
        EXPECT_EQ(lr[i].y, 0);
        EXPECT_EQ(lr[i].h, 1);
    }

    style center_col;
    center_col.align = style::align::center;
    center_col.height = style::size_hint{style::size_hint::fixed, 2};
    style end_col;
    end_col.align = style::align::end;
    end_col.height = style::size_hint{style::size_hint::fixed, 2};
    style stretch_col;
    stretch_col.align = style::align::stretch;
    stretch_col.height = style::size_hint{style::size_hint::fixed, 2};
    style default_col;
    default_col.height = style::size_hint{style::size_hint::fixed, 2};
    box_props col_props;
    col_props.dir = style::direction::column;
    col_props.wrap = true;
    const element column = element::flexbox({element::text("aa", center_col), element::text("bb", end_col),
                                             element::text("cc", stretch_col), element::text("dd", default_col)},
                                            col_props);
    auto lc = compute_layout(column, 2, 4);
    ASSERT_EQ(lc.size(), 4U);
    EXPECT_EQ(lc[0].x, 0);
    EXPECT_EQ(lc[1].x, 0);
    EXPECT_EQ(lc[2].x, 0);
    EXPECT_EQ(lc[3].x, 0);
    EXPECT_EQ(lc[0].y, 0);
    EXPECT_EQ(lc[1].y, 2);
    EXPECT_EQ(lc[2].y, 0);
    EXPECT_EQ(lc[3].y, 2);
    EXPECT_EQ(lc[0].h, 2);
    EXPECT_EQ(lc[2].h, 2);
}

TEST(TuiLayoutTest, GridBoxDistributesSpaceAndRespectsFlexGrow) {
    style tall_style;
    tall_style.height = style::size_hint{style::size_hint::fixed, 2};
    const element grid = element::gridbox({
            {element::text("aa"), element::text("bbbb")},
            {element::text("cc"), element::text("dd", tall_style)},
    });
    auto lg = compute_layout(grid, 10, 10);
    ASSERT_EQ(lg.size(), 4U);
    EXPECT_EQ(lg[0].x, 0);
    EXPECT_EQ(lg[0].y, 0);
    EXPECT_EQ(lg[0].w, 2);
    EXPECT_EQ(lg[0].h, 1);
    EXPECT_EQ(lg[1].x, 4);
    EXPECT_EQ(lg[1].w, 4);
    EXPECT_EQ(lg[2].x, 0);
    EXPECT_EQ(lg[2].y, 4);
    EXPECT_EQ(lg[3].x, 4);
    EXPECT_EQ(lg[3].y, 4);
    EXPECT_EQ(lg[3].w, 2);
    EXPECT_EQ(lg[3].h, 2);

    style fixed_style;
    fixed_style.flex_grow = 0.0F;
    const element fixed_grid = element::gridbox({{element::text("a", fixed_style), element::text("b")}});
    auto lf = compute_layout(fixed_grid, 10, 3);
    ASSERT_EQ(lf.size(), 2U);
    EXPECT_EQ(lf[0].x, 0);
    EXPECT_EQ(lf[0].w, 1);
    EXPECT_EQ(lf[1].x, 1);
    EXPECT_EQ(lf[1].w, 1);

    const element empty_grid = element::gridbox({});
    auto le = compute_layout(empty_grid, 10, 5);
    EXPECT_TRUE(le.empty());

    const element single_grid = element::gridbox({{element::text("z")}});
    auto l1 = compute_layout(single_grid, 5, 3);
    ASSERT_EQ(l1.size(), 1U);
    EXPECT_EQ(l1[0].w, 1);
    EXPECT_EQ(l1[0].h, 1);
}

TEST(TuiLayoutTest, MarginPaddingAndFixedHints) {
    style fixed;
    fixed.width = style::size_hint{style::size_hint::fixed, 10};
    fixed.height = style::size_hint{style::size_hint::fixed, 4};
    fixed.padding = tui_padding{1, 2, 1, 2};
    fixed.margin = tui_margin{1, 2, 3, 4};
    const element fixed_el = element::text("hi", fixed);
    auto lf = compute_layout(fixed_el, 30, 20);
    ASSERT_EQ(lf.size(), 1U);
    EXPECT_EQ(lf[0].x, 4);
    EXPECT_EQ(lf[0].y, 1);
    EXPECT_EQ(lf[0].w, 20);
    EXPECT_EQ(lf[0].h, 10);

    style natural;
    natural.padding = tui_padding{1, 2, 1, 2};
    natural.margin = tui_margin{1, 2, 3, 4};
    const element natural_el = element::text("hi", natural);
    auto ln = compute_layout(natural_el, 30, 20);
    ASSERT_EQ(ln.size(), 1U);
    EXPECT_EQ(ln[0].x, 4);
    EXPECT_EQ(ln[0].y, 1);
    EXPECT_EQ(ln[0].w, 12);
    EXPECT_EQ(ln[0].h, 7);
}

TEST(TuiLayoutTest, ClipBottomDropsRowsBelowViewport) {
    const element tree = element::vbox({element::text("a"), element::text("b"), element::text("c")});
    auto l2 = compute_layout(tree, 10, 2);
    ASSERT_EQ(l2.size(), 2U);
    EXPECT_EQ(l2[0].y, 0);
    EXPECT_EQ(l2[1].y, 1);

    auto l0 = compute_layout(tree, 10, 0);
    EXPECT_EQ(l0.size(), 3U);

    auto ln = compute_layout(tree, 10, -3);
    EXPECT_EQ(ln.size(), 3U);
}

TEST(TuiLayoutCacheTest, NestedDirtySubtreeRecalculatesMeasurements) {
    element tree = element::vbox({element::text("abc"), element::text("defgh")});
    auto l1 = compute_layout(tree, 10, 5);
    ASSERT_EQ(l1.size(), 2U);
    EXPECT_EQ(l1[0].w, 3);
    EXPECT_EQ(l1[1].w, 5);

    auto l2 = compute_layout(tree, 20, 6);
    ASSERT_EQ(l2.size(), 2U);
    EXPECT_EQ(l2[0].w, 3);
    EXPECT_EQ(l2[1].w, 5);

    tree.children()[0] = element::text("abcdef");
    auto l3 = compute_layout(tree, 25, 7);
    ASSERT_EQ(l3.size(), 2U);
    EXPECT_EQ(l3[0].w, 6);
    EXPECT_EQ(l3[1].w, 5);
}

TEST(TuiLayoutTest, TextInputAndCheckboxInContainersUseIntrinsicSizes) {
    leaf_component holder;
    auto& text = holder.make_state<string>("ab");
    const element input = element::text_input(text);
    auto l1 = compute_layout(element::hbox({input, element::text("Z")}), 20, 3);
    ASSERT_EQ(l1.size(), 2U);
    EXPECT_EQ(l1[0].w, 4);
    EXPECT_EQ(l1[1].x, 4);
}
