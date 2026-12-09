#include <NeForce/tui/component/approve_prompt.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include "../tui_snapshot.hpp"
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


TEST(TuiApprovePromptTest, DefaultHighlightIsApproveAndEnterConfirms) {
    approve_prompt_option opt;
    opt.title = "Run command?";
    opt.message = "rm -rf build";

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_EQ(prompt->highlighted(), 0);
    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::right)));
    EXPECT_EQ(prompt->highlighted(), 1);
    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(prompt->result(), approve_result::rejected);
}

TEST(TuiApprovePromptTest, DigitKeysDecideDirectly) {
    approve_prompt_option opt;
    opt.always_label = "Always";

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_TRUE(prompt->on_key(make_char(U'3')));
    EXPECT_EQ(prompt->result(), approve_result::approved_always);

    EXPECT_TRUE(prompt->on_key(make_char(U'1')));
    EXPECT_EQ(prompt->result(), approve_result::approved);
}

TEST(TuiApprovePromptTest, EscapeRejectsAndResultStateUpdates) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);
    auto& result = holder.make_state<approve_result>(approve_result::pending);

    approve_prompt_option opt;
    opt.result = &result;

    auto view = make_unique<approve_prompt_view>(opt);
    approve_prompt_view* prompt = view.get();

    EXPECT_TRUE(prompt->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(result.value(), approve_result::rejected);
}

TEST(TuiApprovePromptTest, RendersPanelWithChoices) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    approve_prompt_option opt;
    opt.title = "Deploy?";
    opt.message = "production";
    opt.width = 24;

    holder.add_child(make_unique<approve_prompt_view>(opt));

    headless app(&holder, 24, 8);
    app.render();

    const string plain = app.plaintext();
    EXPECT_TRUE(plain.view().find("Deploy?"_sv) != string_view::npos);
    EXPECT_TRUE(plain.view().find("Allow"_sv) != string_view::npos);
    EXPECT_TRUE(plain.view().find("Deny"_sv) != string_view::npos);
}

TEST(TuiApprovePromptSnapshotTest, RendersDialogChoices) {
    component_host holder;

    approve_prompt_option opt;
    opt.title = "Run tool: bash";
    opt.message = "This command writes to disk.";
    opt.always_label = "Always";
    opt.width = 36;

    holder.add_child(make_unique<approve_prompt_view>(opt));

    headless app(&holder, 36, 8);
    app.render();
    NEFORCE_EXPECT_SNAPSHOT("approve_prompt", app.plaintext());
}
