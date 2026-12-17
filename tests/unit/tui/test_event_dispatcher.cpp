#include <NeForce/tui/event_dispatcher.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;

namespace {
    struct scripted_component : component_base {
        bool preview_result = false;
        bool key_result = false;
        bool paste_result = false;
        bool mouse_result = false;
        bool leaf_focusable = true;
        int preview_calls = 0;
        int key_calls = 0;
        int paste_calls = 0;
        int mouse_calls = 0;
        int leave_calls = 0;

        element render() override { return element::text("s"); }

        bool preview_key(const key_event&) override {
            ++preview_calls;
            return preview_result;
        }

        bool on_key(const key_event&) override {
            ++key_calls;
            return key_result;
        }

        bool on_mouse(const mouse_event&) override {
            ++mouse_calls;
            return mouse_result;
        }

        void on_mouse_leave() override { ++leave_calls; }

        bool on_paste(const paste_event&) override {
            ++paste_calls;
            return paste_result;
        }

        NEFORCE_NODISCARD bool focusable() const override { return leaf_focusable; }
    };

    scrollbar_hit make_vertical_hit(void* state_ptr) {
        scrollbar_hit hit{};
        hit.scroll_state = state_ptr;
        hit.track_x = 10;
        hit.track_y = 2;
        hit.track_h = 10;
        hit.thumb_pos = 2;
        hit.thumb_size = 3;
        hit.content_h = 30;
        hit.sv_x = 0;
        hit.sv_w = 20;
        hit.vertical = true;
        return hit;
    }

    scrollbar_hit make_horizontal_hit(void* state_ptr) {
        scrollbar_hit hit{};
        hit.scroll_state = state_ptr;
        hit.track_x = 1;
        hit.track_y = 5;
        hit.track_h = 10;
        hit.thumb_pos = 2;
        hit.thumb_size = 3;
        hit.content_h = 30;
        hit.sv_x = 0;
        hit.sv_w = 20;
        hit.vertical = false;
        return hit;
    }

    element owned_tree(component_base* first, component_base* second, vector<layout_rect>& layout) {
        element e1 = element::text("aa");
        e1.set_owner(first);
        element e2 = element::text("bb");
        e2.set_owner(second);
        element tree = element::vbox({e1, e2});
        layout = compute_layout(tree, 20, 10);
        return tree;
    }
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

TEST(TuiEventDispatcherTest, PreviewKeyConsumesBeforeFocusedComponent) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.preview_result = true;
    root.add_child(make_unique<scripted_component>());
    auto* child = static_cast<scripted_component*>(root.child_at(0));
    fm.rebuild_chain(&root);
    fm.set_focus(child);

    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });
    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.preview_calls, 1);
    EXPECT_EQ(child->key_calls, 0);
    EXPECT_EQ(dirty, 0);
}

TEST(TuiEventDispatcherTest, FocusedKeyConsumptionAndPassThroughRules) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.add_child(make_unique<scripted_component>());
    auto* child = static_cast<scripted_component*>(root.child_at(0));
    fm.rebuild_chain(&root);
    fm.set_focus(child);

    child->key_result = true;
    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(child->key_calls, 1);
    EXPECT_EQ(root.key_calls, 0);

    child->key_result = false;
    EXPECT_FALSE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(child->key_calls, 2);
    EXPECT_EQ(root.key_calls, 0);

    child->set_pass_through(true);
    EXPECT_FALSE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.key_calls, 1);
    root.key_result = true;
    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.key_calls, 2);
}

TEST(TuiEventDispatcherTest, FocusedRootWithPassThroughIsNotCalledTwice) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.set_pass_through(true);
    fm.rebuild_chain(&root);
    fm.set_focus(&root);
    EXPECT_FALSE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.key_calls, 1);
}

TEST(TuiEventDispatcherTest, KeyWithoutFocusedComponentFallsToRoot) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.key_result = false;
    EXPECT_FALSE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.preview_calls, 1);
    EXPECT_EQ(root.key_calls, 1);
    root.key_result = true;
    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::enter), &root));
    EXPECT_EQ(root.key_calls, 2);
}

