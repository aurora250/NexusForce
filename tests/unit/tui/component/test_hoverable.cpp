#include <NeForce/tui/component/hoverable.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct leaf_component : component<> {
        string label = "leaf";
        int key_calls = 0;
        int mouse_calls = 0;
        bool consume_keys = false;
        bool leaf_focusable = true;
        key_event::type last_key = key_event::type::unknown;
        int last_mouse_x = -1;

        element render() override { return element::text(label); }

        bool on_key(const key_event& e) override {
            ++key_calls;
            last_key = e.key;
            return consume_keys;
        }

        bool on_mouse(const mouse_event& e) override {
            ++mouse_calls;
            last_mouse_x = e.x;
            return true;
        }

        NEFORCE_NODISCARD bool focusable() const override { return leaf_focusable; }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }

        component_base* adopt(unique_ptr<component_base> child) {
            component_base* raw = child.get();
            add_child(move(child));
            return raw;
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    key_event make_key(const key_event::type t, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = t;
        e.mods = mods;
        return e;
    }

    mouse_event make_mouse(const mouse_action action) {
        mouse_event e;
        e.x = 4;
        e.y = 7;
        e.button = mouse_button::left;
        e.action = action;
        return e;
    }
} // namespace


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
