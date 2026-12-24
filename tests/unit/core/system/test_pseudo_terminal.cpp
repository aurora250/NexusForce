#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/pseudo_terminal.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <fcntl.h>
#    include <pthread.h>
#    include <signal.h>
#    include <sys/ioctl.h>
#    include <sys/resource.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace neforce;

#ifndef NEFORCE_PLATFORM_WINDOWS
namespace {
    volatile sig_atomic_t pty_test_winch_seen = 0;
    volatile sig_atomic_t pty_test_alarm_seen = 0;

    void pty_test_record_winch(int) { pty_test_winch_seen = 1; }
    void pty_test_record_alarm(int) { pty_test_alarm_seen = 1; }

    struct pty_test_descriptor_guard {
        int saved = -1;
        int target = -1;

        bool redirect(const int fd) {
            target = fd;
            saved = ::dup(fd);
            if (saved < 0) {
                return false;
            }
            return ::close(fd) == 0;
        }

        ~pty_test_descriptor_guard() {
            if (saved >= 0) {
                (void) ::dup2(saved, target);
                ::close(saved);
            }
        }
    };

    struct pty_test_rlimit_guard {
        int resource = -1;
        struct ::rlimit saved{};

        bool lower(const int resource_id, const ::rlim_t value) {
            if (::getrlimit(resource_id, &saved) != 0) {
                return false;
            }
            struct ::rlimit limited = saved;
            limited.rlim_cur = value;
            if (::setrlimit(resource_id, &limited) != 0) {
                return false;
            }
            resource = resource_id;
            return true;
        }

        ~pty_test_rlimit_guard() {
            if (resource >= 0) {
                (void) ::setrlimit(resource, &saved);
            }
        }
    };
} // namespace
#endif


class PtyTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!pseudo_terminal::is_available()) {
            GTEST_SKIP() << "pseudo terminal is not available in this environment";
        }
    }

    static string open_session(pseudo_terminal& session, const int columns = 80, const int rows = 24) {
        session.open(pseudo_terminal::console_size{columns, rows});
        return {};
    }

    static string read_until(pseudo_terminal& session, const string_view needle, const int attempts = 600) {
        string collected;
        int idle_after_exit = 0;
        for (int i = 0; i < attempts; ++i) {
            const string chunk = session.read_available();
            collected.append(chunk);
            if (collected.find(needle) != string::npos) {
                break;
            }
            if (!session.poll_exit()) {
                idle_after_exit = 0;
            } else if (chunk.empty()) {
                // The console host may flush the final output after the child itself is gone,
                // so keep draining for a short while instead of breaking on the first empty read.
                if (++idle_after_exit >= 200) {
                    break;
                }
            } else {
                idle_after_exit = 0;
            }
            this_thread::sleep_for(milliseconds(5));
        }
        return collected;
    }

    static string shell_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sh";
#endif
    }

    static vector<string> shell_exit_args(const int code) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "exit " + to_string(static_cast<int64_t>(code))};
#else
        return {"-c", "exit " + to_string(static_cast<int64_t>(code))};
#endif
    }

    static vector<string> shell_echo_exit_args(const int code) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo pty-ok& exit " + to_string(static_cast<int64_t>(code))};
#else
        return {"-c", "printf 'pty-ok'; exit " + to_string(static_cast<int64_t>(code))};
#endif
    }

    static vector<string> shell_env_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo %NEFORCE_PTY_TEST%"};
#else
        return {"-c", "printf '%s' \"$NEFORCE_PTY_TEST\""};
#endif
    }

    static vector<string> shell_work_dir_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "cd"};
#else
        return {"-c", "pwd"};
#endif
    }

    static string sleep_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static vector<string> sleep_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "ping -n 30 127.0.0.1 >nul"};
#else
        return {"30"};
#endif
    }

    static vector<string> short_sleep_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "ping -n 2 127.0.0.1 >nul"};
#else
        return {"1"};
#endif
    }
};

class PtySessionTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (!pseudo_terminal::is_supported()) {
            GTEST_SKIP() << "the pseudo terminal API is not present on this platform";
        }
        if (!pseudo_terminal::is_available()) {
            GTEST_SKIP() << "pseudo terminal is not available in this environment";
        }
    }
};

TEST_F(PtySessionTest, OpenExposesMasterHandle) {
    pseudo_terminal session;
    session.open(pseudo_terminal::console_size{100, 30});
    EXPECT_TRUE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, RunsCommandAndReportsExitCode) {
    pseudo_terminal session;
    session.open(pseudo_terminal::console_size{100, 30});
    session.start(shell_executable(), shell_echo_exit_args(5));

    const string collected = read_until(session, "pty-ok");
    EXPECT_NE(collected.find("pty-ok"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 5);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtySessionTest, MissingExecutableThrowsInsteadOfSilentExit) {
    pseudo_terminal session;
    session.open();

    EXPECT_THROW(session.start("nonexistent_executable_xyz_12345", {}), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, EnvironmentVariablesAreAppendedToTheChild) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_env_args(), path{}, {"NEFORCE_PTY_TEST=pty-42"});

    const string collected = read_until(session, "pty-42");
    EXPECT_NE(collected.find("pty-42"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, WorkDirectoryAppliesToTheChild) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const path work_dir{environment::get("TEMP")};
    if (work_dir.empty()) {
        GTEST_SKIP() << "TEMP is not set";
    }
#else
    const path work_dir{"/tmp"};
#endif

    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_work_dir_args(), work_dir);

    const string collected = read_until(session, work_dir.view());
    EXPECT_NE(collected.find(work_dir.view()), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, SignalledChildReportsNegativeCode) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    // Windows has no signal exit status:
    // terminate() calls TerminateProcess() and the child reports an ordinary process exit code,
    // so the negative-code contract is POSIX only.
    GTEST_SKIP() << "signal exit status is POSIX only";
#else
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());
    this_thread::sleep_for(milliseconds(50));

    session.terminate();
    EXPECT_LT(session.wait(5000), 0);
#endif
}

TEST_F(PtyTest, WaitTimeoutKeepsChildRunning) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    EXPECT_EQ(session.wait(20), -1);
    EXPECT_TRUE(session.is_running());

    session.terminate();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(session.wait(5000), 0);
#else
    EXPECT_LT(session.wait(5000), 0);
#endif
}

class PtyStateTest : public ::testing::Test {};

TEST_F(PtyStateTest, DefaultConstructedSessionIsClosedAndSafe) {
    pseudo_terminal session;
    EXPECT_TRUE(pseudo_terminal::is_supported());
    EXPECT_FALSE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.process_id(), static_cast<native_id_type>(0));
    EXPECT_EQ(session.exit_code(), -1);
    EXPECT_TRUE(session.read_available().empty());
    char buffer[4]{};
    EXPECT_LT(session.read(buffer, sizeof(buffer)), 0);
    EXPECT_EQ(session.write("x"), 0);
    EXPECT_EQ(session.write(string_view{}), 0);
    EXPECT_THROW(session.start("/bin/sh", {"-c", "exit 0"}), pseudo_terminal_exception);
    session.resize(0, 0);
    session.resize(-4, -8);
    session.send_control('c');
    session.terminate();
    session.kill();
    EXPECT_EQ(session.wait(0), -1);
    EXPECT_EQ(session.wait(-1), -1);
    EXPECT_TRUE(session.poll_exit());
    session.close();
    EXPECT_FALSE(session.is_master_handle_valid());

    byte_t bytes[4]{};
    byte_view view(bytes, sizeof(bytes));
    const_byte_view const_view(bytes, sizeof(bytes));
    const auto empty_read = session.read_some(byte_view{});
    ASSERT_TRUE(empty_read);
    EXPECT_EQ(*empty_read, 0u);
    const auto empty_write = session.write_some(const_byte_view{});
    ASSERT_TRUE(empty_write);
    EXPECT_EQ(*empty_write, 0u);
    const auto failed_read = session.read_some(view);
    ASSERT_FALSE(failed_read);
    EXPECT_EQ(failed_read.error(), make_error_code(io_errc::would_block));
    const auto zero_write = session.write_some(const_view);
    ASSERT_TRUE(zero_write);
    EXPECT_EQ(*zero_write, 0u);
}

