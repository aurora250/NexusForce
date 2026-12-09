#include <NeForce/tui/component/scroll_view.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiScrollViewTest, RendersContentElement) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    scroll_view_option opt;
    opt.content = [] { return element::text("scrolled"); };

    component_base* comp = owner.adopt(scroll_view(opt));

    const element el = comp->render();
    EXPECT_EQ(el.kind(), element::kind::scroll_view);
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "scrolled");
}

TEST(TuiScrollViewTest, IsNotFocusable) {
    scroll_view_option opt;
    opt.content = [] { return element::text("x"); };

    EXPECT_FALSE(scroll_view(opt)->focusable());
}

TEST(TuiScrollViewTest, SharesExternalScrollState) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& scroll_y = owner.make_state<int>(3);

    scroll_view_option opt;
    opt.content = [] { return element::text("x"); };
    opt.external_scroll_y = &scroll_y;

    component_base* comp = owner.adopt(scroll_view(opt));

    EXPECT_EQ(comp->render().scroll_y(), 3);
    scroll_y = 7;
    EXPECT_EQ(comp->render().scroll_y(), 7);
}
