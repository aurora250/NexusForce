#include <NeForce/tui/component/text_input.hpp>
#include <NeForce/tui/dom/layout.hpp>
#include <NeForce/tui/renderer.hpp>
#include <NeForce/tui/screen.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

TEST(TuiTextInputTest, RendersConfiguredText) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("hello");

    text_input_option opt;
    opt.text = &text;
    component_base* comp = owner.adopt(text_input(opt));

    const element el = comp->render();
    EXPECT_EQ(el.kind(), element::kind::text_input);
}

TEST(TuiTextInputTest, IsFocusable) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("");
    text_input_option opt;
    opt.text = &text;

    EXPECT_TRUE(text_input(opt)->focusable());
}

TEST(TuiTextInputTest, IgnoresKeysWithoutFocus) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("ab");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));

    EXPECT_FALSE(comp->on_key(make_key(key_event::type::backspace)));
    EXPECT_EQ(text.value(), "ab");
}

TEST(TuiTextInputTest, InsertsPrintableCharacterAtCursor) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("ab");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->take_focus();

    EXPECT_TRUE(comp->on_key(make_printable('c')));
    EXPECT_EQ(text.value(), "abc");
}

TEST(TuiTextInputTest, BackspaceDeletesPreviousCharacter) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->take_focus();

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::backspace)));
    EXPECT_EQ(text.value(), "ab");
}

TEST(TuiTextInputTest, BackspaceOnEmptyTextIsNotConsumed) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->take_focus();

    EXPECT_FALSE(comp->on_key(make_key(key_event::type::backspace)));
}

TEST(TuiTextInputTest, DeleteRemovesCharacterAtCursor) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->on_key(make_key(key_event::type::home));

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::delete_)));
    EXPECT_EQ(text.value(), "bc");
}

TEST(TuiTextInputTest, HomeAndEndMoveInsertionPoint) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->take_focus();

    comp->on_key(make_key(key_event::type::home));
    comp->on_key(make_printable('X'));
    EXPECT_EQ(text.value(), "Xabc");

    comp->on_key(make_key(key_event::type::end));
    comp->on_key(make_printable('Y'));
    EXPECT_EQ(text.value(), "XabcY");
}

TEST(TuiTextInputTest, LeftAndRightMoveCursor) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);
    comp->take_focus();

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::left)));
    comp->on_key(make_printable('Z'));
    EXPECT_EQ(text.value(), "abZc");

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::left)));
    comp->on_key(make_printable('Y'));
    EXPECT_EQ(text.value(), "abYZc");

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::right)));
    comp->on_key(make_printable('W'));
    EXPECT_EQ(text.value(), "abYZWc");
}

TEST(TuiTextInputTest, EnterInvokesCallback) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    int entered = 0;
    text_input_option opt;
    opt.text = &text;
    opt.on_enter = [&entered] { ++entered; };

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(entered, 1);
}

TEST(TuiTextInputTest, CursorBlinkTogglesAfterAccumulatedDelay) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);

    const element before = comp->render();
    comp->on_animation(600);
    const element after = comp->render();

    EXPECT_NE(before.cursor_visible(), after.cursor_visible());
}

TEST(TuiTextInputTest, UnrelatedKeysAreNotConsumed) {
    reactor ctx;
    serial_executor s{ctx};
    leaf_component owner;
    owner.bind(s, ctx);
    auto& text = owner.make_state<string>("abc");
    text_input_option opt;
    opt.text = &text;

    component_base* comp = owner.adopt(text_input(opt));
    comp->set_has_focus(true);

    EXPECT_FALSE(comp->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(text.value(), "abc");
}

TEST(TuiTextInputPasteTest, PasteInsertsWholeTextAtCursor) {
    reactor ctx;
    serial_executor s{ctx};

    struct owner : component<> {
        element render() override { return element::empty(); }
        void bind(serial_executor& st, reactor& c) {
            strand_ = &st;
            ctx_ = &c;
        }
        state<string>& make_state(string initial) { return this->create_state<string>(_NEFORCE move(initial)); }
    };

    owner root;
    root.bind(s, ctx);
    auto& text = root.make_state(string("abc"));

    text_input_option opt;
    opt.text = &text;
    auto child = text_input(opt);
    component_base* leaf = child.get();
    root.add_child(move(child));
    leaf->set_has_focus(true);
    leaf->take_focus();

    paste_event pe;
    pe.text = "XY";
    EXPECT_TRUE(leaf->on_paste(pe));
    EXPECT_EQ(text.value(), "abcXY");
}

TEST(TuiTextInputCursorTest, CaretFollowsWrappedLine) {
    reactor ctx;
    serial_executor s{ctx};

    struct owner : component<> {
        element render() override { return element::empty(); }
        void bind(serial_executor& st, reactor& c) {
            strand_ = &st;
            ctx_ = &c;
        }
        state<string>& make_state(string initial) { return this->create_state<string>(_NEFORCE move(initial)); }
    };

    owner root;
    root.bind(s, ctx);
    auto& text = root.make_state(string("aaa bbb ccc ddd"));

    text_input_option opt;
    opt.text = &text;
    opt.wrap = style::wrap_mode::word;
    opt.style.width = style::size_hint{style::size_hint::fixed, 12};
    opt.style.height = style::size_hint{style::size_hint::fixed, 5};

    auto child = text_input(opt);
    component_base* leaf = child.get();
    root.add_child(move(child));
    leaf->set_has_focus(true);
    leaf->take_focus();

    const element tree = leaf->render();
    const auto layout = compute_layout(tree, 12, 5);
    ASSERT_EQ(layout.size(), 1U);

    screen scr(12, 5);
    tui::renderer r(scr, dark_theme, 12, 5);
    r.render(tree, layout, true);

    EXPECT_EQ(scr.fast_cell_at(8, 2).character, "\xe2\x96\x8c");
}
