#include <NeForce/tui/component/text_area.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct host_root : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            elements parts;
            for (size_t i = 0; i < child_count(); ++i) {
                parts.push_back(child_at(i)->render());
            }
            return element::vbox(move(parts));
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };

    key_event make_key(const key_event::type type, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = type;
        e.mods = mods;
        return e;
    }

    key_event make_char(const char32_t ch, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint{ch};
        e.mods = mods;
        return e;
    }
} // namespace


TEST(TuiTextAreaTest, TypingInsertsAndEnterAddsNewline) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string());
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    EXPECT_TRUE(area->on_key(make_char(U'a')));
    EXPECT_TRUE(area->on_key(make_char(U'b')));
    EXPECT_TRUE(area->on_key(make_key(key_event::type::enter)));
    EXPECT_TRUE(area->on_key(make_char(U'c')));
    EXPECT_EQ(text.value(), "ab\nc");
    EXPECT_EQ(area->cursor(), 4U);
}

TEST(TuiTextAreaTest, BackspaceAndDeleteEditAroundCursor) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("abc"));
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->set_cursor(3);
    EXPECT_TRUE(area->on_key(make_key(key_event::type::backspace)));
    EXPECT_EQ(text.value(), "ab");

    area->set_cursor(0);
    EXPECT_TRUE(area->on_key(make_key(key_event::type::delete_)));
    EXPECT_EQ(text.value(), "b");
}

TEST(TuiTextAreaTest, ShiftSelectionIsReplacedByTyping) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("hello"));
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->set_cursor(5);
    EXPECT_TRUE(area->on_key(make_key(key_event::type::left, key_modifier::shift)));
    EXPECT_TRUE(area->on_key(make_key(key_event::type::left, key_modifier::shift)));
    EXPECT_TRUE(area->has_selection());
    EXPECT_EQ(area->selection_begin(), 3U);
    EXPECT_EQ(area->selection_end(), 5U);

    EXPECT_TRUE(area->on_key(make_char(U'p')));
    EXPECT_EQ(text.value(), "help");
}

TEST(TuiTextAreaTest, SelectAllThenTypeReplacesDocument) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("one\ntwo"));
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->select_all();
    EXPECT_EQ(area->selection_begin(), 0U);
    EXPECT_EQ(area->selection_end(), 7U);

    EXPECT_TRUE(area->on_key(make_char(U'x')));
    EXPECT_EQ(text.value(), "x");
}

TEST(TuiTextAreaTest, UndoAndRedoRestoreSnapshots) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string());
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->on_key(make_char(U'a'));
    area->on_key(make_char(U'b'));
    EXPECT_EQ(text.value(), "ab");

    EXPECT_TRUE(area->undo());
    EXPECT_EQ(text.value(), "a");

    EXPECT_TRUE(area->redo());
    EXPECT_EQ(text.value(), "ab");
}

TEST(TuiTextAreaTest, HistoryNavigationWithCtrlPAndCtrlN) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string());
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->set_text(string("first"));
    area->submit();
    EXPECT_EQ(area->history_size(), 1U);

    area->set_text(string("second"));
    area->submit();
    EXPECT_EQ(area->history_size(), 2U);

    EXPECT_TRUE(area->on_key(make_char(U'p', key_modifier::ctrl)));
    EXPECT_EQ(text.value(), "second");
    EXPECT_TRUE(area->on_key(make_char(U'p', key_modifier::ctrl)));
    EXPECT_EQ(text.value(), "first");
}

TEST(TuiTextAreaTest, SubmitOnEnterInvokesCallback) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("hi"));
    int submitted = 0;
    text_area_option opt;
    opt.text = &text;
    opt.submit_on_enter = true;
    opt.on_submit = [&submitted] { ++submitted; };

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    EXPECT_TRUE(area->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(submitted, 1);
    EXPECT_EQ(text.value(), "hi");
}

TEST(TuiTextAreaTest, ClipboardAnswerFromTerminalIsPasted) {
    host_root holder;
    auto& text = holder.make_state<string>(string("ab"));

    text_area_option opt;
    opt.text = &text;
    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    headless app(&holder, 20, 4);
    app.render();
    app.feed("\t");
    ASSERT_TRUE(area->has_focus());
    area->set_cursor(2);

    app.feed("\033]52;c;cGFzdGVk\a");
    EXPECT_EQ(text.value(), "abpasted");
}

