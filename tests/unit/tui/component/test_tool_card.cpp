#include <NeForce/tui/component/tool_card.hpp>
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
} // namespace


TEST(TuiToolCardTest, StatusChangesIconAndStyle) {
    tool_card_option opt;
    opt.title = "bash";
    opt.summary = "ls -la";
    opt.status = tool_status::running;

    tool_card card(opt);
    card.setup();
    EXPECT_TRUE(card.running());

    const element running = card.render();
    EXPECT_EQ(running.kind(), element::kind::band);

    card.set_status(tool_status::success, 1200);
    EXPECT_FALSE(card.running());
    const element success = card.render();
    EXPECT_EQ(success.kind(), element::kind::band);
}

TEST(TuiToolCardTest, AnimationAccumulatesElapsedTimeWhileRunning) {
    tool_card_option opt;
    opt.title = "bash";

    tool_card card(opt);
    card.setup();
    card.on_animation(500);
    card.on_animation(700);
    EXPECT_TRUE(card.running());

    card.set_status(tool_status::failed);
    card.on_animation(1000);
    EXPECT_FALSE(card.running());
}

TEST(TuiToolCardTest, OutputCollapsesAndExpands) {
    tool_card_option opt;
    opt.title = "bash";
    opt.collapsed = true;

    tool_card card(opt);
    card.setup();
    card.set_output(string("line1\nline2\nline3"));
    ignore = card.render();

    EXPECT_TRUE(card.output().collapsed());
    EXPECT_TRUE(card.on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(card.output().collapsed());
}

TEST(TuiToolCardTest, RepeatedRenderDoesNotScheduleAnotherFrame) {
    host_root holder;
    auto owned = make_unique<tool_card>(tool_card_option{});
    auto* card = owned.get();
    holder.add_child(move(owned));

    headless app(&holder, 30, 6);
    app.render();

    card->set_output(string("out"));
    app.tick();
    const auto first = app.plaintext();
    app.tick();
    app.tick();
    EXPECT_EQ(app.plaintext(), first);
}

TEST(TuiToolCardSnapshotTest, RendersRunningAndFinishedCards) {
    reactor ctx;
    serial_executor s{ctx};

    struct stack : component<> {
        vector<component_base*> cards;

        void adopt(unique_ptr<component_base> child) {
            cards.push_back(child.get());
            add_child(move(child));
        }

        element render() override {
            elements parts;
            for (auto* card: cards) {
                parts.push_back(card->render());
            }
            return element::vbox(move(parts));
        }
    };

    stack host;
    tool_card_option running_opt;
    running_opt.title = "bash";
    running_opt.summary = "pytest -q";
    running_opt.status = tool_status::running;
    host.adopt(make_unique<tool_card>(running_opt));

    tool_card_option done_opt;
    done_opt.title = "edit";
    done_opt.summary = "src/net.hpp";
    done_opt.status = tool_status::success;
    done_opt.elapsed_ms = 2400;
    done_opt.collapsed = false;
    auto done = make_unique<tool_card>(done_opt);
    tool_card* done_card = done.get();
    host.adopt(move(done));

    auto failed = make_unique<tool_card>(tool_card_option{string("bash"), string("make test"), tool_status::failed,
                                                          int64_t{1400}, true, size_t{12}, style{}, style{}, style{}});
    tool_card* failed_card = failed.get();
    host.adopt(move(failed));

    headless app(&host, 48, 14);
    done_card->set_output(string("diff --git a/src/net.hpp\n+auto retry_async(...);"));
    failed_card->set_output(string("line1\nline2\nline3"));
    app.render();
    app.tick();

    NEFORCE_EXPECT_SNAPSHOT("tool_cards", app.plaintext());
}
