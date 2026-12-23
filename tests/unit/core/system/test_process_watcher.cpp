#include <NeForce/core/system/process_watcher.hpp>
#include <NeForce/core/system/environment.hpp>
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
#ifdef NEFORCE_PLATFORM_WINDOWS
    opt.work_dir = environment::current_directory();
#else
    opt.work_dir = "/tmp";
#endif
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
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "echo %NEFORCE_WATCHER%:%CD%"}, opt));
    const string expected = string("val:") + opt.work_dir;
#else
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "printf '%s:%s' \"$NEFORCE_WATCHER\" \"$PWD\""}, opt));
    const string expected = "val:/tmp";
#endif
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_NE(output.view().find(expected.view()), string_view::npos) << output.data();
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

TEST(TuiProcessWatcherTest, InitialStateReportsIdleWithoutPty) {
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    EXPECT_FALSE(watcher.running());
    EXPECT_FALSE(watcher.uses_pty());
    EXPECT_EQ(watcher.exit_code(), -1);
}

TEST(TuiProcessWatcherTest, StartRejectsEmptyExecutableAndMissingWorkDirectory) {
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    process_watcher::option opt;
    EXPECT_FALSE(watcher.start("", {}, opt));
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);

    opt.work_dir = "neforce_watcher_missing_work_dir_9f3a";
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(watcher.start("cmd.exe", {"/c", "exit 0"}, opt));
#else
    EXPECT_FALSE(watcher.start("/bin/sh", {"-c", "exit 0"}, opt));
#endif
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);
}

TEST(TuiProcessWatcherTest, StartShellForwardsOptionsAndRejectsInvalidWorkDirectory) {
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
    process_watcher::option opt;
    opt.poll_interval_ms = 1;
    opt.work_dir = ".";
    opt.merge_stderr = false;
    opt.env.push_back("NEFORCE_SHELL_ENV=present");
    opt.env.push_back("MISSING_SEPARATOR");
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start_shell("echo %NEFORCE_SHELL_ENV%", opt));
#else
    ASSERT_TRUE(watcher.start_shell("printf '%s' \"$NEFORCE_SHELL_ENV\"", opt));
#endif
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_NE(output.view().find("present"), string_view::npos) << output.data();
    EXPECT_EQ(code, 0);

    process_watcher::option bad;
    bad.work_dir = "neforce_watcher_missing_shell_work_dir_4b2e";
    EXPECT_FALSE(watcher.start_shell("exit 0", bad));
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);

    bad.use_pty = process_watcher::supports_pty();
    EXPECT_FALSE(watcher.start_shell("exit 0", bad));
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);
}

TEST(TuiProcessWatcherTest, IgnoresEnvironmentEntryWithLeadingSeparator) {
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
    process_watcher::option opt;
    opt.poll_interval_ms = 1;
    opt.env.push_back("NEFORCE_WATCHER=present");
    opt.env.push_back("NEFORCE_WATCHER_SECOND=second");
    opt.env.push_back("=NEFORCE_WATCHER_EMPTY_KEY");
    opt.env.push_back("MISSING_SEPARATOR");
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "echo %NEFORCE_WATCHER%:%NEFORCE_WATCHER_SECOND%"}, opt));
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_NE(output.view().find("present:second"), string_view::npos) << output.data();
#else
    ASSERT_TRUE(watcher.start("/usr/bin/env", {}, opt));
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_NE(output.view().find("NEFORCE_WATCHER=present"), string_view::npos) << output.data();
    EXPECT_NE(output.view().find("NEFORCE_WATCHER_SECOND=second"), string_view::npos) << output.data();
    EXPECT_EQ(output.view().find("=NEFORCE_WATCHER_EMPTY_KEY"), string_view::npos) << output.data();
#endif
    EXPECT_EQ(code, 0);
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, MergeStderrDisabledKeepsErrorStreamSeparate) {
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
    process_watcher::option opt;
    opt.poll_interval_ms = 1;
    opt.merge_stderr = false;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "echo stdout-marker& echo stderr-marker 1>&2"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "printf stdout-marker; printf stderr-marker >&2"}, opt));
