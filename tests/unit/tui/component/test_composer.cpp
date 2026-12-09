#include <NeForce/tui/component/composer.hpp>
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


TEST(TuiComposerTest, RoundedBorderRendersSingleBoxAroundMultilineInput) {
    host_root holder;
    composer_option opt;
    opt.style.border = style::border::rounded;
    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_text(string{"first\nsecond"});
    headless app(&holder, 40, 8);
    app.render();
    const string text = app.plaintext();
    EXPECT_TRUE(text.contains("\xe2\x95\xad"));
    EXPECT_TRUE(text.contains("\xe2\x95\xae"));
    EXPECT_TRUE(text.contains("\xe2\x95\xb0"));
    EXPECT_TRUE(text.contains("first"));
    EXPECT_TRUE(text.contains("second"));
    size_t corners = 0;
    size_t offset = 0;
    while ((offset = text.find("\xe2\x95\xad", offset)) != string::npos) {
        ++corners;
        offset += 3;
    }
    EXPECT_EQ(corners, 1u);
}

TEST(TuiComposerTest, EnterSubmitsAndClearsInput) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    string submitted;
    composer_option opt;
    opt.on_submit = [&submitted](const string& text) { submitted = text; };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_text(string("hello"));
    box->editor().set_has_focus(true);

    EXPECT_TRUE(box->on_key(make_key(key_event::type::enter)));
    EXPECT_EQ(submitted, "hello");
    EXPECT_EQ(box->text(), "");
}

TEST(TuiComposerTest, SubmitOnEnterCanBeDisabledAtRuntime) {
    composer_option opt;
    string submitted;
    opt.on_submit = [&submitted](const string& text) { submitted = text; };
    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    box->setup();
    box->editor().set_text(string("draft"));
    box->editor().set_has_focus(true);
    box->set_submit_on_enter(false);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::enter)));
    EXPECT_TRUE(submitted.empty());
    key_event submit = make_key(key_event::type::enter);
    submit.mods = key_modifier::ctrl;
    EXPECT_TRUE(box->on_key(submit));
    EXPECT_EQ(submitted, string{"draft\n"});
}

TEST(TuiComposerTest, HistoryLimitCanBeChangedAtRuntime) {
    composer_option opt;
    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    box->setup();
    box->editor().set_text(string("one"));
    box->submit();
    box->editor().set_text(string("two"));
    box->submit();
    box->editor().set_text(string("three"));
    box->submit();
    EXPECT_EQ(box->history_size(), 3U);
    box->set_history_limit(2);
    EXPECT_EQ(box->history_size(), 2U);
    box->set_history_limit(0);
    EXPECT_EQ(box->history_size(), 0U);
}

TEST(TuiComposerTest, ShiftEnterInsertsNewline) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    int submits = 0;
    composer_option opt;
    opt.on_submit = [&submits](const string&) { ++submits; };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_has_focus(true);

    EXPECT_TRUE(box->on_key(make_char(U'a')));
    EXPECT_TRUE(box->on_key(make_key(key_event::type::enter, key_modifier::shift)));
    EXPECT_TRUE(box->on_key(make_char(U'b')));
    EXPECT_EQ(submits, 0);
    EXPECT_EQ(box->text(), "a\nb");
}

TEST(TuiComposerTest, SlashTriggerOpensAndAcceptsCompletion) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    composer_option opt;
    opt.complete = [](const completion_request& request, vector<completion_item>& items) {
        for (const auto* name: {"/help", "/clear", "/compact"}) {
            const string text(name);
            if (request.query.empty() || text.view().find(request.query.view()) != string_view::npos) {
                completion_item item;
                item.label = text;
                items.push_back(move(item));
            }
        }
    };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_has_focus(true);

    EXPECT_TRUE(box->on_key(make_char(U'/')));
    EXPECT_TRUE(box->completion_open());

    EXPECT_TRUE(box->on_key(make_char(U'c')));
    EXPECT_TRUE(box->on_key(make_char(U'l')));
    EXPECT_TRUE(box->completion_open());

    EXPECT_TRUE(box->on_key(make_key(key_event::type::tab)));
    EXPECT_FALSE(box->completion_open());
    EXPECT_EQ(box->text(), "/clear");
}

TEST(TuiComposerTest, EscapeClosesPopupBeforeBubbling) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    composer_option opt;
    opt.complete = [](const completion_request&, vector<completion_item>& items) {
        completion_item item;
        item.label = "/help";
        items.push_back(move(item));
    };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_has_focus(true);

    box->on_key(make_char(U'/'));
    ASSERT_TRUE(box->completion_open());

    EXPECT_TRUE(box->on_key(make_key(key_event::type::escape)));
    EXPECT_FALSE(box->completion_open());

    EXPECT_FALSE(box->on_key(make_key(key_event::type::escape)));
}

TEST(TuiComposerTest, RunningPhaseEscInterrupts) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    int interrupts = 0;
    composer_option opt;
    opt.on_interrupt = [&interrupts] { ++interrupts; };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();

    box->set_phase(composer_phase::running);
    EXPECT_TRUE(box->on_key(make_key(key_event::type::escape)));
    EXPECT_EQ(interrupts, 1);
}

