#include <NeForce/tui/component/tool_runner.hpp>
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

    string shell_long_running_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "ping -n 6 127.0.0.1 >nul";
#else
        return "sleep 5";
#endif
    }

    string shell_tool_output_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo tool-output";
#else
        return "printf 'tool-output\\n'; exit 0";
#endif
    }
} // namespace


TEST(TuiToolRunnerTest, StreamsToCardAndMarksSuccess) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process exit notification is unavailable in this macOS environment";
#endif
    host_root holder;
    headless app(&holder, 40, 10);

    tool_runner_option opt;
    opt.card.title = "bash";
    opt.card.collapsed = false;
    auto owned = make_unique<tool_runner>(app.context(), app.executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app.render();

    ASSERT_TRUE(runner->start(shell_tool_output_command()));
    for (int i = 0; i < 300 && runner->running(); ++i) {
        app.tick();
        this_thread::sleep_for(milliseconds(5));
    }
    app.tick();

    EXPECT_FALSE(runner->running());
    EXPECT_EQ(runner->exit_code(), 0);
    EXPECT_NE(runner->output().view().find("tool-output"_sv), string_view::npos);
    EXPECT_EQ(runner->card().status(), tool_status::success);
}

TEST(TuiToolRunnerTest, FailureSetsFailedStatus) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process exit notification is unavailable in this macOS environment";
#endif
    host_root holder;
    headless app(&holder, 40, 8);

    tool_runner_option opt;
    opt.card.title = "bash";
    auto owned = make_unique<tool_runner>(app.context(), app.executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app.render();

    ASSERT_TRUE(runner->start("exit 9"));
    for (int i = 0; i < 300 && runner->running(); ++i) {
        app.tick();
        this_thread::sleep_for(milliseconds(5));
    }
    app.tick();

    EXPECT_EQ(runner->exit_code(), 9);
    EXPECT_EQ(runner->card().status(), tool_status::failed);
}

TEST(TuiToolRunnerTest, InterruptMarksInterrupted) {
    host_root holder;
    headless app(&holder, 40, 8);

    tool_runner_option opt;
    opt.card.title = "bash";
    auto owned = make_unique<tool_runner>(app.context(), app.executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app.render();

    ASSERT_TRUE(runner->start(shell_long_running_command()));
    app.tick();

    runner->interrupt();
    for (int i = 0; i < 600 && runner->running(); ++i) {
        app.tick();
        this_thread::sleep_for(milliseconds(5));
    }
    app.tick();

    EXPECT_FALSE(runner->running());
    EXPECT_EQ(runner->card().status(), tool_status::interrupted);
}

TEST(TuiToolRunnerTest, OutputRingDropsOldestLines) {
    host_root holder;
    headless app(&holder, 40, 8);

    tool_runner_option opt;
    opt.card.title = "bash";
    opt.max_output_lines = 3;
    auto owned = make_unique<tool_runner>(app.context(), app.executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app.render();

    const string payload("l1\nl2\nl3\nl4\nl5");
    runner->append_output(payload.view());
    runner->on_animation(16);

    EXPECT_EQ(runner->output(), "l3\nl4\nl5");
}