TEST_F(PtyStateTest, MoveTransfersOwnershipAndSelfAssignmentIsStable) {
    pseudo_terminal first;
    pseudo_terminal second(neforce::move(first));
    EXPECT_FALSE(second.is_master_handle_valid());
    pseudo_terminal third;
    pseudo_terminal& alias = third;
    third = neforce::move(alias);
    EXPECT_FALSE(third.is_master_handle_valid());
    second = neforce::move(third);
    EXPECT_FALSE(second.is_master_handle_valid());
    second.close();
    EXPECT_FALSE(second.is_master_handle_valid());
}

TEST_F(PtyStateTest, OpenFailsCleanlyWhenEnvironmentHasNoPty) {
    pseudo_terminal session;
    if (!pseudo_terminal::is_available()) {
        EXPECT_THROW(session.open(), pseudo_terminal_exception);
        EXPECT_FALSE(session.is_master_handle_valid());
        return;
    }
    session.open(pseudo_terminal::console_size{0, -3});
    EXPECT_TRUE(session.is_master_handle_valid());
    session.resize(-1, 0);
    session.resize(80, 24);
    EXPECT_EQ(session.write(string_view{}), 0);
    session.send_control('c');
    session.close();
    EXPECT_FALSE(session.is_master_handle_valid());
    EXPECT_TRUE(session.read_available().empty());
    EXPECT_LT(session.read(nullptr, 0), 0);
    EXPECT_EQ(session.write("x"), 0);
    EXPECT_THROW(session.start("nonexistent_executable_xyz_12345", {}), pseudo_terminal_exception);
    session.open();
    EXPECT_TRUE(session.is_master_handle_valid());
    EXPECT_THROW(session.start("nonexistent_executable_xyz_12345", {}), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
    session.close();
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtySessionTest, OpenAppliesAndClampsWindowSize) {
    pseudo_terminal session;
    session.open(pseudo_terminal::console_size{120, 40});
    ASSERT_TRUE(session.is_master_handle_valid());

    ::winsize size{};
    ASSERT_EQ(::ioctl(session.master_handle(), TIOCGWINSZ, &size), 0);
    EXPECT_EQ(size.ws_col, 120);
    EXPECT_EQ(size.ws_row, 40);

    session.resize(-5, 0);
    size = ::winsize{};
    ASSERT_EQ(::ioctl(session.master_handle(), TIOCGWINSZ, &size), 0);
    EXPECT_EQ(size.ws_col, 1);
    EXPECT_EQ(size.ws_row, 1);

    session.resize(100, 30);
    size = ::winsize{};
    ASSERT_EQ(::ioctl(session.master_handle(), TIOCGWINSZ, &size), 0);
    EXPECT_EQ(size.ws_col, 100);
    EXPECT_EQ(size.ws_row, 30);
}
#endif

TEST_F(PtySessionTest, OpenTwiceReplacesSession) {
    pseudo_terminal session;
    session.open();
    EXPECT_TRUE(session.is_master_handle_valid());

    session.open(pseudo_terminal::console_size{90, 30});
    EXPECT_TRUE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtySessionTest, OpenWithStdinClosed_UsesLowestDescriptor) {
    pty_test_descriptor_guard guard;
    ASSERT_TRUE(guard.redirect(STDIN_FILENO));

    pseudo_terminal session;
    bool opened = true;
    try {
        session.open();
    } catch (...) {
        opened = false;
    }
    EXPECT_TRUE(opened);
    if (opened) {
        EXPECT_TRUE(session.is_master_handle_valid());
        EXPECT_EQ(session.master_handle(), 0);
    }
    session.close();
}

TEST_F(PtySessionTest, ResizeWithoutChildDoesNotSignalProcessGroup) {
    pseudo_terminal session;
    session.open();

    struct sigaction action{};
    action.sa_handler = pty_test_record_winch;
    ::sigemptyset(&action.sa_mask);
    struct sigaction previous{};
    ASSERT_EQ(::sigaction(SIGWINCH, &action, &previous), 0);

    pty_test_winch_seen = 0;
    session.resize(90, 25);
    this_thread::sleep_for(milliseconds(5));
    const bool signaled = pty_test_winch_seen != 0;
    ::sigaction(SIGWINCH, &previous, nullptr);

    EXPECT_FALSE(signaled);
}
#endif

TEST_F(PtyTest, StartInvalidWorkingDirectoryThrows) {
    pseudo_terminal session;
    session.open();

    EXPECT_THROW(session.start(shell_executable(), shell_exit_args(0), path{"/nonexistent_pty_work_dir_xyz_12345"}),
                 pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtyTest, StartEmptyExecutableThrows) {
    pseudo_terminal session;
    session.open();

    EXPECT_THROW(session.start("", {}), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, StartNonExecutableFileThrows) {
    pseudo_terminal session;
    session.open();

    EXPECT_THROW(session.start("/dev/null", {}), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
}
#endif

TEST_F(PtyTest, StartTwiceWhileChildRunningThrows) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    EXPECT_THROW(session.start(shell_executable(), shell_exit_args(0)), pseudo_terminal_exception);
    EXPECT_TRUE(session.is_running());
    session.terminate();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(session.wait(5000), 0);
#else
    EXPECT_LT(session.wait(5000), 0);
#endif
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtyTest, StartWithStdinClosed_OpensSlaveAtDescriptorZero) {
    pseudo_terminal session;
    session.open();
    EXPECT_TRUE(session.is_master_handle_valid());

    pty_test_descriptor_guard guard;
    ASSERT_TRUE(guard.redirect(STDIN_FILENO));

    bool started = true;
    try {
        session.start(shell_executable(), shell_exit_args(0));
    } catch (...) {
        started = false;
    }
    EXPECT_TRUE(started);
    if (started) {
        EXPECT_EQ(session.wait(5000), 0);
    }
}

TEST_F(PtyTest, StartWithStderrClosed_KeepsChildStderrOnTerminal) {
    pseudo_terminal session;
    session.open();

    pty_test_descriptor_guard guard;
    ASSERT_TRUE(guard.redirect(STDERR_FILENO));

    bool started = true;
    try {
        session.start("/bin/sh", {"-c", "printf 'pty-stderr-ok' >&2"});
    } catch (...) {
        started = false;
    }
    EXPECT_TRUE(started);
    if (started) {
        const string collected = read_until(session, "pty-stderr-ok", 400);
        EXPECT_NE(collected.find("pty-stderr-ok"), string::npos);
        EXPECT_EQ(session.wait(5000), 0);
    }
}
#endif

TEST_F(PtyTest, RestartAfterChildExitSucceeds) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(3));
    EXPECT_EQ(session.wait(5000), 3);

    session.start(shell_executable(), shell_exit_args(4));
    EXPECT_EQ(session.wait(5000), 4);
}

TEST_F(PtyTest, WaitNegativeTimeoutReapsChild) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(6));

    EXPECT_EQ(session.wait(-1), 6);
}