TEST(TuiComposerTest, NonTriggerCharacterKeepsPopupClosed) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    composer_option opt;
    opt.complete = [](const completion_request&, vector<completion_item>& items) {
        completion_item item;
        item.label = "x";
        items.push_back(move(item));
    };

    auto owned = make_unique<composer>(opt);
    composer* box = owned.get();
    holder.add_child(move(owned));
    box->setup();
    box->editor().set_has_focus(true);

    box->on_key(make_char(U'a'));
    EXPECT_FALSE(box->completion_open());
}


TEST(TuiComposerTest, SubmitRecordsHistoryAndArrowKeysBrowseIt) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    vector<string> submitted;
    composer_option opt;
    opt.on_submit = [&submitted](const string& text) { submitted.push_back(text); };

    auto view = make_unique<composer>(opt);
    composer* comp = view.get();
    holder.add_child(move(view));
    comp->take_focus();

    comp->on_key(make_char(U'l'));
    comp->on_key(make_char(U's'));
    comp->on_key(make_key(key_event::type::enter));

    comp->on_key(make_char(U'p'));
    comp->on_key(make_char(U'w'));
    comp->on_key(make_char(U'd'));
    comp->on_key(make_key(key_event::type::enter));

    ASSERT_EQ(2u, submitted.size());
    EXPECT_EQ(string("ls"), submitted[0]);
    EXPECT_EQ(string("pwd"), submitted[1]);
    EXPECT_EQ(2u, comp->history_size());
    EXPECT_EQ(string(""), string(comp->text()));

    EXPECT_TRUE(comp->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(string("pwd"), string(comp->text()));
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::up)));
    EXPECT_EQ(string("ls"), string(comp->text()));
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down)));
    EXPECT_EQ(string("pwd"), string(comp->text()));
    EXPECT_TRUE(comp->on_key(make_key(key_event::type::down)));
    EXPECT_TRUE(comp->text().empty());
}

TEST(TuiComposerTest, DownWithoutHistoryDoesNotEraseTheDraft) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    composer_option opt;
    auto view = make_unique<composer>(opt);
    composer* comp = view.get();
    holder.add_child(move(view));
    comp->take_focus();

    comp->on_key(make_char(U'a'));
    comp->on_key(make_char(U'b'));

    comp->on_key(make_key(key_event::type::down));
    EXPECT_EQ(string("ab"), string(comp->text()));
}

TEST(TuiComposerTest, MultiLineDraftKeepsArrowKeysForTheCaret) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    vector<string> submitted;
    composer_option opt;
    opt.on_submit = [&submitted](const string& text) { submitted.push_back(text); };

    auto view = make_unique<composer>(opt);
    composer* comp = view.get();
    holder.add_child(move(view));
    comp->take_focus();

    comp->on_key(make_char(U'x'));
    comp->on_key(make_key(key_event::type::enter, key_modifier::shift));
    comp->on_key(make_char(U'y'));
    ASSERT_EQ(string("x\ny"), string(comp->text()));
    comp->on_key(make_key(key_event::type::enter));
    ASSERT_EQ(1u, submitted.size());
    EXPECT_EQ(string("x\ny"), submitted[0]);
    EXPECT_EQ(1u, comp->history_size());

    comp->on_key(make_char(U'p'));
    comp->on_key(make_key(key_event::type::enter, key_modifier::shift));
    comp->on_key(make_char(U'q'));

    comp->on_key(make_key(key_event::type::up));
    EXPECT_EQ(string("p\nq"), string(comp->text()));
}

TEST(TuiComposerTest, HistoryLimitZeroDisablesRecording) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    composer_option opt;
    opt.history_limit = 0;
    auto view = make_unique<composer>(opt);
    composer* comp = view.get();
    holder.add_child(move(view));
    comp->take_focus();

    comp->on_key(make_char(U'a'));
    comp->on_key(make_key(key_event::type::enter));

    EXPECT_EQ(0u, comp->history_size());
}

TEST(TuiComposerSnapshotTest, ShowsCompletionPopupAndHintLine) {
    reactor ctx;
    serial_executor s{ctx};

    component_host host;
    composer_option opt;
    opt.complete = [](const completion_request& request, vector<completion_item>& items) {
        struct entry {
            const char* name;
            const char* detail;
        };
        static const entry entries[] = {{"/help", "show commands"},
                                        {"/clear", "clear transcript"},
                                        {"/compact", "compact context"},
                                        {"/model", "switch model"}};
        for (const auto& item: entries) {
            const string label(item.name);
            if (request.query.empty() || label.view().find(request.query.view()) != string_view::npos) {
                completion_item entry_item;
                entry_item.label = label;
                entry_item.detail = string(item.detail);
                items.push_back(move(entry_item));
            }
        }
    };

    auto owned = make_unique<composer>(opt);
    host.add_child(move(owned));

    headless app(&host, 40, 9);
    app.render();
    app.feed("\t");
    app.tick();
    app.feed("/c");
    app.tick();

    NEFORCE_EXPECT_SNAPSHOT("composer_completions", app.plaintext());
}
