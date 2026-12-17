#include <NeForce/tui/component/toggle.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiToggleTest, CycleForward) {
    toggle_option opt;
    opt.entries = {"On", "Off"};
    int sel = 0;
    opt.selected = &sel;
    auto tog = components::toggle(opt);

    key_event enter;
    enter.key = key_event::type::enter;
    tog->on_key(enter);
    EXPECT_EQ(sel, 1);
}

TEST(TuiToggleTest, RendersSelectedEntryVerticalAndHorizontal) {
    toggle_option opt;
    opt.entries = {"One", "Two", "Three"};
    int sel = 1;
    opt.selected = &sel;
    auto tog = components::toggle(opt);
    EXPECT_TRUE(tog->focusable());
    auto el = tog->render();
    EXPECT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), " One ");
    EXPECT_EQ(el.children()[1].text(), "[Two]");
    EXPECT_EQ(el.children()[2].text(), " Three ");

    opt.horizontal = true;
    auto h = components::toggle(opt);
    auto hel = h->render();
    EXPECT_EQ(hel.kind(), element::kind::hbox);
    ASSERT_EQ(hel.children().size(), 3U);
    EXPECT_EQ(hel.children()[1].text(), "[Two]");
}

TEST(TuiToggleTest, ForwardKeysCycleWithWrapAndCallback) {
    toggle_option opt;
    opt.entries = {"A", "B"};
    int sel = 1;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto tog = components::toggle(opt);

    for (const key_event& e: {make_key(key_event::type::enter), make_char(U' '), make_key(key_event::type::right),
                              make_key(key_event::type::down)}) {
        const int before = sel;
        EXPECT_TRUE(tog->on_key(e));
        EXPECT_EQ(sel, (before + 1) % 2);
    }
    EXPECT_EQ(changes, 4);
}

TEST(TuiToggleTest, BackwardKeysCycleWithWrapAndCallback) {
    toggle_option opt;
    opt.entries = {"A", "B", "C"};
    int sel = 0;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto tog = components::toggle(opt);

    EXPECT_TRUE(tog->on_key(make_key(key_event::type::left)));
    EXPECT_EQ(sel, 2);
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(sel, 1);
    EXPECT_EQ(changes, 2);
    EXPECT_EQ(tog->render().children()[1].text(), "[B]");
}

TEST(TuiToggleTest, EmptyEntriesConsumeNavigationWithoutChangingState) {
    toggle_option opt;
    int sel = 3;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto tog = components::toggle(opt);
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::enter)));
    EXPECT_TRUE(tog->on_key(make_char(U' ')));
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::right)));
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::down)));
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::left)));
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(sel, 3);
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(tog->render().children().size(), 0U);
}

TEST(TuiToggleTest, UnrelatedKeyIsNotConsumed) {
    toggle_option opt;
    opt.entries = {"A", "B"};
    auto tog = components::toggle(opt);
    EXPECT_FALSE(tog->on_key(make_key(key_event::type::escape)));
    EXPECT_FALSE(tog->on_key(make_char(U'x')));
}

TEST(TuiToggleTest, WithoutExternalSelectedPointerStillRendersAndCycles) {
    toggle_option opt;
    opt.entries = {"A", "B"};
    auto tog = components::toggle(opt);
    EXPECT_TRUE(tog->on_key(make_key(key_event::type::enter)));
    auto el = tog->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), " A ");
    EXPECT_EQ(el.children()[1].text(), "[B]");
}