#endif
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_NE(output.view().find("stdout-marker"), string_view::npos) << output.data();
    EXPECT_EQ(output.view().find("stderr-marker"), string_view::npos) << output.data();
    EXPECT_EQ(code, 0);
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, RunningPipeModeWriteAndSendControlThrow) {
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
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "exit 0"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "exit 0"}, opt));
#endif
    EXPECT_TRUE(watcher.running());
    EXPECT_THROW(watcher.write("ignored"), process_exception);
    EXPECT_THROW(watcher.send_control('c'), process_exception);
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_EQ(code, 0);
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, ProcessWithoutCallbacksStillRecordsExit) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    process_watcher::option opt;
    opt.poll_interval_ms = 1;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start_shell("echo ignored& exit 6", opt));
#else
    ASSERT_TRUE(watcher.start_shell("printf ignored; exit 6", opt));
#endif
    for (int attempt = 0; attempt < 2000 && watcher.running(); ++attempt) {
        static_cast<void>(ctx.run_one(10));
    }
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), 6);
}

TEST(TuiProcessWatcherTest, ReplacingCallbacksUsesLatestHandlers) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    string first_output;
    string second_output;
    int first_code = -99;
    int second_code = -99;
    int second_exit_count = 0;
    watcher.set_on_output([&first_output](const string_view chunk) { first_output.append(string(chunk)); });
    watcher.set_on_exit([&first_code](const int value) { first_code = value; });
    watcher.set_on_output([&second_output](const string_view chunk) { second_output.append(string(chunk)); });
    watcher.set_on_exit([&ctx, &second_code, &second_exit_count](const int value) {
        second_code = value;
        ++second_exit_count;
        ctx.stop();
    });
    ASSERT_TRUE(watcher.start_shell(shell_two_echoes_exit_command()));
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_TRUE(first_output.empty());
    EXPECT_EQ(first_code, -99);
    EXPECT_EQ(second_exit_count, 1);
    EXPECT_EQ(second_code, 7);
    EXPECT_EQ(compact_output(second_output.view()), "alphabeta");
    EXPECT_EQ(watcher.exit_code(), 7);
}

TEST(TuiProcessWatcherTest, RestartsOnSameWatcherReportLatestExit) {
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
    ASSERT_TRUE(watcher.start_shell("exit 5"));
    {
        reactor::work guard{ctx};
        ctx.run();
    }
    EXPECT_EQ(code, 5);
    EXPECT_EQ(watcher.exit_code(), 5);

    ctx.restart();
    code = -99;
    ASSERT_TRUE(watcher.start_shell("exit 9"));
    {
        reactor::work guard{ctx};
        ctx.run();
    }
    EXPECT_EQ(code, 9);
    EXPECT_EQ(watcher.exit_code(), 9);
    EXPECT_FALSE(watcher.running());
}

TEST(TuiProcessWatcherTest, TerminateTimerAfterExitDoesNotReReportExit) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    process_watcher::option opt;
    opt.poll_interval_ms = 10;
    int code = -99;
    int exit_count = 0;
    watcher.set_on_exit([&code, &exit_count](const int value) {
        code = value;
        ++exit_count;
    });
    ASSERT_TRUE(watcher.start_shell("exit 6", opt));
    watcher.terminate();
    ctx.schedule_timer(400, [&ctx] { ctx.stop(); });
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(exit_count, 1);
    EXPECT_EQ(code, watcher.exit_code());
}

TEST(TuiProcessWatcherTest, TerminateKillTimerPollsExitWhenPollIntervalIsLong) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = -99;
    int exit_count = 0;
    watcher.set_on_exit([&ctx, &code, &exit_count](const int value) {
        code = value;
        ++exit_count;
        ctx.stop();
    });
    process_watcher::option opt;
    opt.poll_interval_ms = 1000;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "ping -n 30 127.0.0.1 >nul"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
#endif
    watcher.terminate();
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(exit_count, 1);
    EXPECT_EQ(code, watcher.exit_code());
    EXPECT_NE(code, 0);
}

TEST(TuiProcessWatcherTest, DestroyedWatcherPendingTimersReturnSafely) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    {
        process_watcher watcher(ctx, s);
        process_watcher::option opt;
        opt.poll_interval_ms = 5;
#ifdef NEFORCE_PLATFORM_WINDOWS
        ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "ping -n 30 127.0.0.1 >nul"}, opt));
#else
        ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
#endif
    }
    bool sentinel = false;
    ctx.schedule_timer(450, [&ctx, &sentinel] {
        sentinel = true;
        ctx.stop();
    });
    reactor::work guard{ctx};
    EXPECT_GT(ctx.run(), 0u);
    EXPECT_TRUE(sentinel);
}

