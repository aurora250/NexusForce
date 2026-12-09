#include <NeForce/tui/component/text_input.hpp>
#include <NeForce/tui/component/text_area.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "tui_snapshot.hpp"
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

namespace {
    struct fixed_root : component<> {
        element content = element::empty();

        element render() override { return content; }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };

    struct component_host : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            return child_at(0)->render();
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };
} // namespace


TEST(TuiHeadlessTest, RendersComponentTreeToText) {
    fixed_root holder;
    holder.content = element::vbox({element::text("hello"), element::text("world")});

    headless app(&holder, 10, 3);
    app.render();

    EXPECT_EQ(app.plaintext(), "hello\nworld");
    EXPECT_EQ(app.width(), 10);
    EXPECT_EQ(app.height(), 3);
}

TEST(TuiHeadlessTest, FirstFrameClearsAndUsesSynchronizedOutput) {
    fixed_root holder;
    holder.content = element::text("hi");

    headless app(&holder, 4, 2);
    EXPECT_TRUE(app.ansi().view().find("\033[2J"_sv) != string_view::npos);
    EXPECT_TRUE(app.ansi().view().find("\033[?2026h"_sv) != string_view::npos);
    EXPECT_TRUE(app.ansi().view().find("\033[?2026l"_sv) != string_view::npos);
}

TEST(TuiHeadlessTest, SynchronizedOutputCanBeDisabled) {
    fixed_root holder;
    holder.content = element::text("hi");

    headless app(&holder, 4, 2);
    app.pipeline().set_synchronized_output(false);
    holder.content = element::text("bye");
    app.render();

    EXPECT_TRUE(app.ansi().view().find("\033[?2026h"_sv) == string_view::npos);
}

TEST(TuiHeadlessTest, ResizeRepaintsWholeScreen) {
    fixed_root holder;
    holder.content = element::text("hi");

    headless app(&holder, 4, 2);
    app.render();

    app.resize(8, 3);
    app.render();
    EXPECT_TRUE(app.ansi().view().find("\033[2J"_sv) != string_view::npos);
}

TEST(TuiHeadlessTest, InjectedKeysDriveTheComponentTree) {
    reactor ctx;
    serial_executor s{ctx};

    fixed_root holder;
    holder.bind(s, ctx);
    auto& text = holder.make_state<string>(string());

    text_input_option opt;
    opt.text = &text;
    auto child = text_input(opt);
    holder.add_child(move(child));

    headless app(&holder, 12, 3);
    app.render();

    app.feed("\t");
    app.tick();
    app.feed("ab");
    app.tick();

    EXPECT_EQ(text.value(), "ab");
}

TEST(TuiHeadlessTest, PasteIsDeliveredAsOneEvent) {
    reactor ctx;
    serial_executor s{ctx};

    fixed_root holder;
    holder.bind(s, ctx);
    auto& text = holder.make_state<string>(string());

    text_input_option opt;
    opt.text = &text;
    auto child = text_input(opt);
    holder.add_child(move(child));

    headless app(&holder, 12, 3);
    app.render();
    app.feed("\t");
    app.tick();
    app.feed("\033[200~line1\nline2\033[201~");
    app.tick();

    EXPECT_EQ(text.value(), "line1\nline2");
}


TEST(TuiEditorSnapshotTest, RendersMultilineBufferWithSelection) {
    reactor ctx;
    serial_executor s{ctx};
    component_host holder;
    auto& text = holder.make_state<string>(string("first line\nsecond line\nthird line"));

    text_area_option opt;
    opt.text = &text;
    opt.style.width = style::size_hint{style::size_hint::fixed, 20};
    opt.style.height = style::size_hint{style::size_hint::fixed, 3};

    auto view = make_unique<text_area_view>(opt);
    text_area_view* area = view.get();
    holder.add_child(move(view));

    headless app(&holder, 20, 3);
    app.render();
    area->set_has_focus(true);
    area->set_cursor(22);
    area->on_key(key_event{key_event::type::left, codepoint{}, key_modifier::shift});
    app.tick();

    NEFORCE_EXPECT_SNAPSHOT("editor_multiline", app.plaintext());
}