TEST(TuiEventDispatcherTest, TabNavigationMovesFocusForwardBackwardAndWithShift) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.leaf_focusable = false;
    root.add_child(make_unique<scripted_component>());
    root.add_child(make_unique<scripted_component>());
    auto* first = static_cast<scripted_component*>(root.child_at(0));
    auto* second = static_cast<scripted_component*>(root.child_at(1));
    fm.rebuild_chain(&root);
    fm.set_focus(first);
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::tab), &root));
    EXPECT_EQ(fm.focused(), second);
    EXPECT_EQ(dirty, 1);

    EXPECT_TRUE(ed.dispatch_key(make_key(key_event::type::tab_reverse, key_modifier::shift), &root));
    EXPECT_EQ(fm.focused(), first);
    EXPECT_EQ(dirty, 2);

    key_event shifted;
    shifted.key = key_event::type::tab;
    shifted.mods = key_modifier::shift;
    EXPECT_TRUE(ed.dispatch_key(shifted, &root));
    EXPECT_EQ(fm.focused(), second);
    EXPECT_EQ(dirty, 3);
}

TEST(TuiEventDispatcherTest, PasteRoutesToFocusedOrRootWithPassThrough) {
    focus_manager fm;
    event_dispatcher ed(fm);
    paste_event paste;
    paste.text = "abc";
    EXPECT_FALSE(ed.dispatch_paste(paste, nullptr));

    scripted_component root;
    root.paste_result = false;
    EXPECT_FALSE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(root.paste_calls, 1);
    root.paste_result = true;
    EXPECT_TRUE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(root.paste_calls, 2);

    root.paste_result = false;
    root.add_child(make_unique<scripted_component>());
    auto* child = static_cast<scripted_component*>(root.child_at(0));
    fm.rebuild_chain(&root);
    fm.set_focus(child);

    child->paste_result = true;
    EXPECT_TRUE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(child->paste_calls, 1);
    EXPECT_EQ(root.paste_calls, 2);

    child->paste_result = false;
    EXPECT_FALSE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(child->paste_calls, 2);
    EXPECT_EQ(root.paste_calls, 2);

    child->set_pass_through(true);
    EXPECT_FALSE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(root.paste_calls, 3);
    root.paste_result = true;
    EXPECT_TRUE(ed.dispatch_paste(paste, &root));
    EXPECT_EQ(root.paste_calls, 4);
}

TEST(TuiEventDispatcherTest, WheelScrollsVerticalScrollbarsAndClamps) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    leaf_component owner;
    auto& st = owner.make_state<int>(5);
    vector<scrollbar_hit> hits;
    hits.push_back(make_vertical_hit(&st));
    vector<layout_rect> layout;
    element tree = element::empty();
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    mouse_event wheel;
    wheel.action = mouse_action::wheel;
    wheel.button = mouse_button::wheelup;
    wheel.x = 5;
    wheel.y = 5;
    EXPECT_TRUE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 2);
    EXPECT_EQ(dirty, 1);

    wheel.button = mouse_button::wheeldown;
    EXPECT_TRUE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 5);
    EXPECT_EQ(dirty, 2);

    st = 0;
    wheel.button = mouse_button::wheelup;
    EXPECT_TRUE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 0);

    st = 20;
    wheel.button = mouse_button::wheeldown;
    EXPECT_TRUE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 20);

    wheel.button = mouse_button::middle;
    EXPECT_FALSE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));

    wheel.button = mouse_button::wheelup;
    wheel.x = 50;
    EXPECT_FALSE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));

    hits.clear();
    scrollbar_hit horizontal_hit = make_horizontal_hit(&st);
    hits.push_back(horizontal_hit);
    wheel.x = 5;
    wheel.y = 5;
    EXPECT_FALSE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
}

TEST(TuiEventDispatcherTest, VerticalScrollbarDragAndTrackPress) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    leaf_component owner;
    auto& st = owner.make_state<int>(5);
    vector<scrollbar_hit> hits;
    hits.push_back(make_vertical_hit(&st));
    vector<layout_rect> layout;
    element tree = element::empty();
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 10;
    press.y = 4;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_TRUE(ed.is_dragging());
    EXPECT_EQ(st.value(), 5);
    EXPECT_EQ(dirty, 0);

    mouse_event move = press;
    move.action = mouse_action::move;
    move.y = 12;
    EXPECT_TRUE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 20);
    EXPECT_EQ(dirty, 1);

    move.y = 0;
    EXPECT_TRUE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 0);
    EXPECT_EQ(dirty, 2);

    vector<scrollbar_hit> no_match;
    move.y = 6;
    EXPECT_FALSE(ed.dispatch_mouse(move, &root, layout, tree, no_match));
    EXPECT_TRUE(ed.is_dragging());

    mouse_event release;
    release.action = mouse_action::release;
    release.x = 10;
    release.y = 3;
    EXPECT_TRUE(ed.dispatch_mouse(release, &root, layout, tree, hits));
    EXPECT_FALSE(ed.is_dragging());

    press.y = 9;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_TRUE(ed.is_dragging());
    EXPECT_EQ(st.value(), 17);
    EXPECT_EQ(dirty, 3);
}

