#include <NeForce/tui/component/scroll_view.hpp>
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
} // namespace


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