TEST_F(PtyTest, WaitZeroTimeoutDoesNotBlockForRunningChild) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), short_sleep_args());

    EXPECT_EQ(session.wait(0), -1);
    EXPECT_TRUE(session.is_running());
    session.terminate();
    const int code = session.wait(5000);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(code, 0);
#else
    EXPECT_LT(code, 0);
#endif
}

TEST_F(PtyTest, WaitZeroTimeoutReapsExitedChild) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(9));

    int code = -1;
    for (int attempt = 0; attempt < 2000 && code < 0; ++attempt) {
        code = session.wait(0);
        if (code < 0) {
            this_thread::sleep_for(milliseconds(2));
        }
    }
    EXPECT_EQ(code, 9);
}

TEST_F(PtyTest, PollExitReportsExitCodeAndReaps) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(7));

    bool exited = false;
    for (int attempt = 0; attempt < 1000 && !exited; ++attempt) {
        exited = session.poll_exit();
        if (!exited) {
            this_thread::sleep_for(milliseconds(2));
        }
    }
    EXPECT_TRUE(exited);
    EXPECT_EQ(session.exit_code(), 7);
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.wait(0), 7);
}

TEST_F(PtyTest, KillTerminatesChild) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());
    this_thread::sleep_for(milliseconds(50));

    session.kill();
    const int code = session.wait(5000);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(code, 0);
