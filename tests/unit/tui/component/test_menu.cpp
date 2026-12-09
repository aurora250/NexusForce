#include <NeForce/tui/component/menu.hpp>
#include <gtest/gtest.h>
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
