#include <NeForce/tui/component/tool_runner.hpp>
#include <NeForce/tui/headless.hpp>
#include <gtest/gtest.h>
#include <helper/tui.hpp>
#include <helper/common.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::tui;
using namespace neforce::tui::components;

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

TEST(TuiToolRunnerTest, UnsetupRunnerIsSafeAndBuffersOutput) {
    reactor ctx;
    serial_executor s{ctx};
    tool_runner_option opt;
    opt.card.title = "bash";
    tool_runner runner(ctx, s, opt);
    EXPECT_FALSE(runner.running());
    EXPECT_EQ(runner.exit_code(), -1);
    EXPECT_EQ(runner.render().kind(), element::kind::empty);
    EXPECT_FALSE(runner.on_key(make_key(key_event::type::enter)));
    EXPECT_FALSE(runner.on_mouse(mouse_event{}));
    EXPECT_FALSE(runner.start("echo hi"));
    runner.interrupt();
    runner.append_output(""_sv);
    runner.append_output("abc"_sv);
    runner.on_animation(16);
    EXPECT_EQ(runner.output(), "abc");
    runner.on_animation(16);
    EXPECT_EQ(runner.output(), "abc");
    runner.cleanup();
}

TEST(TuiToolRunnerTest, SetupCardDelegationAndOutputTrim) {
    host_root holder;
    headless app(&holder, 40, 8);
    tool_runner_option opt;
    opt.card.title = "bash";
    opt.card.collapsed = false;
    opt.max_output_lines = 3;
    auto owned = make_unique<tool_runner>(app.context(), app.executor(), opt);
    tool_runner* runner = owned.get();
    holder.add_child(move(owned));
    app.render();
    EXPECT_EQ(runner->render().kind(), runner->card().render().kind());
    EXPECT_FALSE(runner->on_key(make_key(key_event::type::F1)));
    EXPECT_FALSE(runner->on_mouse(mouse_event{}));

    runner->append_output("l1\nl2\nl3\nl4\nl5"_sv);
    runner->on_animation(16);
    EXPECT_EQ(runner->output(), "l3\nl4\nl5");
    runner->on_animation(16);
    EXPECT_EQ(runner->output(), "l3\nl4\nl5");
    EXPECT_EQ(runner->exit_code(), -1);
}

TEST(TuiToolRunnerTest, UnlimitedOutputAndFactory) {
    host_root holder;
    headless app(&holder, 40, 8);
    tool_runner_option opt;
    opt.card.title = "bash";
    opt.max_output_lines = 0;
    auto owned = tool_runner_component(app.context(), app.executor(), opt);
    tool_runner* runner = static_cast<tool_runner*>(owned.get());
    holder.add_child(move(owned));
    app.render();
    runner->append_output("a\nb\nc\nd\ne"_sv);
    runner->on_animation(16);
    EXPECT_EQ(runner->output(), "a\nb\nc\nd\ne");
}
