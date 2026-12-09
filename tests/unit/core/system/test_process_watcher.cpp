#include <NeForce/core/system/process_watcher.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    string shell_short_echo_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo life";
#else
        return "printf 'life\\n'";
#endif
    }

    string shell_long_running_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "ping -n 6 127.0.0.1 >nul";
#else
        return "sleep 5";
#endif
    }

    string shell_two_echoes_exit_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo alpha&echo beta&exit 7";
#else
        return "printf 'alpha'; printf 'beta'; exit 7";
#endif
    }

    string shell_tool_output_command() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "echo tool-output";
#else
        return "printf 'tool-output\\n'; exit 0";
#endif
    }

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
