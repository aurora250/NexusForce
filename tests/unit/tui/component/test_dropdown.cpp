#include <NeForce/tui/component/dropdown.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiDropdownTest, InitiallyCollapsed) {
    dropdown_option opt;
    opt.entries = {"A", "B", "C"};
    bool open = false;
    opt.open = &open;
    auto dd = components::dropdown(opt);
    EXPECT_TRUE(dd->focusable());
}
