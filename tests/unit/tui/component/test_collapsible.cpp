#include <NeForce/tui/component/collapsible.hpp>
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
} // namespace


TEST(TuiCollapsibleTest, RendersHeaderAndChildWhenExpanded) {
    bool show = true;
    auto child = make_unique<leaf_component>();
    auto comp = collapsible("section", move(child), &show);

    const element el = comp->render();
    ASSERT_EQ(el.kind(), element::kind::vbox);
    ASSERT_EQ(el.children().size(), 2U);
    EXPECT_EQ(el.children()[0].text(), "v section");
    EXPECT_EQ(el.children()[1].text(), "leaf");
}

TEST(TuiCollapsibleTest, HidesChildWhenCollapsed) {
    bool show = false;
    auto comp = collapsible("section", make_unique<leaf_component>(), &show);

    const element el = comp->render();
    ASSERT_EQ(el.children().size(), 1U);
    EXPECT_EQ(el.children()[0].text(), "> section");
}

TEST(TuiCollapsibleTest, TogglesOnEnter) {
    bool show = true;
    auto comp = collapsible("section", make_unique<leaf_component>(), &show);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(show);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::enter)));
    EXPECT_TRUE(show);
}

TEST(TuiCollapsibleTest, TogglesOnSpace) {
    bool show = true;
    auto comp = collapsible("section", make_unique<leaf_component>(), &show);

    EXPECT_TRUE(comp->on_key(make_printable(' ')));
    EXPECT_FALSE(show);
}

TEST(TuiCollapsibleTest, IgnoresOtherPrintableKeys) {
    bool show = true;
    auto comp = collapsible("section", make_unique<leaf_component>(), &show);

    EXPECT_FALSE(comp->on_key(make_printable('x')));
    EXPECT_TRUE(show);
}

TEST(TuiCollapsibleTest, DelegatesKeysToChildWhenExpanded) {
    bool show = true;
    auto* raw = new leaf_component();
    raw->consume_keys = true;
    auto comp = collapsible("section", unique_ptr<component_base>(raw), &show);

    EXPECT_TRUE(comp->on_key(make_printable('x')));
    EXPECT_EQ(raw->key_calls, 1);
}

TEST(TuiCollapsibleTest, DoesNotDelegateKeysWhenCollapsed) {
    bool show = false;
    auto* raw = new leaf_component();
    auto comp = collapsible("section", unique_ptr<component_base>(raw), &show);

    EXPECT_FALSE(comp->on_key(make_printable('x')));
    EXPECT_EQ(raw->key_calls, 0);
}

TEST(TuiCollapsibleTest, UsesInternalStateWithoutSharedFlag) {
    auto comp = collapsible("section", make_unique<leaf_component>(), nullptr);

    EXPECT_EQ(comp->render().children().size(), 2U);
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(comp->render().children().size(), 1U);
}

TEST(TuiCollapsibleTest, IsFocusable) {
    EXPECT_TRUE(collapsible("section", make_unique<leaf_component>(), nullptr)->focusable());
}
