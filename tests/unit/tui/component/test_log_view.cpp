#include <NeForce/tui/component/log_view.hpp>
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


TEST(TuiLogViewTest, AppendsMessagesAndReportsCount) {
    log_view log;
    log.setup();

    const uint64_t first = log.append(log_role::user, "hello");
    const uint64_t second = log.append(log_role::assistant, "hi there");

    EXPECT_EQ(log.message_count(), 2U);
    EXPECT_NE(first, second);
}

TEST(TuiLogViewTest, StreamingChunksAreCoalescedUntilCommit) {
    log_view log;
    log.setup();

    const uint64_t id = log.append(log_role::assistant, "a");
    log.append_chunk(id, "b");
    log.append_chunk(id, "c");

    // Nothing is visible to the renderer before commit, but the message list is intact.
    EXPECT_EQ(log.message_count(), 1U);

    log.commit();
    log.finish(id);

    const element tree = log.render();
    EXPECT_EQ(tree.kind(), element::kind::vbox);
}

TEST(TuiLogViewTest, AutoFollowKeepsNewMessagesVisible) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    log_view_option opt;
    opt.gap = 0;
    auto owned = make_unique<log_view>(opt);
    log_view* log = owned.get();
    holder.add_child(move(owned));

    headless app(&holder, 20, 3);
    app.render();

    for (int i = 0; i < 6; ++i) {
        const uint64_t id = log->append(log_role::user, "line" + to_string(static_cast<int64_t>(i)));
        log->finish(id);
    }
    // Variable heights need a measurement pass before the scroll metrics settle.
    app.tick();
    app.tick();
    app.tick();

    // Only items that became visible are measured, which is the point of the
    // virtual list; the tail therefore converges first.
    EXPECT_GE(log->list().measured_count(), 1U);
    EXPECT_TRUE(log->at_bottom());
    EXPECT_EQ(log->pending_messages(), 0U);
    EXPECT_TRUE(app.plaintext().view().find("line5"_sv) != string_view::npos);
}

TEST(TuiLogViewTest, ScrolledUpCountsPendingMessages) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    log_view_option opt;
    opt.gap = 0;
    auto owned = make_unique<log_view>(opt);
    log_view* log = owned.get();
    holder.add_child(move(owned));

    headless app(&holder, 20, 3);
    app.render();

    for (int i = 0; i < 5; ++i) {
        const uint64_t id = log->append(log_role::user, "line" + to_string(static_cast<int64_t>(i)));
        log->finish(id);
    }
    app.tick();
    app.tick();
    ASSERT_TRUE(log->at_bottom());

    log->list().scroll_to(0);
    app.tick();
    EXPECT_FALSE(log->at_bottom());

    const uint64_t id = log->append(log_role::assistant, "new");
    log->finish(id);
    app.tick();
    EXPECT_EQ(log->pending_messages(), 1U);

    log->scroll_to_bottom();
    app.tick();
    EXPECT_EQ(log->pending_messages(), 0U);
}

TEST(TuiLogViewTest, FinishedMessagesUseRenderCache) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    log_view_option opt;
    opt.gap = 0;
    auto owned = make_unique<log_view>(opt);
    log_view* log = owned.get();
    holder.add_child(move(owned));

    headless app(&holder, 24, 6);
    app.render();

    const uint64_t id = log->append(log_role::assistant, "**bold** text");
    log->finish(id);
    app.tick();
    app.tick();

    const size_t misses_before = log->cache().miss_count();
    app.render();
    app.render();

    EXPECT_GT(log->cache().miss_count(), 0U);
    EXPECT_EQ(log->cache().miss_count(), misses_before);
    EXPECT_GT(log->cache().hit_count(), 0U);
}

TEST(TuiLogViewTest, ClearDropsEverything) {
    log_view log;
    log.setup();
    log.append(log_role::user, "a");
    log.clear();

    EXPECT_EQ(log.message_count(), 0U);
    EXPECT_EQ(log.pending_messages(), 0U);
}


TEST(TuiLogViewMouseTest, ClickSelectsMessageUnderCursor) {
    reactor ctx;
    serial_executor s{ctx};
    host_root holder;
    holder.bind(s, ctx);

    log_view_option opt;
    opt.gap = 0;
    auto owned = make_unique<log_view>(opt);
    log_view* log = owned.get();
    holder.add_child(move(owned));

    headless app(&holder, 24, 8);
    app.render();

    uint64_t clicked = 0;
    const uint64_t first = log->append(log_role::user, "first");
    log->finish(first);
    const uint64_t second = log->append(log_role::assistant, "second");
    log->finish(second);
    app.tick();
    app.tick();
    app.tick();

    mouse_event press;
    press.action = mouse_action::press;
    press.button = mouse_button::left;
    press.x = 1;
    press.y = 0;
    EXPECT_TRUE(log->on_mouse(press));
    clicked = log->selected_message();
    EXPECT_TRUE(clicked == first || clicked == second);
    EXPECT_TRUE(log->copy_selected());
}

TEST(TuiLogViewMouseTest, CopyMessageWritesClipboardPath) {
    log_view log;
    log.setup();

    const uint64_t id = log.append(log_role::assistant, "copy me");
    log.finish(id);
    EXPECT_TRUE(log.copy_message(id));
    EXPECT_FALSE(log.copy_message(id + 99));
}

TEST(TuiChatSnapshotTest, RendersTranscriptWithToolCardAndPendingHint) {
    reactor ctx;
    serial_executor s{ctx};

    component_host host;
    log_view_option opt;
    opt.gap = 1;
    auto owned = make_unique<log_view>(opt);
    log_view* log = owned.get();
    host.add_child(move(owned));

    headless app(&host, 52, 16);
    app.render();

    const uint64_t first = log->append(log_role::user, "Add a **retry** helper to `net.hpp`");
    log->finish(first);

    const uint64_t second = log->append(log_role::assistant, "I will add `retry_async` with exponential backoff.\n\n"
                                                             "- jitter\n- cap at 30s\n\n```cpp\n"
                                                             "auto retry_async(task fn, int attempts = 3);\n```");
    log->finish(second);

    const uint64_t third = log->append(log_role::tool, "bash  \xe2\x80\xa2 exited 0\nCompiling...\n"
                                                       "2 warnings\nBuild finished in 3.4s");
    log->finish(third);
    app.tick();
    app.tick();
    app.tick();

    NEFORCE_EXPECT_SNAPSHOT("chat_transcript", app.plaintext());
}
