#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/pseudo_terminal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
    session.start(shell_executable(), shell_env_args(), "", {"NEFORCE_PTY_TEST=pty-42"});

    const string collected = read_until(session, "pty-42");
    EXPECT_NE(collected.find("pty-42"), string::npos) << "collected=[" << collected.data() << "]";
    EXPECT_EQ(session.wait(5000), 0);
}

TEST_F(PtyTest, WorkDirectoryAppliesToTheChild) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const string work_dir = environment::get("TEMP");
    if (work_dir.empty()) {
        GTEST_SKIP() << "TEMP is not set";
    }
#else
    const string work_dir = "/tmp";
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