TEST(TuiProcessWatcherTest, PendingPollTimerAfterKillTimerReturnsWhenStopped) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = -99;
    int exit_count = 0;
    watcher.set_on_exit([&code, &exit_count](const int value) {
        code = value;
        ++exit_count;
    });
    process_watcher::option opt;
    opt.poll_interval_ms = 500;
#ifdef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(watcher.start("cmd.exe", {"/c", "ping -n 30 127.0.0.1 >nul"}, opt));
#else
    ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
#endif
    watcher.terminate();
    ctx.schedule_timer(600, [&ctx] { ctx.stop(); });
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(exit_count, 1);
    EXPECT_EQ(code, watcher.exit_code());
    EXPECT_NE(code, 0);
}

TEST(TuiProcessWatcherTest, FailedRestartFinishesWithoutRemainingHandles) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "process watcher exit notification is unavailable in this macOS environment";
#endif
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    process_watcher::option opt;
    opt.poll_interval_ms = 1000;
    opt.use_pty = process_watcher::supports_pty();
    ASSERT_TRUE(watcher.start_shell("exit 0", opt));
    EXPECT_FALSE(watcher.start("nonexistent_executable_xyz_12345", {}, opt));
    EXPECT_FALSE(watcher.uses_pty());
    EXPECT_EQ(watcher.exit_code(), -1);
    EXPECT_NO_THROW(watcher.write("ignored"));
    EXPECT_NO_THROW(watcher.terminate());
    ctx.schedule_timer(500, [&ctx] { ctx.stop(); });
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(watcher.exit_code(), -1);
}

#if !defined(NEFORCE_PLATFORM_MACOS) && !defined(NEFORCE_PLATFORM_WINDOWS)
TEST(TuiProcessWatcherTest, PtyModePollsRunningChildBeforeExitWhenAvailable) {
    if (!process_watcher::supports_pty()) {
        GTEST_SKIP() << "pseudo terminal is not available in this environment";
    }
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = -99;
    int exit_count = 0;
    watcher.set_on_exit([&ctx, &code, &exit_count](const int value) {
        code = value;
        ++exit_count;
        ctx.stop();
    });
    process_watcher::option opt;
    opt.use_pty = true;
    opt.poll_interval_ms = 5;
    ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
    EXPECT_TRUE(watcher.uses_pty());
    ctx.schedule_timer(40, [&watcher] { watcher.terminate(); });
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(exit_count, 1);
    EXPECT_EQ(code, watcher.exit_code());
    EXPECT_NE(code, 0);
}

TEST(TuiProcessWatcherTest, PtyModeStreamsOutputAndReportsExitWhenAvailable) {
    if (!process_watcher::supports_pty()) {
        GTEST_SKIP() << "pseudo terminal is not available in this environment";
    }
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
    process_watcher::option opt;
    opt.use_pty = true;
    opt.poll_interval_ms = 5;
    ASSERT_TRUE(watcher.start("/bin/sh", {"-c", "printf pty-marker; exit 4"}, opt));
    EXPECT_TRUE(watcher.uses_pty());
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_NE(output.view().find("pty-marker"), string_view::npos) << output.data();
    EXPECT_EQ(code, 4);
    EXPECT_EQ(watcher.exit_code(), 4);
}

TEST(TuiProcessWatcherTest, PtyModeControlsAndTerminateWhenAvailable) {
    if (!process_watcher::supports_pty()) {
        GTEST_SKIP() << "pseudo terminal is not available in this environment";
    }
    reactor ctx;
    serial_executor s{ctx};
    process_watcher watcher(ctx, s);
    int code = -99;
    int exit_count = 0;
    watcher.set_on_exit([&ctx, &code, &exit_count](const int value) {
        code = value;
        ++exit_count;
        ctx.stop();
    });
    process_watcher::option opt;
    opt.use_pty = true;
    opt.poll_interval_ms = 1000;
    ASSERT_TRUE(watcher.start("/bin/sleep", {"30"}, opt));
    EXPECT_TRUE(watcher.uses_pty());
    watcher.write("ignored");
    watcher.resize(100, 30);
    watcher.send_control('c');
    watcher.terminate();
    reactor::work guard{ctx};
    ctx.run();
    EXPECT_FALSE(watcher.running());
    EXPECT_EQ(exit_count, 1);
    EXPECT_EQ(code, watcher.exit_code());
    EXPECT_NE(code, 0);
}
#endif
