#include <NeForce/tui/event_dispatcher.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct test_component : component<> {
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
} // namespace


TEST(TuiEventDispatcherTest, DispatchKeyTab) {
    focus_manager fm;
    event_dispatcher ed(fm);
    test_component root;

    bool dirty_marked = false;
    ed.set_dirty_callback([&] { dirty_marked = true; });

    key_event tab;
    tab.key = key_event::type::tab;
    bool handled = ed.dispatch_key(tab, &root);
    EXPECT_TRUE(handled);
    EXPECT_TRUE(dirty_marked);
}

TEST(TuiEventDispatcherTest, DispatchKeyShiftTab) {
    focus_manager fm;
    event_dispatcher ed(fm);
    test_component root;

    key_event stab;
    stab.key = key_event::type::tab_reverse;
    bool handled = ed.dispatch_key(stab, &root);
    EXPECT_TRUE(handled);
}

TEST(TuiEventDispatcherTest, DispatchKeyNullRoot) {
    focus_manager fm;
    event_dispatcher ed(fm);
    key_event ev;
    ev.key = key_event::type::tab;
    EXPECT_FALSE(ed.dispatch_key(ev, nullptr));
}

TEST(TuiEventDispatcherTest, DispatchMouseRelease) {
    focus_manager fm;
    event_dispatcher ed(fm);
    mouse_event me;
    me.action = mouse_action::release;
    me.x = 0;
    me.y = 0;
    vector<layout_rect> layout;
    element tree = element::empty();
    vector<scrollbar_hit> hits;
    EXPECT_FALSE(ed.dispatch_mouse(me, nullptr, layout, tree, hits));
}

TEST(TuiEventDispatcherTest, SetDirtyCallback) {
    focus_manager fm;
    event_dispatcher ed(fm);
    bool called = false;
    ed.set_dirty_callback([&] { called = true; });

    test_component root;
    key_event ev;
    ev.key = key_event::type::tab;
    ed.dispatch_key(ev, &root);
    EXPECT_TRUE(called);
}
