#include <NeForce/tui/component/menu.hpp>
#include <helper/tui.hpp>
#include <gtest/gtest.h>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiMenuTest, RendersAllEntries) {
    menu_option opt;
    opt.entries = {"Alice", "Bob", "Charlie"};
    int sel = 0;
    opt.selected = &sel;
    auto menu = components::menu(opt);
    auto el = menu->render();
    EXPECT_EQ(el.kind(), element::kind::vbox);
    EXPECT_EQ(el.children().size(), 3u);
}

TEST(TuiMenuTest, NavigateDown) {
    menu_option opt;
    opt.entries = {"A", "B"};
    int sel = 0;
    opt.selected = &sel;

    reactor ctx;
    serial_executor s{ctx};
    auto menu = components::menu(opt);

    key_event down;
    down.key = key_event::type::down;
    menu->on_key(down);
    EXPECT_EQ(sel, 1);
}

TEST(TuiMenuTest, NavigateUpWraps) {
    menu_option opt;
    opt.entries = {"A", "B"};
    int sel = 0;
    opt.selected = &sel;

    auto menu = components::menu(opt);

    key_event up;
    up.key = key_event::type::up;
    menu->on_key(up);
    EXPECT_EQ(sel, 1);
}

TEST(TuiMenuTest, EmptyEntriesRejectKeysAndRenderEmptyContainers) {
    menu_option opt;
    auto menu = components::menu(opt);
    EXPECT_TRUE(menu->focusable());
    EXPECT_EQ(menu->render().children().size(), 0U);
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::down)));
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::up)));
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::enter)));
    opt.horizontal = true;
    auto horizontal = components::menu(opt);
    EXPECT_EQ(horizontal->render().kind(), element::kind::hbox);
    EXPECT_FALSE(horizontal->on_key(make_key(key_event::type::left)));
    EXPECT_FALSE(horizontal->on_key(make_key(key_event::type::right)));
}

TEST(TuiMenuTest, HorizontalNavigationUsesLeftAndRight) {
    menu_option opt;
    opt.entries = {"A", "B", "C"};
    opt.horizontal = true;
    int sel = 1;
    opt.selected = &sel;
    int changes = 0;
    opt.on_change = [&] { ++changes; };
    auto menu = components::menu(opt);
    auto el = menu->render();
    EXPECT_EQ(el.kind(), element::kind::hbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(sel, 2);
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(sel, 0);
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::left)));
    EXPECT_EQ(sel, 2);
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::down)));
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::up)));
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(changes, 3);
}

TEST(TuiMenuTest, VerticalNavigationCallbacksAndEnter) {
    menu_option opt;
    opt.entries = {"A", "B"};
    int sel = 0;
    opt.selected = &sel;
    int changes = 0;
    int enters = 0;
    opt.on_change = [&] { ++changes; };
    opt.on_enter = [&] { ++enters; };
    auto menu = components::menu(opt);
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(sel, 1);
    EXPECT_EQ(changes, 1);
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::left)));
    EXPECT_FALSE(menu->on_key(make_key(key_event::type::right)));
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(enters, 1);
    opt.on_enter = nullptr;
    auto no_enter = components::menu(opt);
    EXPECT_FALSE(no_enter->on_key(make_key(key_event::type::enter)));
}

TEST(TuiMenuTest, RendersStylesAndSelectionWithoutExternalPointer) {
    style normal;
    normal.fg = neforce::color::red();
    style focused;
    focused.fg = neforce::color::green();
    menu_option opt;
    opt.entries = {"A", "B"};
    opt.normal_style = normal;
    opt.focused_style = focused;
    auto menu = components::menu(opt);
    auto el = menu->render();
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_TRUE(el.children()[0].style().bold.value_or(false));
    EXPECT_FALSE(el.children()[1].style().bold.value_or(false));
    EXPECT_EQ(el.children()[0].style().fg.value(), neforce::color::green());
    EXPECT_EQ(el.children()[1].style().fg.value(), neforce::color::red());
    EXPECT_TRUE(menu->on_key(make_key(key_event::type::down)));
    auto el2 = menu->render();
    EXPECT_FALSE(el2.children()[0].style().bold.value_or(false));
    EXPECT_TRUE(el2.children()[1].style().bold.value_or(false));
}