TEST(TuiTextAreaTest, CtrlVRequestsTheClipboardInsteadOfInsertingV) {
    host_root holder;
    auto& text = holder.make_state<string>(string());

    text_area_option opt;
    opt.text = &text;
    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    headless app(&holder, 20, 4);
    app.render();
    area->set_has_focus(true);

    key_event ctrl_v;
    ctrl_v.key = key_event::type::printable;
    ctrl_v.cp = codepoint{static_cast<char32_t>('v')};
    ctrl_v.mods = key_modifier::ctrl;
    EXPECT_TRUE(area->on_key(ctrl_v));
    EXPECT_TRUE(text.value().empty());
}

TEST(TuiTextAreaTest, PasteInsertsWholeText) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("ab"));
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);
    area->set_cursor(2);

    paste_event pe;
    pe.text = "X\nY";
    EXPECT_TRUE(area->on_paste(pe));
    EXPECT_EQ(text.value(), "abX\nY");
}

TEST(TuiTextAreaTest, CaretMovesByVisualLineOnWrappedText) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("aaa bbb ccc"));
    text_area_option opt;
    opt.text = &text;
    opt.style.width = style::size_hint{style::size_hint::fixed, 7};
    opt.style.height = style::size_hint{style::size_hint::fixed, 2};

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    headless app(&holder, 7, 2);
    app.render();
    area->set_has_focus(true);

    area->set_cursor(0);
    app.tick();
    EXPECT_TRUE(area->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(area->cursor(), 8U);
}

TEST(TuiTextAreaTest, RenderShowsTextAndScrollsToCaret) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("l1\nl2\nl3\nl4\nl5"));
    text_area_option opt;
    opt.text = &text;
    opt.style.height = style::size_hint{style::size_hint::fixed, 2};

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    headless app(&holder, 6, 2);
    app.render();
    area->set_has_focus(true);
    area->set_cursor(text.value().size());
    app.tick();

    EXPECT_EQ(app.plaintext(), "l4\nl5");
}


TEST(TuiTextAreaMouseTest, ClickPositionsCaretAndDragSelects) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("hello world"));
    text_area_option opt;
    opt.text = &text;
    opt.style.width = style::size_hint{style::size_hint::fixed, 20};
    opt.style.height = style::size_hint{style::size_hint::fixed, 3};

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    headless app(&holder, 20, 3);
    app.render();
    app.tick();

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 5;
    press.y = 0;
    EXPECT_TRUE(area->on_mouse(press));
    EXPECT_EQ(area->cursor(), 5U);

    mouse_event drag = press;
    drag.action = mouse_action::move;
    drag.x = 11;
    EXPECT_TRUE(area->on_mouse(drag));
    EXPECT_EQ(area->selection_begin(), 5U);
    EXPECT_EQ(area->selection_end(), 11U);
}

TEST(TuiTextAreaMouseTest, CopySelectionWithoutSelectionFails) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string("abc"));
    text_area_option opt;
    opt.text = &text;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    EXPECT_FALSE(area->copy_selection());

    area->select_all();
    EXPECT_TRUE(area->copy_selection());
}

TEST(TuiPreviewKeyTest, RootSeesKeysBeforeTheFocusedChild) {
    struct preview_root : component<> {
        int previews = 0;
        element render() override { return element::text("root"); }
        bool preview_key(const key_event& e) override {
            ++previews;
            return e.key == key_event::type::printable && e.cp.value() == U'q';
        }
    };

    reactor ctx;
    serial_executor s{ctx};
    preview_root root;
    headless app(&root, 20, 3);
    app.render();

    key_event q;
    q.key = key_event::type::printable;
    q.cp = codepoint{U'q'};
    EXPECT_TRUE(app.pipeline().dispatch_key(q));
    EXPECT_EQ(root.previews, 1);

    key_event other;
    other.key = key_event::type::printable;
    other.cp = codepoint{U'x'};
    app.pipeline().dispatch_key(other);
    EXPECT_EQ(root.previews, 2);
}

TEST(TuiTextAreaTest, WordUndoGroupsConsecutiveTyping) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    auto& text = holder.make_state<string>(string());
    text_area_option opt;
    opt.text = &text;
    opt.word_undo = true;

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));
    area->set_has_focus(true);

    area->on_key(make_char(U'h'));
    area->on_key(make_char(U'e'));
    area->on_key(make_char(U'l'));
    area->on_key(make_char(U'l'));
    area->on_key(make_char(U'o'));
    EXPECT_EQ(text.value(), "hello");

    EXPECT_TRUE(area->undo());
    EXPECT_EQ(text.value(), "");
    EXPECT_TRUE(area->redo());
    EXPECT_EQ(text.value(), "hello");

    area->on_key(make_char(U' '));
    area->on_key(make_char(U'w'));
    EXPECT_EQ(text.value(), "hello w");
    EXPECT_TRUE(area->undo());
    EXPECT_EQ(text.value(), "hello");
}
