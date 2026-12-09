#include <NeForce/tui/component/hoverable.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiHoverableTest, RendersChildElement) {
    auto comp = hoverable(make_unique<leaf_component>(), [] {}, [] {});
    EXPECT_EQ(comp->render().text(), "leaf");
}

TEST(TuiHoverableTest, FocusabilityFollowsChild) {
    auto focusable_child = make_unique<leaf_component>();
    focusable_child->leaf_focusable = true;
    EXPECT_TRUE(hoverable(move(focusable_child), [] {}, [] {})->focusable());

    auto plain_child = make_unique<leaf_component>();
    plain_child->leaf_focusable = false;
    EXPECT_FALSE(hoverable(move(plain_child), [] {}, [] {})->focusable());
}

TEST(TuiHoverableTest, MouseMoveInvokesEnterOnce) {
    int enters = 0;
    int leaves = 0;
    auto comp = hoverable(make_unique<leaf_component>(), [&enters] { ++enters; }, [&leaves] { ++leaves; });

    comp->on_mouse(make_mouse(mouse_action::move));
    comp->on_mouse(make_mouse(mouse_action::move));

    EXPECT_EQ(enters, 1);
    EXPECT_EQ(leaves, 0);
}

TEST(TuiHoverableTest, MouseLeaveInvokesLeaveCallback) {
    int enters = 0;
    int leaves = 0;
    auto comp = hoverable(make_unique<leaf_component>(), [&enters] { ++enters; }, [&leaves] { ++leaves; });

    comp->on_mouse(make_mouse(mouse_action::move));
    comp->on_mouse_leave();

    EXPECT_EQ(enters, 1);
    EXPECT_EQ(leaves, 1);
}

TEST(TuiHoverableTest, LeaveWithoutEnterDoesNotInvokeCallback) {
    int leaves = 0;
    auto comp = hoverable(make_unique<leaf_component>(), [] {}, [&leaves] { ++leaves; });

    comp->on_mouse_leave();

    EXPECT_EQ(leaves, 0);
}

TEST(TuiHoverableTest, WritesHoveredFlag) {
    bool hovered = false;
    auto comp = hoverable(make_unique<leaf_component>(), &hovered);

    comp->on_mouse(make_mouse(mouse_action::move));
    EXPECT_TRUE(hovered);

    comp->on_mouse_leave();
    EXPECT_FALSE(hovered);
}

TEST(TuiHoverableTest, ForwardsEventsToChild) {
    auto* raw = new leaf_component();
    auto comp = hoverable(unique_ptr<component_base>(raw), [] {}, [] {});

    comp->on_key(make_key(key_event::type::enter));
    comp->on_mouse(make_mouse(mouse_action::press));

    EXPECT_EQ(raw->key_calls, 1);
    EXPECT_EQ(raw->mouse_calls, 1);
    EXPECT_EQ(raw->last_mouse_x, 4);
}