#else
    EXPECT_LT(code, 0);
#endif
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, CloseWhileRunningReapsChild) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    session.close();
    EXPECT_FALSE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.process_id(), static_cast<native_id_type>(0));
}

TEST_F(PtyTest, ResizeWhileChildRunning_Succeeds) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    session.resize(120, 40);
    session.resize(0, -3);
    EXPECT_TRUE(session.is_running());
    session.terminate();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_GE(session.wait(5000), 0);
#else
    EXPECT_LT(session.wait(5000), 0);
#endif
}

TEST_F(PtyTest, OpenWhileChildRunningReplacesSession) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    session.open(pseudo_terminal::console_size{70, 20});
    EXPECT_TRUE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());

    session.start(shell_executable(), shell_exit_args(0));
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, MalformedEnvironmentEntriesAreIgnored) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_env_args(), path{},
                  {"=pty-invalid", "NO_EQUALS", "NEFORCE_PTY_TEST=pty-valid"});

    const string collected = read_until(session, "pty-valid");
    EXPECT_NE(collected.find("pty-valid"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtyTest, EmptyEnvironmentKeyIsNotExported) {
    pseudo_terminal session;
    session.open();
    session.start("/bin/sh", {"-c", "env | grep -q '^=neforce-empty-key$' && printf 'env-bad' || printf 'env-good'"},
                  path{}, {"=neforce-empty-key", "NEFORCE_PTY_TEST=pty-ok"});

    const string collected = read_until(session, "env-");
    EXPECT_NE(collected.find("env-good"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(collected.find("env-bad"), string::npos);
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, ReadWriteRoundTripThroughTerminal) {
    pseudo_terminal session;
    session.open();
    session.start("/bin/cat", {});

    EXPECT_GT(session.write("pty-roundtrip-token\n"), 0);
    const string collected = read_until(session, "pty-roundtrip-token");
    EXPECT_NE(collected.find("pty-roundtrip-token"), string::npos);
    session.terminate();
    EXPECT_LT(session.wait(5000), 0);
}

TEST_F(PtyTest, SendControlInterruptsForegroundChild) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());
    this_thread::sleep_for(milliseconds(50));

    session.send_control('\x03');
    EXPECT_LT(session.wait(5000), 0);
}

TEST_F(PtyTest, DescriptorZeroMaster_ReadsWritesAndReadsAvailable) {
    pty_test_descriptor_guard guard;
    ASSERT_TRUE(guard.redirect(STDIN_FILENO));

    pseudo_terminal session;
    bool opened = true;
    try {
        session.open();
    } catch (...) {
        opened = false;
    }
    ASSERT_TRUE(opened);
    ASSERT_EQ(session.master_handle(), 0);
    session.start("/bin/sh", {"-c", "printf 'pty-fd0-avail'; sleep 1; printf 'pty-fd0-direct'; sleep 30"});

    EXPECT_GT(session.write("pty-fd0-write\n"), 0);
    string available;
    for (int attempt = 0; attempt < 400 && available.find("pty-fd0-avail") == string::npos; ++attempt) {
        available.append(session.read_available());
        if (available.find("pty-fd0-avail") == string::npos) {
            this_thread::sleep_for(milliseconds(5));
        }
    }
    EXPECT_NE(available.find("pty-fd0-avail"), string::npos);

    string direct;
    char buffer[256];
    for (int attempt = 0; attempt < 800 && direct.find("pty-fd0-direct") == string::npos; ++attempt) {
        const int read_bytes = session.read(buffer, sizeof(buffer));
        if (read_bytes > 0) {
            direct.append(buffer, static_cast<size_t>(read_bytes));
        } else {
            this_thread::sleep_for(milliseconds(5));
        }
    }
    EXPECT_NE(direct.find("pty-fd0-direct"), string::npos);
    session.terminate();
    EXPECT_LT(session.wait(5000), 0);
}
#endif

TEST_F(PtyStateTest, AvailabilityQueriesAreConsistent) {
    const bool supported = pseudo_terminal::is_supported();
    const bool available = pseudo_terminal::is_available();
    EXPECT_EQ(available, pseudo_terminal::is_available());
    if (available) {
        EXPECT_TRUE(supported);
    }
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (!supported) {
        EXPECT_FALSE(available);
    }
#else
    EXPECT_TRUE(supported);
#endif
}

TEST_F(PtyStateTest, OpenRepeatedlyFollowsAvailability) {
    const bool available = pseudo_terminal::is_available();
    pseudo_terminal session;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (available) {
            EXPECT_NO_THROW(session.open(pseudo_terminal::console_size{0, -1}));
            EXPECT_TRUE(session.is_master_handle_valid());
            EXPECT_FALSE(session.is_running());
        } else {
            EXPECT_THROW(session.open(pseudo_terminal::console_size{0, -1}), pseudo_terminal_exception);
            EXPECT_FALSE(session.is_master_handle_valid());
        }
        session.close();
    }
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtySessionTest, OpenWhenNoDescriptorAvailableThrows) {
    pseudo_terminal session;
    {
        pty_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_NOFILE, 0));
        EXPECT_THROW(session.open(), pseudo_terminal_exception);
    }
    EXPECT_FALSE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtySessionTest, WriteSomeAfterClosedMasterReportsBrokenPipe) {
    pseudo_terminal session;
    session.open();
    ASSERT_TRUE(session.is_master_handle_valid());
    const native_handle_type handle = session.master_handle();
    ASSERT_EQ(::close(handle), 0);

    byte_t data[1]{'x'};
    const const_byte_view view(data, sizeof(data));
    const auto result = session.write_some(view);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), make_error_code(io_errc::broken_pipe));
    session.close();
}