TEST(TuiEventDispatcherTest, HorizontalScrollbarDragAndTrackPress) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    leaf_component owner;
    auto& st = owner.make_state<int>(5);
    vector<scrollbar_hit> hits;
    hits.push_back(make_horizontal_hit(&st));
    vector<layout_rect> layout;
    element tree = element::empty();
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 3;
    press.y = 5;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_TRUE(ed.is_dragging());
    EXPECT_EQ(st.value(), 5);
    EXPECT_EQ(dirty, 0);

    mouse_event move = press;
    move.action = mouse_action::move;
    move.x = 3;
    EXPECT_TRUE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 2);
    EXPECT_EQ(dirty, 1);

    move.x = 50;
    EXPECT_TRUE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 20);
    EXPECT_EQ(dirty, 2);

    mouse_event release;
    release.action = mouse_action::release;
    release.x = 3;
    release.y = 5;
    EXPECT_TRUE(ed.dispatch_mouse(release, &root, layout, tree, hits));
    EXPECT_FALSE(ed.is_dragging());

    press.x = 9;
    press.y = 5;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_TRUE(ed.is_dragging());
    EXPECT_EQ(st.value(), 20);
    EXPECT_EQ(dirty, 3);
}

TEST(TuiEventDispatcherTest, ClickableElementConsumesPressAndMarksDirty) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    int clicks = 0;
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });
    element tree = element::button("go", [&] { ++clicks; });
    auto layout = compute_layout(tree, 20, 5);
    vector<scrollbar_hit> hits;
    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 1;
    press.y = 0;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_EQ(clicks, 1);
    EXPECT_EQ(dirty, 1);

    element plain = element::button("go", function<void()>());
    plain.set_owner(&root);
    auto plain_layout = compute_layout(plain, 20, 5);
    root.mouse_result = true;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, plain_layout, plain, hits));
    EXPECT_EQ(root.mouse_calls, 1);
}

TEST(TuiEventDispatcherTest, MouseTargetTracksLeaveCaptureAndClickHover) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    scripted_component first;
    scripted_component second;
    second.leaf_focusable = false;
    vector<layout_rect> layout;
    element tree = owned_tree(&first, &second, layout);
    ASSERT_EQ(layout.size(), 2U);
    vector<scrollbar_hit> hits;
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 0;
    press.y = layout[0].y;
    first.mouse_result = true;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_EQ(first.mouse_calls, 1);
    EXPECT_EQ(fm.focused(), &first);
    EXPECT_EQ(dirty, 1);

    mouse_event release = press;
    release.action = mouse_action::release;
    EXPECT_TRUE(ed.dispatch_mouse(release, &root, layout, tree, hits));
    EXPECT_EQ(first.mouse_calls, 2);

    mouse_event move = press;
    move.action = mouse_action::move;
    move.y = layout[1].y;
    EXPECT_FALSE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    EXPECT_EQ(second.mouse_calls, 1);
    EXPECT_EQ(first.leave_calls, 1);
    EXPECT_EQ(fm.focused(), &first);

    press.y = layout[1].y;
    EXPECT_FALSE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_EQ(second.mouse_calls, 2);
    EXPECT_EQ(fm.focused(), nullptr);
    EXPECT_EQ(dirty, 2);

    press.x = 50;
    press.y = 50;
    EXPECT_FALSE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_EQ(second.leave_calls, 1);
    EXPECT_EQ(first.leave_calls, 1);
    EXPECT_EQ(dirty, 2);
}

