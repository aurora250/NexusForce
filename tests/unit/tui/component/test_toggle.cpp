#include <NeForce/tui/component/toggle.hpp>
#include <gtest/gtest.h>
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