TEST_F(PtyTest, StartWithClosedMasterDescriptorThrows) {
    pseudo_terminal session;
    session.open();
    ASSERT_TRUE(session.is_master_handle_valid());
    ASSERT_EQ(::close(session.master_handle()), 0);

    EXPECT_THROW(session.start(shell_executable(), shell_exit_args(0)), pseudo_terminal_exception);
    EXPECT_FALSE(session.is_running());
    session.close();
}

TEST_F(PtyTest, StartWhenSlaveCannotOpenThrows) {
    pseudo_terminal session;
    session.open();
    {
        pty_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_NOFILE, 0));
        EXPECT_THROW(session.start(shell_executable(), shell_exit_args(0)), pseudo_terminal_exception);
    }
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, StartWhenNotifyPipeCreationFailsThrows) {
    pseudo_terminal session;
    session.open();
    bool threw = false;
    {
        pty_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_NOFILE, 128));
        vector<int> occupied;
        int fd = -1;
        while ((fd = ::open("/dev/null", O_RDONLY)) >= 0) {
            occupied.push_back(fd);
        }
        if (!occupied.empty()) {
            ::close(occupied.back());
            occupied.pop_back();
            try {
                session.start(shell_executable(), shell_exit_args(0));
            } catch (const pseudo_terminal_exception&) {
                threw = true;
            }
        }
        for (const int handle: occupied) {
            ::close(handle);
        }
    }
    EXPECT_TRUE(threw);
    EXPECT_FALSE(session.is_running());
}