TEST(TuiEventDispatcherTest, MouseCaptureRoutesReleaseAndClearsFocusOutside) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    scripted_component first;
    scripted_component second;
    vector<layout_rect> layout;
    element tree = owned_tree(&first, &second, layout);
    vector<scrollbar_hit> hits;
    int dirty = 0;
    ed.set_dirty_callback([&] { ++dirty; });

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 0;
    press.y = layout[0].y;
    first.mouse_result = true;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_EQ(fm.focused(), &first);

    mouse_event release = press;
    release.action = mouse_action::release;
    release.x = 50;
    release.y = 50;
    EXPECT_TRUE(ed.dispatch_mouse(release, &root, layout, tree, hits));
    EXPECT_EQ(first.mouse_calls, 2);
    EXPECT_EQ(fm.focused(), &first);

    mouse_event empty_press = press;
    empty_press.x = 50;
    empty_press.y = 50;
    EXPECT_FALSE(ed.dispatch_mouse(empty_press, &root, layout, tree, hits));
    EXPECT_EQ(fm.focused(), nullptr);
    EXPECT_EQ(dirty, 2);

    ed.set_dirty_callback(function<void()>());
    EXPECT_FALSE(ed.dispatch_mouse(empty_press, &root, layout, tree, hits));
    EXPECT_EQ(fm.focused(), nullptr);
}

TEST(TuiEventDispatcherTest, KeyboardAndMouseWithoutDirtyCallbackDoNotCrash) {
    focus_manager fm;
    event_dispatcher ed(fm);
    scripted_component root;
    root.leaf_focusable = true;
    root.add_child(make_unique<scripted_component>());
    auto* child = static_cast<scripted_component*>(root.child_at(0));
    fm.rebuild_chain(&root);
    fm.set_focus(child);
    EXPECT_FALSE(ed.dispatch_key(make_key(key_event::type::enter), &root));

    leaf_component owner;
    auto& st = owner.make_state<int>(0);
    vector<scrollbar_hit> hits;
    hits.push_back(make_vertical_hit(&st));
    vector<layout_rect> layout;
    element tree = element::empty();

    mouse_event wheel;
    wheel.action = mouse_action::wheel;
    wheel.button = mouse_button::wheeldown;
    wheel.x = 5;
    wheel.y = 5;
    EXPECT_TRUE(ed.dispatch_mouse(wheel, &root, layout, tree, hits));
    EXPECT_EQ(st.value(), 3);

    mouse_event press;
    press.action = mouse_action::press;
    press.x = 10;
    press.y = 9;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, layout, tree, hits));
    EXPECT_TRUE(ed.is_dragging());

    mouse_event move = press;
    move.action = mouse_action::move;
    move.y = 12;
    EXPECT_TRUE(ed.dispatch_mouse(move, &root, layout, tree, hits));
    mouse_event release = press;
    release.action = mouse_action::release;
    EXPECT_TRUE(ed.dispatch_mouse(release, &root, layout, tree, hits));
    EXPECT_FALSE(ed.is_dragging());

    scripted_component leaf;
    vector<layout_rect> leaf_layout;
    element owned = owned_tree(&leaf, &leaf, leaf_layout);
    press.x = 0;
    press.y = leaf_layout[0].y;
    leaf.mouse_result = true;
    EXPECT_TRUE(ed.dispatch_mouse(press, &root, leaf_layout, owned, hits));
    EXPECT_EQ(fm.focused(), &leaf);
    scripted_component nonfocus;
    nonfocus.leaf_focusable = false;
    owned = owned_tree(&nonfocus, &nonfocus, leaf_layout);
    press.y = leaf_layout[0].y;
    EXPECT_FALSE(ed.dispatch_mouse(press, &root, leaf_layout, owned, hits));
    EXPECT_EQ(fm.focused(), nullptr);

    fm.set_focus(&leaf);
    mouse_event empty_press;
    empty_press.action = mouse_action::press;
    empty_press.x = 50;
    empty_press.y = 50;
    vector<layout_rect> empty_layout;
    element empty_tree = element::empty();
    EXPECT_FALSE(ed.dispatch_mouse(empty_press, &root, empty_layout, empty_tree, hits));
    EXPECT_EQ(fm.focused(), nullptr);

    int clicks = 0;
    element click_tree = element::button("go", [&] { ++clicks; });
    auto click_layout = compute_layout(click_tree, 20, 5);
    mouse_event click;
    click.action = mouse_action::press;
    click.x = 1;
    click.y = 0;
    EXPECT_TRUE(ed.dispatch_mouse(click, &root, click_layout, click_tree, hits));
    EXPECT_EQ(clicks, 1);
}
