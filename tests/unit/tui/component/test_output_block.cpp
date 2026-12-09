#include <NeForce/tui/component/output_block.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    key_event make_key(const key_event::type type, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = type;
        e.mods = mods;
        return e;
    }
} // namespace


TEST(TuiOutputBlockTest, TogglesBetweenCollapsedAndExpanded) {
    output_block_option opt;
    opt.header = element::text("head");
    opt.body = element::text("body1\nbody2");
    opt.collapsed = true;
    opt.hidden_lines = 2;

    output_block block(opt);
    block.setup();
    EXPECT_TRUE(block.collapsed());

    const element collapsed = block.render();
    EXPECT_EQ(collapsed.kind(), element::kind::band);

    EXPECT_TRUE(block.on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(block.collapsed());

    const element expanded = block.render();
    EXPECT_EQ(expanded.kind(), element::kind::band);

    EXPECT_TRUE(block.on_key(make_key(key_event::type::left)));
    EXPECT_TRUE(block.collapsed());
}

TEST(TuiOutputBlockTest, HiddenLineCountFormatsHint) {
    output_block_option opt;
    opt.header = element::text("head");
    opt.body = element::text("body");
    opt.collapsed = true;
    opt.hidden_lines = 42;
    opt.collapsed_format = "%d lines";

    output_block block(opt);
    block.setup();
    const element tree = block.render();

    ASSERT_FALSE(tree.children().empty());
    const element& inner = tree.children()[0];
    ASSERT_EQ(inner.kind(), element::kind::vbox);
    ASSERT_GE(inner.children().size(), 2U);
    const element& hint_row = inner.children()[1];
    EXPECT_EQ(hint_row.kind(), element::kind::rich_text);
    EXPECT_TRUE(hint_row.spans()[0].content.view().find("42"_sv) != string_view::npos);
}

TEST(TuiOutputBlockTest, ClickInsideToggles) {
    output_block_option opt;
    opt.header = element::text("head");
    opt.body = element::text("body");
    opt.collapsed = true;

    output_block block(opt);
    block.setup();
    ignore = block.render();

    mouse_event press;
    press.action = mouse_action::press;
    press.x = 1;
    press.y = 0;
    EXPECT_TRUE(block.on_mouse(press));
    EXPECT_FALSE(block.collapsed());
}