TEST_F(PtyTest, ReadSomeReadsAvailableOutput) {
    pseudo_terminal session;
    session.open();
    session.start("/bin/sh", {"-c", "printf 'pty-readsome-token'; sleep 30"});

    string collected;
    for (int attempt = 0; attempt < 400 && collected.find("pty-readsome-token") == string::npos; ++attempt) {
        byte_t buffer[256];
        byte_view view(buffer, sizeof(buffer));
        const auto result = session.read_some(view);
        if (result) {
            collected.append(reinterpret_cast<const char*>(buffer), *result);
        } else {
            this_thread::sleep_for(milliseconds(5));
        }
    }
    EXPECT_NE(collected.find("pty-readsome-token"), string::npos);
    session.terminate();
    EXPECT_LT(session.wait(5000), 0);
}

TEST_F(PtyTest, CloseEscalatesToKillWhenChildIgnoresTerminate) {
    pseudo_terminal session;
    session.open();
    session.start("/bin/sh", {"-c", "trap '' HUP TERM; printf 'pty-term-ignored'; while true; do sleep 1; done"});
    const string collected = read_until(session, "pty-term-ignored", 400);
    ASSERT_NE(collected.find("pty-term-ignored"), string::npos);

    session.close();
    EXPECT_FALSE(session.is_master_handle_valid());
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.process_id(), static_cast<native_id_type>(0));
}
#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(PtyTest, StartWhenForkFailsThrows) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "RLIMIT_NPROC is not enforced for root";
    }
    pseudo_terminal session;
    session.open();
    bool threw = false;
    {
        pty_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_NPROC, 0));
        try {
            session.start(shell_executable(), shell_exit_args(0));
        } catch (const pseudo_terminal_exception&) {
            threw = true;
        }
    }
    EXPECT_TRUE(threw);
    EXPECT_FALSE(session.is_running());
}
#endif

TEST_F(PtyTest, ResizeAndTerminateAfterChildExitAreNoOps) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(0));
    EXPECT_EQ(session.wait(5000), 0);
    EXPECT_TRUE(session.poll_exit());

    session.resize(80, 24);
    session.terminate();
    session.kill();
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.wait(0), 0);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtyTest, WaitInfiniteInterruptedBySignalReportsTimeout) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());

    struct sigaction action{};
    action.sa_handler = pty_test_record_alarm;
    ::sigemptyset(&action.sa_mask);
    struct sigaction previous{};
    ASSERT_EQ(::sigaction(SIGALRM, &action, &previous), 0);

    const ::pthread_t main_thread = ::pthread_self();
    atomic<bool> stop{false};
    pty_test_alarm_seen = 0;
    thread signaler([&]() {
        while (!stop.load()) {
            this_thread::sleep_for(milliseconds(50));
            if (!stop.load()) {
                (void) ::pthread_kill(main_thread, SIGALRM);
            }
        }
    });
    const int code = session.wait(-1);
    stop.store(true);
    signaler.join();
    ::sigaction(SIGALRM, &previous, nullptr);

    EXPECT_EQ(code, -1);
    EXPECT_TRUE(pty_test_alarm_seen != 0);
    EXPECT_TRUE(session.is_running());
    session.kill();
    EXPECT_LT(session.wait(5000), 0);
}
#endif

TEST_F(PtyTest, IsRunningDetectsExitedChildBeforeWait) {
    pseudo_terminal session;
    session.open();
    session.start(shell_executable(), shell_exit_args(5));

    int attempts = 0;
    while (session.is_running() && attempts < 2500) {
        this_thread::sleep_for(milliseconds(2));
        ++attempts;
    }
    EXPECT_FALSE(session.is_running());
    EXPECT_EQ(session.exit_code(), 5);
    EXPECT_EQ(session.wait(0), 5);
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(PtyTest, IsRunningReportsFalseAfterExternalReap) {
    pseudo_terminal session;
    session.open();
    session.start(sleep_executable(), sleep_args());
    const native_id_type pid = session.process_id();
    ASSERT_GT(pid, 0);

    session.terminate();
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<::pid_t>(pid), &status, 0), static_cast<::pid_t>(pid));
    EXPECT_FALSE(session.is_running());
    EXPECT_FALSE(session.is_running());

    session.close();
    EXPECT_EQ(session.process_id(), static_cast<native_id_type>(0));
}
#endif
