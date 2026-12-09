#include <NeForce/tui/component/radiobox.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiRadioboxTest, RendersEntries) {
    radiobox_option opt;
    opt.entries = {"One", "Two", "Three"};
    auto rb = components::radiobox(opt);
    auto el = rb->render();
    EXPECT_EQ(el.children().size(), 3u);
}
