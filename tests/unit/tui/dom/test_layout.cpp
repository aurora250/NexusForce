#include <NeForce/tui/dom/layout.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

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
