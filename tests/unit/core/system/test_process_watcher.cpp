#include <NeForce/core/system/process_watcher.hpp>
#include <gtest/gtest.h>
#include <helper/common.hpp>
using namespace test;
using namespace neforce;

namespace {
    string compact_output(const string_view text) {
        string out;
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c != '\r' && c != '\n') {
                out.push_back(c);
            }
        }
        return out;
    }
} // namespace


TEST(TuiProcessWatcherTest, StreamsOutputAndReportsExit) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};

    process_watcher watcher(ctx, s);
    string output;
    int code = -99;
    watcher.set_on_output([&output](const string_view chunk) { output.append(string(chunk)); });
    watcher.set_on_exit([&ctx, &code](const int value) {
        code = value;
        ctx.stop();
    });

    ASSERT_TRUE(watcher.start_shell(shell_two_echoes_exit_command()));
    EXPECT_TRUE(watcher.running());

    reactor::work guard{ctx};
    ctx.run();

    EXPECT_EQ(compact_output(output.view()), "alphabeta");
    EXPECT_EQ(code, 7);
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), 7);
}

TEST(TuiProcessWatcherTest, PtyModeFallsBackWhenUnavailable) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};

    process_watcher watcher(ctx, s);
    string output;
    watcher.set_on_output([&output](const string_view chunk) { output.append(string(chunk)); });
    watcher.set_on_exit([&ctx](int) { ctx.stop(); });

    process_watcher::option opt;
    opt.use_pty = true;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "echo fallback"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "printf fallback"}, opt));
#endif
    reactor::work guard{ctx};
    ctx.run();

    EXPECT_EQ(watcher.uses_pty(), process_watcher::supports_pty());
    if (!watcher.uses_pty()) {
        EXPECT_NE(output.view().find("fallback"_sv), string_view::npos);
    }
}

TEST(TuiProcessWatcherTest, FailingCommandReportsNonZeroExit) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};

    process_watcher watcher(ctx, s);
    int code = 0;
    watcher.set_on_exit([&ctx, &code](const int value) {
        code = value;
        ctx.stop();
    });
    ASSERT_TRUE(watcher.start_shell("exit 3"));
    reactor::work guard{ctx};
    ctx.run();

    EXPECT_EQ(code, 3);
}

TEST(TuiProcessWatcherTest, RepeatedStartsDoNotAccumulateTimerCallbacks) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    for (int i = 0; i < 4; ++i) {
        reactor ctx;
        serial_executor s{ctx};
        process_watcher watcher(ctx, s);
        int code = -99;
        watcher.set_on_exit([&ctx, &code](const int value) {
            code = value;
            ctx.stop();
        });

        ASSERT_TRUE(watcher.start_shell("exit 0"));
        reactor::work guard{ctx};
        ctx.run();

        EXPECT_FALSE(watcher.running());
        EXPECT_EQ(code, 0);
        EXPECT_EQ(watcher.exit_code(), 0);
    }
}

TEST(TuiProcessWatcherTest, StartOptionsPropagateWorkDirEnvironmentAndRejectInvalidExecutable) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    process_watcher::option opt;
    opt.poll_interval_ms = 0;
    opt.work_dir = "/tmp";
    opt.env.push_back("NEFORCE_WATCHER=val");
    opt.env.push_back("MISSING_SEPARATOR");
    EXPECT_FALSE(watcher.start("nonexistent_executable_xyz_12345", {}, opt));
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);

    string output;
    int code = -99;
    watcher.set_on_output([&output](const string_view chunk) { output.append(string(chunk)); });
    watcher.set_on_exit([&ctx, &code](const int value) {
        code = value;
        ctx.stop();
    });
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "printf '%s:%s' \"$NEFORCE_WATCHER\" \"$PWD\""}, opt));
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_NE(output.view().find("val:/tmp"), string_view::npos) << output.data();
    EXPECT_EQ(code, 0);
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, ControlsAfterExitAreNoOps) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = -99;
    watcher.set_on_exit([&ctx, &code](const int value) {
        code = value;
        ctx.stop();
    });
    process_watcher::option opt;
    opt.poll_interval_ms = 1;
#ifndef NEFORCE_PLATFORM_WINDOWS
    opt.work_dir = "/tmp";
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "exit 0"}, opt));
#else
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "exit 0"}, opt));
#endif
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_EQ(code, 0);
    EXPECT_FALSE(watcher.running());
    watcher.write("late");
    watcher.resize(80, 24);
    watcher.send_control('c');
    watcher.terminate();
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, TerminateRunningChildReportsNonZeroExit) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = 0;
    watcher.set_on_exit([&ctx, &code](const int value) {
        code = value;
        ctx.stop();
    });
    process_watcher::option opt;
    opt.poll_interval_ms = 10;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "ping -n 30 127.0.0.1 >nul"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
#endif
    ctx.schedule_timer(50, [&watcher] { watcher.terminate(); });
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_NE(code, 0);
}
