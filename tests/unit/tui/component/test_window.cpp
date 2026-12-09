#include <NeForce/tui/component/window.hpp>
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

    key_event make_key(const key_event::type t, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = t;
        e.mods = mods;
        return e;
    }

    key_event make_printable(const char ch) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint(static_cast<uint32_t>(ch));
        return e;
    }

    mouse_event make_mouse(const mouse_action action) {
        mouse_event e;
        e.x = 4;
        e.y = 7;
        e.button = mouse_button::left;
        e.action = action;
        return e;
    }
} // namespace


TEST(TuiWindowTest, RendersTitleBarAndInnerContent) {
    window_options opt;
    opt.title = "panel";
    opt.inner = make_unique<leaf_component>();

    auto comp = window(_NEFORCE move(opt));
    const element el = comp->render();

    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 3U);
    EXPECT_EQ(el.children()[0].text(), "panel");
}

TEST(TuiWindowTest, UsesProvidedGeometry) {
    int left = 4;
    int top = 3;
    int width = 20;
    int height = 6;
    window_options opt;
    opt.title = "panel";
    opt.left = &left;
    opt.top = &top;
    opt.width = &width;
    opt.height = &height;
    opt.inner = make_unique<leaf_component>();

    auto comp = window(_NEFORCE move(opt));
    comp->render();

    EXPECT_EQ(left, 4);
    EXPECT_EQ(top, 3);
    EXPECT_EQ(width, 20);
    EXPECT_EQ(height, 6);
}

TEST(TuiWindowTest, CtrlArrowMovesWindowAndClampsAtOrigin) {
    int left = 1;
    int top = 1;
    window_options opt;
    opt.left = &left;
    opt.top = &top;
    opt.inner = make_unique<leaf_component>();

    auto comp = window(_NEFORCE move(opt));

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::right, key_modifier::ctrl)));
    EXPECT_EQ(left, 2);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down, key_modifier::ctrl)));
    EXPECT_EQ(top, 2);

    comp->on_key(make_key(key_event::type::left, key_modifier::ctrl));
    comp->on_key(make_key(key_event::type::left, key_modifier::ctrl));
    EXPECT_EQ(left, 0);

    comp->on_key(make_key(key_event::type::up, key_modifier::ctrl));
    comp->on_key(make_key(key_event::type::up, key_modifier::ctrl));
    EXPECT_EQ(top, 0);
}

TEST(TuiWindowTest, CtrlShiftArrowResizesWithMinimumSize) {
    int width = 10;
    int height = 10;
    window_options opt;
    opt.width = &width;
    opt.height = &height;
    opt.inner = make_unique<leaf_component>();

    auto comp = window(_NEFORCE move(opt));

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::right, key_modifier::ctrl | key_modifier::shift)));
    EXPECT_EQ(width, 11);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down, key_modifier::ctrl | key_modifier::shift)));
    EXPECT_EQ(height, 11);

    for (int i = 0; i < 20; ++i) {
        comp->on_key(make_key(key_event::type::left, key_modifier::ctrl | key_modifier::shift));
        comp->on_key(make_key(key_event::type::up, key_modifier::ctrl | key_modifier::shift));
    }
    EXPECT_EQ(width, 5);
    EXPECT_EQ(height, 3);
}

TEST(TuiWindowTest, CustomRenderReceivesInnerElementAndTitle) {
    string seen_title;
    bool seen_active = true;
    window_options opt;
    opt.title = "custom";
    opt.inner = make_unique<leaf_component>();
    opt.render = [&seen_title, &seen_active](window_options::render_state state) {
        seen_title = state.title;
        seen_active = state.active;
        return state.inner;
    };

    auto comp = window(_NEFORCE move(opt));
    const element el = comp->render();

    EXPECT_EQ(seen_title, "custom");
    // focused() reports a parentless component as focused, which is how a root
    // window is presented before the reconciler takes over.
    EXPECT_TRUE(seen_active);
    EXPECT_TRUE(comp->focused());
    EXPECT_EQ(el.text(), "leaf");
}

TEST(TuiWindowTest, ForwardsEventsToInnerComponent) {
    auto* raw = new leaf_component();
    window_options opt;
    opt.inner = unique_ptr<component_base>(raw);

    auto comp = window(_NEFORCE move(opt));
    comp->on_key(make_printable('a'));
    comp->on_mouse(make_mouse(mouse_action::press));

    EXPECT_EQ(raw->key_calls, 1);
    EXPECT_EQ(raw->mouse_calls, 1);
}

TEST(TuiWindowTest, IsFocusable) {
    window_options opt;
    EXPECT_TRUE(window(window_options{})->focusable());
}

TEST(TuiWindowTest, RendersWithoutInnerComponent) {
    window_options opt;
    opt.title = "empty";
    opt.render = [](window_options::render_state state) { return state.inner; };

    auto comp = window(_NEFORCE move(opt));
    EXPECT_EQ(comp->render().kind(), element::kind::text);
    EXPECT_FALSE(comp->on_key(make_printable('a')));
    EXPECT_FALSE(comp->on_mouse(make_mouse(mouse_action::press)));
}
