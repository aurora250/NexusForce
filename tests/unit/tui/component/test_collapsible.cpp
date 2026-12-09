#include <NeForce/tui/component/collapsible.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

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
