#include <NeForce/tui/component/renderer.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct focusable_leaf : component<> {
        element render() override { return element::text("leaf"); }

        NEFORCE_NODISCARD bool focusable() const override { return true; }
    };

    struct wrapper_host : component<> {
        element render() override { return element::empty(); }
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

TEST(TuiComponentRendererTest, OverridesRenderAndDelegatesEventsToChild) {
    auto child = make_unique<leaf_component>();
    auto* raw = child.get();
    auto wrapped = components::renderer(move(child), [] { return element::text("override"); });
    EXPECT_EQ(wrapped->child_count(), 1U);
    EXPECT_EQ(wrapped->child_at(0), raw);
    EXPECT_TRUE(wrapped->focusable());
    EXPECT_EQ(wrapped->render().kind(), element::kind::text);
    EXPECT_EQ(wrapped->render().text(), "override");

    raw->consume_keys = false;
    EXPECT_FALSE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 1);
    raw->consume_keys = true;
    EXPECT_TRUE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 2);
    mouse_event me;
    me.x = 5;
    EXPECT_TRUE(wrapped->on_mouse(me));
    EXPECT_EQ(raw->mouse_calls, 1);
    EXPECT_EQ(raw->last_mouse_x, 5);

    raw->leaf_focusable = false;
    EXPECT_FALSE(wrapped->focusable());
}

TEST(TuiComponentRendererTest, StandaloneRendererHasNoChild) {
    int calls = 0;
    auto wrapped = components::renderer([&] {
        ++calls;
        return element::text("solo");
    });
    EXPECT_EQ(wrapped->child_count(), 0U);
    EXPECT_FALSE(wrapped->focusable());
    EXPECT_EQ(wrapped->render().text(), "solo");
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(wrapped->on_mouse(mouse_event{}));
}

TEST(TuiComponentRendererTest, FocusAwareRendererReceivesFocusedFlag) {
    auto child = make_unique<leaf_component>();
    auto* raw = child.get();
    auto wrapped = components::renderer(
            move(child), [](const bool focused) { return element::text(focused ? "focused" : "unfocused"); });
    wrapper_host host;
    auto* wraw = wrapped.get();
    host.add_child(move(wrapped));

    EXPECT_EQ(wraw->render().text(), "focused");
    host.set_active_child(nullptr);
    EXPECT_EQ(wraw->render().text(), "unfocused");
    host.set_active_child(wraw);
    EXPECT_EQ(wraw->render().text(), "focused");

    raw->consume_keys = true;
    EXPECT_TRUE(wraw->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 1);
    EXPECT_TRUE(wraw->focusable());
    raw->leaf_focusable = false;
    EXPECT_FALSE(wraw->focusable());
}

TEST(TuiComponentRendererTest, CatchEventInterceptsOrFallsBackToChild) {
    auto child = make_unique<leaf_component>();
    auto* raw = child.get();
    bool consume = true;
    int handled = 0;
    auto wrapped = components::catch_event(move(child), [&](const key_event&) {
        ++handled;
        return consume;
    });
    EXPECT_EQ(wrapped->render().text(), "leaf");
    EXPECT_TRUE(wrapped->focusable());

    EXPECT_TRUE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(handled, 1);
    EXPECT_EQ(raw->key_calls, 0);

    consume = false;
    raw->consume_keys = true;
    EXPECT_TRUE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(handled, 2);
    EXPECT_EQ(raw->key_calls, 1);
    raw->consume_keys = false;
    EXPECT_FALSE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 2);

    raw->leaf_focusable = false;
    EXPECT_FALSE(wrapped->focusable());
}

TEST(TuiComponentRendererTest, MaybeFollowsShowPointerAndBlocksHiddenEvents) {
    auto child = make_unique<leaf_component>();
    auto* raw = child.get();
    bool show = false;
    auto wrapped = components::maybe(move(child), &show);
    EXPECT_FALSE(wrapped->focusable());
    EXPECT_EQ(wrapped->render().kind(), element::kind::empty);
    EXPECT_FALSE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 0);

    show = true;
    EXPECT_TRUE(wrapped->focusable());
    EXPECT_EQ(wrapped->render().kind(), element::kind::text);
    EXPECT_EQ(wrapped->render().text(), "leaf");
    raw->consume_keys = false;
    EXPECT_FALSE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 1);
    raw->consume_keys = true;
    EXPECT_TRUE(wrapped->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(raw->key_calls, 2);
    raw->leaf_focusable = false;
    EXPECT_FALSE(wrapped->focusable());

    auto always = components::maybe(make_unique<leaf_component>(), nullptr);
    EXPECT_TRUE(always->focusable());
    EXPECT_EQ(always->render().kind(), element::kind::text);
}
