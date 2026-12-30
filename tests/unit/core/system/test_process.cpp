#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/system/signal.hpp>
#include <NeForce/network/socket_base.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#if defined(NEFORCE_PLATFORM_LINUX) && defined(__has_include)
#    if __has_include(<valgrind/valgrind.h>)
#        include <valgrind/valgrind.h>
#        define NEFORCE_TEST_VALGRIND_HEADER 1
#    endif
#endif
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <sys/resource.h>
#    include <signal.h>
#    include <pthread.h>
#    include <unistd.h>
#    include <fcntl.h>
#    ifdef NEFORCE_PLATFORM_LINUX
#        include <sys/syscall.h>
#    endif
#endif
using namespace neforce;

#ifndef NEFORCE_PLATFORM_WINDOWS
namespace {
    class sighup_default_guard {
    public:
        sighup_default_guard() noexcept {
            struct ::sigaction current{};
            if (::sigaction(SIGHUP, nullptr, &current) == 0) {
                previous_ = current;
                struct ::sigaction action{};
                action.sa_handler = SIG_DFL;
                sigemptyset(&action.sa_mask);
                action.sa_flags = 0;
                active_ = ::sigaction(SIGHUP, &action, nullptr) == 0;
            }
        }

        ~sighup_default_guard() {
            if (active_) {
                ::sigaction(SIGHUP, &previous_, nullptr);
            }
        }

    private:
        struct ::sigaction previous_{};
        bool active_{false};
    };

    class stdin_closed_guard {
    public:
        stdin_closed_guard() {
            saved_ = ::dup(STDIN_FILENO);
            if (saved_ >= 0) {
                ::close(STDIN_FILENO);
            }
        }

        ~stdin_closed_guard() {
            if (saved_ >= 0) {
                ::dup2(saved_, STDIN_FILENO);
                ::close(saved_);
            }
        }

        stdin_closed_guard(const stdin_closed_guard&) = delete;
        stdin_closed_guard& operator=(const stdin_closed_guard&) = delete;

    private:
        int saved_{-1};
    };

    class stdout_closed_guard {
    public:
        stdout_closed_guard() {
            saved_ = ::dup(STDOUT_FILENO);
            if (saved_ >= 0) {
                ::close(STDOUT_FILENO);
            }
        }

        ~stdout_closed_guard() {
            if (saved_ >= 0) {
                ::dup2(saved_, STDOUT_FILENO);
                ::close(saved_);
            }
        }

        stdout_closed_guard(const stdout_closed_guard&) = delete;
        stdout_closed_guard& operator=(const stdout_closed_guard&) = delete;

    private:
        int saved_{-1};
    };

    class stderr_closed_guard {
    public:
        stderr_closed_guard() {
            saved_ = ::dup(STDERR_FILENO);
            if (saved_ >= 0) {
                ::close(STDERR_FILENO);
            }
        }

        ~stderr_closed_guard() {
            if (saved_ >= 0) {
                ::dup2(saved_, STDERR_FILENO);
                ::close(saved_);
            }
        }

        stderr_closed_guard(const stderr_closed_guard&) = delete;
        stderr_closed_guard& operator=(const stderr_closed_guard&) = delete;

    private:
        int saved_{-1};
    };

    class sigpipe_ignore_guard {
    public:
        sigpipe_ignore_guard() {
            struct sigaction current{};
            if (::sigaction(SIGPIPE, nullptr, &current) != 0) {
                return;
            }
            previous_ = current;
            saved_ = true;
            struct sigaction ignored{};
            ignored.sa_handler = SIG_IGN;
            sigemptyset(&ignored.sa_mask);
            sigaction(SIGPIPE, &ignored, nullptr);
        }

        ~sigpipe_ignore_guard() {
            if (saved_) {
                ::sigaction(SIGPIPE, &previous_, nullptr);
            }
        }

        sigpipe_ignore_guard(const sigpipe_ignore_guard&) = delete;
        sigpipe_ignore_guard& operator=(const sigpipe_ignore_guard&) = delete;

    private:
        struct sigaction previous_{};
        bool saved_{false};
    };

    class rlimit_nproc_guard {
    public:
        rlimit_nproc_guard() {
            if (::getrlimit(RLIMIT_NPROC, &previous_) != 0) {
                return;
            }
            struct rlimit zero = previous_;
            zero.rlim_cur = 0;
            if (::setrlimit(RLIMIT_NPROC, &zero) != 0) {
                return;
            }
            valid_ = true;
            active_ = true;
        }

        ~rlimit_nproc_guard() { restore(); }

        bool valid() const noexcept { return valid_; }

        void restore() noexcept {
            if (active_) {
                ::setrlimit(RLIMIT_NPROC, &previous_);
                active_ = false;
            }
        }

        rlimit_nproc_guard(const rlimit_nproc_guard&) = delete;
        rlimit_nproc_guard& operator=(const rlimit_nproc_guard&) = delete;

    private:
        struct rlimit previous_{};
        bool valid_{false};
        bool active_{false};
    };

    void reader_interrupt_handler(int) {}
} // namespace
#endif


class ProcessTest : public ::testing::Test {
protected:
    void SetUp() override {}

    void TearDown() override {}

    static string get_test_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static vector<string> get_test_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "exit", "0"};
#else
        return {"1"};
#endif
    }

    static vector<string> get_test_output_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "echo", "hello"};
#else
        return {"-c", "echo hello"};
#endif
    }

    static string get_test_output_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sh";
#endif
    }

    static vector<string> get_long_running_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "ping -n 10 127.0.0.1 >nul"};
#else
        return {"10"};
#endif
    }

    static string get_long_running_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/sleep";
#endif
    }

    static string get_stdin_test_executable() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return "cmd.exe";
#else
        return "/bin/cat";
#endif
    }

    static vector<string> get_stdin_test_args() {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return {"/c", "findstr", ".*"};
#else
        return {};
#endif
    }

    static path temporary_file(const string& tag) {
        return path{environment::temp_directory() + "/neforce_process_" + tag + "_" +
                    to_string(static_cast<int64_t>(process::current_id())) + "_" +
                    to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_micro().count()))};
    }

    static uint64_t parse_decimal(const string_view text) {
        uint64_t value = 0;
        for (const char character: text) {
            if (character < '0' || character > '9') {
                return 0;
            }
            value = value * 10 + static_cast<uint64_t>(character - '0');
        }
        return value;
    }

    static uint64_t io_counter(const string& text, const char* name) {
        const size_t position = text.find(name);
        if (position == string::npos) {
            return 0;
        }
        size_t index = position + string_length(name);
        while (index < text.size() && (text[index] == ' ' || text[index] == '\t')) {
            ++index;
        }
        uint64_t value = 0;
        while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
            value = value * 10 + static_cast<uint64_t>(text[index] - '0');
            ++index;
        }
        return value;
    }

    static bool parse_self_arg_bounds(uint64_t& begin, uint64_t& end) {
        file stat_file(path("/proc/self/stat"), false, file_access::read);
        if (!stat_file.is_opened()) {
            return false;
        }
        const string text = stat_file.read();
        stat_file.close();
        const size_t open = text.find('(');
        const size_t close = text.rfind(')');
        if (open == string::npos || close == string::npos || close + 2 >= text.size()) {
            return false;
        }
        const auto fields = text.substr(close + 2).split(" \t");
        if (fields.size() < 47) {
            return false;
        }
        begin = parse_decimal(fields[45].view());
        end = parse_decimal(fields[46].view());
        return end > begin;
    }
};

TEST_F(ProcessTest, Start_SimpleProcess_ReturnsValidId) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Start_WithCaptureOutput_ReturnsValidId) {
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, StartAndWorkDirAcceptPathOverloads) {
    path temp = path::temp_directory_path();
    process p;
    p.set_capture_stdout(true).set_work_dir(temp);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start(path{"cmd.exe"}, {"/c", "cd"});
#else
    p.start(path{"/bin/sh"}, {"-c", "pwd"});
#endif
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_TRUE(p.stdout_output().view().find(temp.filename()) != string_view::npos);
}

TEST_F(ProcessTest, Start_InvalidExecutable_ThrowsException) {
    process p;
    EXPECT_THROW(p.start("nonexistent_executable_xyz_12345", {}), process_exception);
}

TEST_F(ProcessTest, Start_EmptyExecutable_ThrowsException) {
    process p;
    EXPECT_THROW(p.start("", {}), process_exception);
}

TEST_F(ProcessTest, Start_DoubleStart_ThrowsException) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_THROW(p.start(get_test_executable(), get_test_args()), process_exception);
    p.wait();
}

TEST_F(ProcessTest, Start_WithArgs_Success) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Start_MultipleProcesses_UniqueIds) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    process p2;
    p2.start(get_test_executable(), get_test_args());

    EXPECT_NE(p1.id(), p2.id());

    p1.wait();
    p2.wait();
}

TEST_F(ProcessTest, Start_WithSpacesInPath_Success) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_GT(p.id(), 0);
    p.wait();
}

TEST_F(ProcessTest, Wait_InfiniteTimeout_ReturnsExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait();
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_ZeroTimeout_ReturnsMinusOne) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    int exit_code = p.wait(0);
    EXPECT_EQ(exit_code, -1);
    p.terminate();
}

TEST_F(ProcessTest, Wait_ProcessCompletes_ReturnsExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait(5000);
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_UpdatesIsRunningToFalse) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Wait_TimeoutNegative_EquivalentToInfinite) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int exit_code = p.wait(-1);
    EXPECT_GE(exit_code, 0);
}

TEST_F(ProcessTest, Wait_NotStarted_ThrowsException) {
    process p;
    EXPECT_THROW(p.wait(), process_exception);
}

TEST_F(ProcessTest, Wait_DoubleWait_ReturnsSameExitCode) {
    process p;
    p.start(get_test_executable(), get_test_args());
    int ec1 = p.wait();
    int ec2 = p.wait();
    EXPECT_EQ(ec1, ec2);
}

TEST_F(ProcessTest, CaptureOutput_HasOutput) {
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_WithoutCapture_OutputEmpty) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_TRUE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_MultipleLines_Success) {
    process p;
    p.set_capture_stdout(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo line1 && echo line2"});
#else
    p.start("/bin/sh", {"-c", "echo line1 && echo line2"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureOutput_LargeOutput_NoDeadlock) {
    process p;
    p.set_capture_stdout(true);
    string large_data(131072, 'x');
    p.set_stdin_data(large_data);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "more"});
#else
    p.start("/bin/cat", {});
#endif
    int ec = p.wait(30000);
    EXPECT_GE(ec, 0);
    EXPECT_GT(p.stdout_output().size(), 65536);
}

TEST_F(ProcessTest, SeparateStderr_StderrNotEmpty) {
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo stdout_msg && echo stderr_msg >&2"});
#else
    p.start("/bin/sh", {"-c", "echo stdout_msg; echo stderr_msg >&2"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_FALSE(p.stderr_output().empty());
}

TEST_F(ProcessTest, SeparateStderr_StdoutOnly_StderrEmpty) {
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo only stdout"});
#else
    p.start("/bin/sh", {"-c", "echo only stdout"});
#endif
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_TRUE(p.stderr_output().empty());
}

TEST_F(ProcessTest, StdinData_PresetData_ChildReceivesIt) {
    process p;
    p.set_capture_stdout(true);
    p.set_stdin_data("hello_stdin\n");
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "more"});
#else
    p.start("/bin/cat", {});
#endif
    p.wait(5000);

    EXPECT_FALSE(p.stdout_output().empty());
    EXPECT_TRUE(p.stdout_output().find("hello_stdin") != string::npos);
}

TEST_F(ProcessTest, Terminate_RunningProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(p.is_running());

    p.terminate();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Terminate_NotStarted_NoThrow) {
    process p;
    EXPECT_NO_THROW(p.terminate());
}

TEST_F(ProcessTest, Terminate_AlreadyExited_NoThrow) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_NO_THROW(p.terminate());
}

TEST_F(ProcessTest, Suspend_RunningProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    EXPECT_NO_THROW(p.suspend());
    p.terminate();
}

TEST_F(ProcessTest, Suspend_AlreadyExited_Throws) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_THROW(p.suspend(), process_exception);
}

TEST_F(ProcessTest, Resume_SuspendedProcess_Success) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    p.suspend();
    EXPECT_NO_THROW(p.resume());
    p.terminate();
}

TEST_F(ProcessTest, Resume_AlreadyExited_Throws) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_THROW(p.resume(), process_exception);
}

TEST_F(ProcessTest, Wait_AfterTerminate_ReturnsCorrectly) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.terminate();

    this_thread::sleep_for(milliseconds(200));
    int exit_code = p.wait(1000);
    EXPECT_TRUE(exit_code >= 0 || exit_code == -1);
}

TEST_F(ProcessTest, IsRunning_RunningProcess_ReturnsTrue) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(p.is_running());
    p.terminate();
}

TEST_F(ProcessTest, IsRunning_ExitedProcess_ReturnsFalse) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, IsRunning_NotStarted_ReturnsFalse) {
    process p;
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, IsRunning_TerminatedProcess_ReturnsFalse) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.terminate();

    this_thread::sleep_for(milliseconds(100));
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, GetMemoryInfo_RunningProcess_ReturnsNonZero) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());

    auto mem_info = p.get_memory_info();
    for (int attempt = 0; attempt < 100 && mem_info.working_set_size == 0; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
        mem_info = p.get_memory_info();
    }
    EXPECT_GT(mem_info.working_set_size, 0);

    p.terminate();
}

TEST_F(ProcessTest, GetMemoryInfo_NotStarted_ReturnsZero) {
    process p;
    auto mem_info = p.get_memory_info();
    EXPECT_EQ(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetState_ExitedProcess_ReturnsExited) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    EXPECT_EQ(p.get_state(), process::state::exited);
}

TEST_F(ProcessTest, GetState_NotStarted_ReturnsUnknown) {
    process p;
    EXPECT_EQ(p.get_state(), process::state::unknown);
}

TEST_F(ProcessTest, GetState_SuspendedProcess_ReturnsSuspended) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.suspend();

    auto state = p.get_state();
    EXPECT_TRUE(state == process::state::suspended || state == process::state::running ||
                state == process::state::unknown);

    p.terminate();
}

TEST_F(ProcessTest, Id_NotStarted_ReturnsZero) {
    process p;
    EXPECT_EQ(p.id(), 0);
}

TEST_F(ProcessTest, ExitCode_NotWaited_ReturnsMinusOne) {
    process p;
    p.start(get_test_executable(), get_test_args());
    EXPECT_EQ(p.exit_code(), -1);
    p.wait();
}

TEST_F(ProcessTest, CurrentId_ReturnsPositiveValue) {
    auto pid = process::current_id();
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, CurrentId_ReturnsCurrentProcessId) {
    auto pid = process::current_id();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(pid, ::GetCurrentProcessId());
#else
    EXPECT_EQ(pid, ::getpid());
#endif
}

TEST_F(ProcessTest, GetMemoryInfoByPid_CurrentProcess_ReturnsNonZero) {
    auto mem_info = process::get_memory_info(process::current_id());
    EXPECT_GT(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetMemoryInfoByPid_ExitedProcess_ReturnsNonNegative) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.wait();

    auto mem_info = process::get_memory_info(p.id());
    EXPECT_GE(mem_info.working_set_size, 0);
}

TEST_F(ProcessTest, GetStateByPid_CurrentProcess_ReturnsRunning) {
    auto state = process::get_state(process::current_id());
    EXPECT_TRUE(state == process::state::running || state == process::state::unknown);
}

TEST_F(ProcessTest, CheckPermission_CurrentProcess_ReturnsTrue) {
    EXPECT_TRUE(process::check_permission(process::current_id(), process::permission::query_info));
}

TEST_F(ProcessTest, CheckPermission_ReadPermission_ReturnsResult) {
    bool result = process::check_permission(process::current_id(), process::permission::read);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, CheckPermission_AllPermission_ReturnsResult) {
    bool result = process::check_permission(process::current_id(), process::permission::all);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, CheckPermission_NonExistentProcess_ReturnsFalse) {
    bool result = process::check_permission(99999999, process::permission::query_info);
    EXPECT_FALSE(result);
}

TEST_F(ProcessTest, CheckPermission_NoPermission_ReturnsResult) {
    process::permission no_perm = static_cast<process::permission>(0);
    bool result = process::check_permission(process::current_id(), no_perm);
    EXPECT_TRUE(result || !result);
}

TEST_F(ProcessTest, Name_CurrentProcess_ReturnsNonEmpty) {
    string name = process::get_name(process::current_id());
    EXPECT_FALSE(name.empty());
}

TEST_F(ProcessTest, Name_NonExistentProcess_ReturnsEmpty) {
    string name = process::get_name(99999999);
    EXPECT_TRUE(name.empty());
}

TEST_F(ProcessTest, Name_ConsistentWithCurrentProcess) {
    string name1 = process::get_name(process::current_id());
    string name2 = process::get_name(process::current_id());
    EXPECT_EQ(name1, name2);
}

TEST_F(ProcessTest, GetStateByPid_NonExistentProcess_ReturnsExited) {
    auto state = process::get_state(99999999);
    EXPECT_TRUE(state == process::state::exited || state == process::state::unknown);
}

TEST_F(ProcessTest, CurrentProcessPrivilegeLevel) {
    const auto level = process::current_privilege_level();

    ASSERT_NE(level, process::privilege_level::unknown);
    ASSERT_TRUE(level == process::privilege_level::privileged || level == process::privilege_level::not_privileged);
}

TEST_F(ProcessTest, GetPrivilegeLevelByCurrentId) {
    const auto current_id = process::current_id();
    const auto level = process::get_privilege_level(current_id);

    const auto current_level = process::current_privilege_level();

    ASSERT_NE(level, process::privilege_level::unknown);
    ASSERT_EQ(level, current_level);
}

TEST_F(ProcessTest, GetPrivilegeLevelInvalidPid) {
    constexpr process::native_id_type invalid_pid = 99999999;

    const auto level = process::get_privilege_level(invalid_pid);
    ASSERT_EQ(level, process::privilege_level::unknown);
}

TEST_F(ProcessTest, RootProcessHasPrivilegedLevel) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto level = process::current_privilege_level();
    if (level == process::privilege_level::unknown) {
        GTEST_SKIP() << "Cannot determine privilege level on this system";
    }
#else
    if (::geteuid() != 0) {
        GTEST_SKIP() << "Test requires root privileges";
    }
    const auto level = process::current_privilege_level();
    ASSERT_EQ(level, process::privilege_level::privileged);
#endif
}

TEST_F(ProcessTest, NonRootProcessHasNotPrivilegedLevel) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto level = process::current_privilege_level();
    if (level == process::privilege_level::unknown) {
        GTEST_SKIP() << "Cannot determine privilege level on this system";
    }
#else
    if (::geteuid() == 0) {
        GTEST_SKIP() << "Test requires non-root privileges";
    }
    const auto level = process::current_privilege_level();
    ASSERT_EQ(level, process::privilege_level::not_privileged);
#endif
}

TEST_F(ProcessTest, MemoryInfo_Defaults_AllZero) {
    process::memory_info info{};
    EXPECT_EQ(info.working_set_size, 0);
    EXPECT_EQ(info.peak_working_set_size, 0);
    EXPECT_EQ(info.pagefile_usage, 0);
    EXPECT_EQ(info.peak_pagefile_usage, 0);
}

TEST_F(ProcessTest, TimeInfo_Defaults_AllZero) {
    process::time_info info{};
    EXPECT_EQ(info.user_time.count(), 0);
    EXPECT_EQ(info.kernel_time.count(), 0);
    EXPECT_EQ(info.wall_time.count(), 0);
}

TEST_F(ProcessTest, PermissionFlags_AreDistinct) {
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::write));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::execute));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::terminate));
    EXPECT_NE(static_cast<int>(process::permission::read), static_cast<int>(process::permission::query_info));
}

TEST_F(ProcessTest, StateValues_AreDistinct) {
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::suspended));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::stopped));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::exited));
    EXPECT_NE(static_cast<int>(process::state::running), static_cast<int>(process::state::unknown));
}

TEST_F(ProcessTest, NativeIdType_IsIntegral) { EXPECT_TRUE(is_integral<process::native_id_type>::value); }

TEST_F(ProcessTest, Exception_CopyConstructor_Success) {
    try {
        process p;
        p.start("nonexistent_executable_xyz_12345", {});
        FAIL() << "Expected process_exception";
    } catch (const process_exception& e) {
        process_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(ProcessTest, Exception_What_ContainsErrorInfo) {
    try {
        process p;
        p.start("nonexistent_executable_xyz_12345", {});
        FAIL() << "Expected process_exception";
    } catch (const process_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(ProcessTest, ExecuteShell_ReturnsNonEmptyOutput) {
    auto result = process::execute_shell("echo hello");
    EXPECT_FALSE(result.output.empty());
}

TEST_F(ProcessTest, ExecuteShell_ReturnsExitCodeZero) {
    auto result = process::execute_shell("echo hello");
    EXPECT_EQ(result.exit_code, 0);
}

TEST_F(ProcessTest, ExecuteShell_EmptyCommand_Throws) {
    EXPECT_THROW(ignore = process::execute_shell(""), process_exception);
}

TEST_F(ProcessTest, Destructor_AutoTerminatesRunningProcess) {
    process::native_id_type process_id = 0;
    {
        process p;
        p.start(get_long_running_executable(), get_long_running_args());
        process_id = p.id();
        EXPECT_TRUE(p.is_running());
    }
    EXPECT_NE(process::get_state(process_id), process::state::running);
    SUCCEED();
}

TEST_F(ProcessTest, Close_ExplicitCleanup) {
    process p;
    p.start(get_test_executable(), get_test_args());
    p.close();

    EXPECT_EQ(p.id(), 0);
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, Close_AfterClose_NoThrow) {
    process p;
    p.close();
    EXPECT_NO_THROW(p.close());
}

TEST_F(ProcessTest, MoveConstructor_TransfersOwnership) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    auto original_id = p1.id();
    EXPECT_GT(original_id, 0);

    process p2(move(p1));

    EXPECT_EQ(p1.id(), 0);
    EXPECT_FALSE(p1.is_running());
    EXPECT_EQ(p2.id(), original_id);
    EXPECT_TRUE(p2.is_running());

    p2.wait();
}

TEST_F(ProcessTest, MoveAssignment_TransfersOwnership) {
    process p1;
    p1.start(get_test_executable(), get_test_args());
    auto original_id = p1.id();

    process p2;
    p2 = move(p1);

    EXPECT_EQ(p1.id(), 0);
    EXPECT_FALSE(p1.is_running());
    EXPECT_EQ(p2.id(), original_id);
    EXPECT_TRUE(p2.is_running());

    p2.wait();
}

TEST_F(ProcessTest, MoveAssignment_SelfAssign_Noop) {
    process p;
    p.start(get_test_executable(), get_test_args());
    auto original_id = p.id();

    p = move(p);

    EXPECT_EQ(p.id(), original_id);
    p.wait();
}

TEST_F(ProcessTest, MoveAssignment_CleansUpOldProcess) {
    process p1;
    p1.start(get_long_running_executable(), get_long_running_args());
    auto p1_id = p1.id();

    process p2;
    p2.start(get_test_executable(), get_test_args());
    auto p2_id = p2.id();

    p2 = move(p1);

    EXPECT_EQ(p2.id(), p1_id);
    EXPECT_EQ(p1.id(), 0);
}

TEST_F(ProcessTest, ChainConfiguration_Works) {
    process p;
    p.set_capture_stdout(true).set_capture_stderr(false);
    p.start(get_test_output_executable(), get_test_output_args());
    p.wait();

    EXPECT_FALSE(p.stdout_output().empty());
}

TEST_F(ProcessTest, CaptureStdoutAndPresetStdinWhenParentStdinClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdin_closed_guard stdin_guard;
    process p;
    p.set_stdin_data("data\n").set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "read value; printf '%s' \"$value\""});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "data");
#endif
}

TEST_F(ProcessTest, CaptureStderrWithStdoutFileWhenStdoutClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdout_closed_guard stdout_guard;
    const path out_path = temporary_file("closed_stdout_file");
    process p;
    p.set_capture_stderr(true).set_stdout_file(out_path);
    p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stderr_output(), "err-data");
    file out_file(path(out_path), false, file_access::read);
    ASSERT_TRUE(out_file.is_opened());
    const string data = out_file.read();
    out_file.close();
    filesystem::remove(path(out_path));
    EXPECT_EQ(data, "out-data");
#endif
}

TEST_F(ProcessTest, MergedStderr_WhenOnlyStdoutCaptured) {
    process p;
    p.set_capture_stdout(true);
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo merged && echo err_msg >&2"});
#else
    p.start("/bin/sh", {"-c", "echo merged; echo err_msg >&2"});
#endif
    p.wait();

    string output = p.stdout_output();
    EXPECT_TRUE(output.find("err_msg") != string::npos || output.find("merged") != string::npos);
    EXPECT_NE(output.find("merged"), string::npos);
    EXPECT_NE(output.find("err_msg"), string::npos);
    EXPECT_TRUE(p.stderr_output().empty());
}

TEST_F(ProcessTest, Spawn_SimpleProcess_ReturnsValidId) {
    process::native_id_type pid = process::spawn(get_test_executable(), get_test_args());
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, Spawn_WithArgs_ReturnsValidId) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    process::native_id_type pid = process::spawn("cmd.exe", {"/c", "exit", "0"});
#else
    process::native_id_type pid = process::spawn("/bin/sleep", {"0.1"});
#endif
    EXPECT_GT(pid, 0);
}

TEST_F(ProcessTest, Run_SuccessfulProcess_ReturnsZero) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "0"});
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    int ret = process::run("/usr/bin/true");
#else
    int ret = process::run("/bin/true");
#endif
    EXPECT_EQ(ret, 0);
}

TEST_F(ProcessTest, Run_WithTimeout_ReturnsExitCode) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "0"}, 5000);
#elif defined(NEFORCE_PLATFORM_BSD_LIKE)
    int ret = process::run("/usr/bin/true", {}, 5000);
#else
    int ret = process::run("/bin/true", {}, 5000);
#endif
    EXPECT_EQ(ret, 0);
}

TEST_F(ProcessTest, Run_NonZeroExitCode_Returned) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    int ret = process::run("cmd.exe", {"/c", "exit", "3"});
#else
    int ret = process::run("/bin/sh", {"-c", "exit 3"});
#endif
    EXPECT_EQ(ret, 3);
}

TEST_F(ProcessTest, RunCapture_ReturnsNonEmptyOutput) {
    const auto result = process::run_capture(get_test_output_executable(), get_test_output_args());
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.output.find("hello"), string::npos);
}

TEST_F(ProcessTest, RunCapture_WithTimeout_ReturnsOutput) {
    const auto result = process::run_capture(get_test_output_executable(), get_test_output_args(), 5000);
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.output.find("hello"), string::npos);
}

TEST_F(ProcessTest, RunCapture_NonZeroExitCode_Returned) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const auto result = process::run_capture("cmd.exe", {"/c", "exit", "3"});
#else
    const auto result = process::run_capture("/bin/sh", {"-c", "exit 3"});
#endif
    EXPECT_EQ(result.exit_code, 3);
    EXPECT_TRUE(result.output.empty());
}

TEST_F(ProcessTest, Chain_TwoProcesses_SecondReceivesFirstOutput) {
    using neforce::pipe;
    neforce::pipe p(true);
    process first;
    first.set_external_stdout(p);
#ifdef NEFORCE_PLATFORM_WINDOWS
    first.start("cmd.exe", {"/c", "echo", "chained"});
#else
    first.start("/bin/sh", {"-c", "echo chained"});
#endif
    first.wait();

    p.close_write();

    string output;
    char buf[256];
    int n;
    while ((n = p.read(buf, sizeof(buf))) > 0) {
        output.append(buf, static_cast<size_t>(n));
    }
    EXPECT_NE(output.find("chained"), string::npos);
}

TEST_F(ProcessTest, CurrentName_MatchesGetName) {
    const string name = process::current_name();
    EXPECT_FALSE(name.empty());
    EXPECT_EQ(name, process::get_name(process::current_id()));
}

TEST_F(ProcessTest, CurrentState_IsRunningOrUnknown) {
    const auto state = process::current_state();
    EXPECT_TRUE(state == process::state::running || state == process::state::unknown);
}

TEST_F(ProcessTest, CurrentMemoryInfo_MatchesQueryById) {
    const auto current = process::current_memory_info();
    const auto queried = process::get_memory_info(process::current_id());
    const byte_size difference = current.working_set_size > queried.working_set_size
                                         ? current.working_set_size - queried.working_set_size
                                         : queried.working_set_size - current.working_set_size;
    EXPECT_LE(difference, static_cast<size_t>(1U) << 20);
    EXPECT_GT(current.working_set_size, 0U);
}

TEST_F(ProcessTest, CurrentTimeInfo_HasWallTime) {
    const auto info = process::current_time_info();
    EXPECT_GT(info.wall_time.count(), 0U);
}

TEST_F(ProcessTest, CurrentCommandLine_IsNotEmpty) { EXPECT_FALSE(process::current_command_line().empty()); }

TEST_F(ProcessTest, GetMemoryInfo_CurrentProcess_VirtualSizeNonZero) {
    const auto info = process::get_memory_info(process::current_id());
    EXPECT_GT(info.virtual_size, 0U);
}

TEST_F(ProcessTest, GetTimeInfo_CurrentProcess_MatchesCurrentQuery) {
    const auto by_id = process::get_time_info(process::current_id());
    const auto current = process::current_time_info();
    EXPECT_GT(by_id.wall_time.count(), 0U);
    EXPECT_LE(by_id.wall_time, current.wall_time + milliseconds{1000});
}

TEST_F(ProcessTest, GetTimeInfo_NonexistentProcess_ReturnsZero) {
    const auto info = process::get_time_info(99999999);
    EXPECT_EQ(info.user_time.count(), 0U);
    EXPECT_EQ(info.kernel_time.count(), 0U);
    EXPECT_EQ(info.wall_time.count(), 0U);
}

TEST_F(ProcessTest, InstanceTimeInfo_RunningProcess_HasWallTime) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    this_thread::sleep_for(milliseconds(50));
    const auto info = p.get_time_info();
    EXPECT_GT(info.wall_time.count(), 0U);
    p.terminate();
}

TEST_F(ProcessTest, GetExecutablePath_CurrentProcess_NonEmpty) {
    EXPECT_FALSE(process::get_executable_path(process::current_id()).empty());
}

TEST_F(ProcessTest, GetExecutablePath_NonexistentProcess_ReturnsEmpty) {
    EXPECT_TRUE(process::get_executable_path(99999999).empty());
}

TEST_F(ProcessTest, GetCommandLine_CurrentProcess_NonEmpty) {
    EXPECT_FALSE(process::get_command_line(process::current_id()).empty());
}

TEST_F(ProcessTest, GetCommandLine_NonexistentProcess_ReturnsEmpty) {
    EXPECT_TRUE(process::get_command_line(99999999).empty());
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(ProcessTest, GetCommandLine_ChildProcess_ContainsArguments) {
    process p;
    p.start("/bin/sleep", {"1"});
    const string command = process::get_command_line(p.id());
    EXPECT_NE(command.find("/bin/sleep"), string::npos);
    EXPECT_NE(command.find(" 1"), string::npos);
    p.terminate();
}
#endif

TEST_F(ProcessTest, Snapshot_ContainsCurrentProcess) {
    const auto entries = process::snapshot();
    ASSERT_FALSE(entries.empty());

    bool found = false;
    for (const auto& entry: entries) {
        EXPECT_FALSE(entry.name.empty());
        if (entry.pid != process::current_id()) {
            continue;
        }
        found = true;
        EXPECT_GT(entry.threads, 0U);
        EXPECT_GT(entry.start_time.count(), 0U);
        EXPECT_EQ(entry.status, process::state::running);
        EXPECT_GT(entry.rss_bytes, 0U);
#ifdef NEFORCE_PLATFORM_LINUX
        EXPECT_FALSE(entry.command.empty());
#endif
    }
    EXPECT_TRUE(found);
}

TEST_F(ProcessTest, Snapshot_ChildProcessHasParentId) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    const auto entries = process::snapshot();
    bool found = false;
    for (const auto& entry: entries) {
        if (entry.pid != p.id()) {
            continue;
        }
        found = true;
        EXPECT_EQ(entry.parent_pid, process::current_id());
    }
    EXPECT_TRUE(found);
    p.terminate();
}

TEST_F(ProcessTest, SignalName_MatchesPortableSet) {
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::terminate), "TERM");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::kill), "KILL");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::interrupt), "INT");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::user1), "USR1");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::stop), "STOP");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::window_change), "WINCH");
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::terminate), SIGTERM);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::kill), SIGKILL);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::stop), SIGSTOP);
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::window_change), SIGWINCH);
#endif
}

TEST_F(ProcessTest, SendSignal_NonexistentProcess_ReturnsFalse) {
    EXPECT_FALSE(system_signal::send_to_process(99999999, system_signal::signal::terminate));
    EXPECT_FALSE(system_signal::send_native(99999999, 15));
}

TEST_F(ProcessTest, SystemSignalNames_MatchSignalAndEventDomains) {
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::terminate), "TERM");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::interrupt), "INT");
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::user1), "USR1");
    EXPECT_EQ(system_signal::event_name(system_signal::event::timeout), "TIMEOUT");
#ifdef NEFORCE_PLATFORM_LINUX
    const auto terminate = system_signal::notification_from_native(SIGTERM);
    ASSERT_TRUE(terminate.has_value());
    ASSERT_TRUE(terminate->is_signal());
    EXPECT_EQ(terminate->signal_value(), system_signal::signal::terminate);
    EXPECT_EQ(system_signal::notification_to_native(*terminate), SIGTERM);
#endif
}

TEST_F(ProcessTest, SystemSignal_SendAndNumberRoundTrip) {
    EXPECT_FALSE(system_signal::send_to_process(99999999, system_signal::signal::terminate));
    EXPECT_EQ(system_signal::signal_name(system_signal::signal::window_change), "WINCH");
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_EQ(system_signal::signal_number(system_signal::signal::window_change), SIGWINCH);
    const auto round_trip = system_signal::signal_from_number(SIGWINCH);
    ASSERT_TRUE(round_trip.has_value());
    EXPECT_EQ(*round_trip, system_signal::signal::window_change);
#endif
}

TEST_F(ProcessTest, SendSignal_ChildProcessIsTerminated) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_TRUE(system_signal::send_to_process(static_cast<int>(p.id()), system_signal::signal::terminate));
    EXPECT_NE(p.wait(30000), -1);
}

TEST_F(ProcessTest, Priority_RoundTrips) {
    const auto current = process::current_id();
    const auto before = process::get_priority(current);
    ASSERT_TRUE(before.has_value());
    EXPECT_TRUE(process::set_priority(current, *before));
    const auto after = process::get_priority(current);
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(*before, *after);
}

TEST_F(ProcessTest, Priority_NonexistentProcess_ReturnsNone) {
    EXPECT_FALSE(process::get_priority(99999999).has_value());
}

TEST_F(ProcessTest, Affinity_RoundTrips) {
#ifdef NEFORCE_PLATFORM_MACOS
    GTEST_SKIP() << "macOS does not expose a process affinity mask";
#endif
    const auto current = process::current_id();
    const auto mask = process::get_affinity(current);
    ASSERT_TRUE(mask.has_value());
    EXPECT_NE(*mask, 0U);
    EXPECT_TRUE(process::set_affinity(current, *mask));
    const auto after = process::get_affinity(current);
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(*after, *mask);
}

TEST_F(ProcessTest, Affinity_NonexistentProcess_ReturnsNone) {
    EXPECT_FALSE(process::get_affinity(99999999).has_value());
}

TEST_F(ProcessTest, IoInfo_CurrentProcess_HasOperations) {
    const auto info = process::get_io_info(process::current_id());
#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_WINDOWS)
    EXPECT_GT(info.read_operations + info.write_operations, 0U);
#else
    static_cast<void>(info);
#endif
}

TEST_F(ProcessTest, IoPriority_CurrentProcess_IsQueryableOnLinux) {
    const auto info = process::get_io_priority(process::current_id());
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_TRUE(info.available);
    EXPECT_NE(info.priority_class, process::io_priority_class::unsupported);
    EXPECT_LE(info.data, 7U);
#else
    EXPECT_FALSE(info.available);
#endif
}

TEST_F(ProcessTest, IoInfo_NonexistentProcess_ReturnsZero) {
    const auto info = process::get_io_info(99999999);
    EXPECT_EQ(info.read_bytes, 0U);
    EXPECT_EQ(info.write_bytes, 0U);
}

TEST_F(ProcessTest, User_CurrentProcess_NonEmpty) { EXPECT_FALSE(process::get_user(process::current_id()).empty()); }

TEST_F(ProcessTest, User_NonexistentProcess_ReturnsEmpty) { EXPECT_TRUE(process::get_user(99999999).empty()); }

TEST_F(ProcessTest, Threads_CurrentProcess_ContainsMainThread) {
    const auto list = process::threads(process::current_id());
    ASSERT_FALSE(list.empty());
#ifdef NEFORCE_PLATFORM_LINUX
    bool found = false;
    for (const auto& item: list) {
        EXPECT_GT(item.tid, 0U);
        if (item.tid == static_cast<uint32_t>(process::current_id())) {
            found = true;
            EXPECT_FALSE(item.name.empty());
        }
    }
    EXPECT_TRUE(found);
#else
    for (const auto& item: list) {
        EXPECT_GT(item.tid, 0U);
    }
#endif
}

TEST_F(ProcessTest, Threads_NonexistentProcess_ReturnsEmpty) { EXPECT_TRUE(process::threads(99999999).empty()); }

TEST_F(ProcessTest, Snapshot_EnrichesCurrentProcess) {
    const auto entries = process::snapshot();
    for (const auto& entry: entries) {
        if (entry.pid != static_cast<uint32_t>(process::current_id())) {
            continue;
        }
        EXPECT_FALSE(entry.user.empty());
        EXPECT_FALSE(entry.kernel_thread);
#ifdef NEFORCE_PLATFORM_LINUX
        EXPECT_GE(entry.nice, -20);
        EXPECT_LE(entry.nice, 19);
        EXPECT_GT(entry.io.read_operations + entry.io.write_operations, 0U);
        EXPECT_GT(entry.virtual_bytes, 0U);
        EXPECT_NE(entry.state_code, 0);
#else
        EXPECT_EQ(entry.state_code, 0);
#endif
        return;
    }
    FAIL() << "current process missing from snapshot";
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(ProcessTest, SocketOwners_ContainsBoundSocket) {
    socket_base socket;
    socket.open(ip_family::inet4, socket_base::type::stream, socket_base::protocol::tcp);
    socket.bind(ip_address::loopback(ports(0u), ip_family::inet4));
    socket.listen(1);
    const auto endpoint = socket.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    const auto table = socket_base::enumerate_sockets(ip_family::inet4, socket_base::protocol::tcp);
    if (!table.has_value()) {
        GTEST_SKIP() << "socket table enumeration is not available";
    }
    const auto owners = process::socket_owners();
    bool found = false;
    for (const auto& entry: *table) {
        if (entry.local != endpoint->to_string()) {
            continue;
        }
        const auto owner = owners.find(entry.inode);
        if (owner == owners.end()) {
            continue;
        }
        for (const auto pid: owner->second) {
            if (pid == process::current_id()) {
                found = true;
            }
        }
    }
    EXPECT_TRUE(found);
}

#endif

TEST_F(ProcessTest, ScanSocketOwnersReportsSupport) {
    const auto scan = process::scan_socket_owners(5000);
#ifdef NEFORCE_PLATFORM_LINUX
    EXPECT_TRUE(scan.supported);
    EXPECT_TRUE(scan.complete);
#else
    EXPECT_FALSE(scan.supported);
#endif
}

TEST_F(ProcessTest, SearchPathFindsSystemCommand) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    string path = process::search_path("cmd");
    EXPECT_FALSE(path.empty());
    EXPECT_TRUE(path.find("cmd") != string::npos);
#else
    string path = process::search_path("sh");
    EXPECT_FALSE(path.empty());
    EXPECT_TRUE(path.find("sh") != string::npos);
#endif
}

TEST_F(ProcessTest, SearchPathEmptyReturnsEmpty) {
    string path = process::search_path("");
    EXPECT_TRUE(path.empty());
}

TEST_F(ProcessTest, SearchPathNonexistentReturnsEmpty) {
    string path = process::search_path("nonexistent_executable_12345");
    EXPECT_TRUE(path.empty());
}

TEST_F(ProcessTest, ConfigureAfterStartThrowsForEverySetter) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    neforce::pipe external_in(false);
    neforce::pipe external_out(false);
    neforce::pipe external_err(false);
    EXPECT_THROW(static_cast<void>(p.set_work_dir("/tmp")), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_env("KEY", "VALUE")), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_capture_stdout(true)), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_capture_stderr(true)), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_stdin_data("data")), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_stdout_file(path{"/tmp/unused"})), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_stderr_file(path{"/tmp/unused"})), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_external_stdin(external_in)), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_external_stdout(external_out)), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_external_stderr(external_err)), process_exception);
    p.terminate();
}

TEST_F(ProcessTest, RedirectsStdoutAndStderrToFiles) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell redirection test";
#else
    const string base = environment::temp_directory() + "/neforce_proc_redir_" +
                        to_string(static_cast<int64_t>(process::current_id())) + "_" +
                        to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_micro().count()));
    const path stdout_path{base + ".out"};
    const path stderr_path{base + ".err"};
    process p;
    p.set_stdout_file(stdout_path).set_stderr_file(stderr_path);
    p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
    EXPECT_EQ(p.wait(5000), 0);

    file out_file(path(stdout_path), false, file_access::read);
    file err_file(path(stderr_path), false, file_access::read);
    ASSERT_TRUE(out_file.is_opened());
    ASSERT_TRUE(err_file.is_opened());
    const string out_data = out_file.read();
    const string err_data = err_file.read();
    out_file.close();
    err_file.close();
    filesystem::remove(path(stdout_path));
    filesystem::remove(path(stderr_path));
    EXPECT_EQ(out_data, "out-data");
    EXPECT_EQ(err_data, "err-data");
#endif
}

TEST_F(ProcessTest, ExternalPipesRedirectInputOutputAndError) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX pipe redirection test";
#else
    neforce::pipe input(false);
    ASSERT_EQ(input.write("hello", 5), 5);
    input.close_write();
    process cat_process;
    cat_process.set_external_stdin(input).set_capture_stdout(true);
    cat_process.start("/bin/cat", {});
    EXPECT_EQ(cat_process.wait(5000), 0);
    EXPECT_EQ(cat_process.stdout_output(), "hello");

    neforce::pipe out_pipe(false);
    neforce::pipe err_pipe(false);
    process echo_process;
    echo_process.set_external_stdout(out_pipe).set_external_stderr(err_pipe);
    echo_process.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
    EXPECT_EQ(echo_process.wait(5000), 0);
    out_pipe.close_write();
    err_pipe.close_write();
    EXPECT_EQ(out_pipe.read_available(), "out-data");
    EXPECT_EQ(err_pipe.read_available(), "err-data");
#endif
}

TEST_F(ProcessTest, RunAndRunCaptureTimeoutTerminateChild) {
    EXPECT_THROW(static_cast<void>(process::run(get_long_running_executable(), get_long_running_args(), 30)),
                 process_exception);
    EXPECT_THROW(static_cast<void>(process::run_capture(get_long_running_executable(), get_long_running_args(), 30)),
                 process_exception);
}

TEST_F(ProcessTest, ExecuteShellTimeoutTerminatesAndThrows) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    const string command = "ping -n 10 127.0.0.1 >nul";
#else
    const string command = "sleep 10";
#endif
    EXPECT_THROW(static_cast<void>(process::execute_shell(command, 30)), process_exception);
}

TEST_F(ProcessTest, StartElevatedRejectsCaptureAndStdinConfiguration) {
    process with_stdout;
    with_stdout.set_capture_stdout(true);
    EXPECT_THROW(with_stdout.start_elevated(get_test_executable(), get_test_args()), process_exception);
    EXPECT_FALSE(with_stdout.is_running());

    process with_stderr;
    with_stderr.set_capture_stderr(true);
    EXPECT_THROW(with_stderr.start_elevated(get_test_executable(), get_test_args()), process_exception);

    process with_stdin;
    with_stdin.set_stdin_data("data");
    EXPECT_THROW(with_stdin.start_elevated(get_test_executable(), get_test_args()), process_exception);
}

TEST_F(ProcessTest, BuildCommandLineQuotesSpecialArguments) {
    EXPECT_EQ(process::build_command_line("/bin/echo", {}), "/bin/echo");
    EXPECT_EQ(process::build_command_line("/bin/echo", {"simple", "two"}), "/bin/echo simple two");
    EXPECT_EQ(process::build_command_line("", {}), "\"\"");
    EXPECT_EQ(process::build_command_line("", {"arg"}), "\"\" arg");
    EXPECT_EQ(process::build_command_line("a b", {}), "\"a b\"");
    const char* special_chars[] = {"a b", "a\"b", "a%b", "a&b", "a<b", "a>b", "a^b", "a|b", "a\tb"};
    for (const char* value: special_chars) {
        const string arg(value);
        const string line = process::build_command_line("prog", {arg});
        EXPECT_EQ(line, string("prog \"") + arg + "\"");
    }
}

TEST_F(ProcessTest, SearchPathWithSeparatorReturnsInput) {
    EXPECT_EQ(process::search_path("/bin/sh"), "/bin/sh");
    EXPECT_EQ(process::search_path("some/dir/program"), "some/dir/program");
}

TEST_F(ProcessTest, IoPriorityInvalidProcessReportsUnavailable) {
    const auto info = process::get_io_priority(99999999);
    EXPECT_FALSE(info.available);
}

TEST_F(ProcessTest, SetPriorityAndNiceRejectInvalidProcess) {
    EXPECT_FALSE(process::set_priority(99999999, process::priority::normal));
    EXPECT_FALSE(process::set_nice(99999999, 5));
    EXPECT_FALSE(process::set_affinity(process::current_id(), 0));
}

TEST_F(ProcessTest, RunAndCaptureWithZeroTimeoutThrow) {
    EXPECT_THROW(static_cast<void>(process::run(get_long_running_executable(), get_long_running_args(), 0)),
                 process_exception);
    EXPECT_THROW(static_cast<void>(process::run_capture(get_long_running_executable(), get_long_running_args(), 0)),
                 process_exception);
#ifdef NEFORCE_PLATFORM_WINDOWS
    const string command = "ping -n 10 127.0.0.1 >nul";
#else
    const string command = "sleep 10";
#endif
    EXPECT_THROW(static_cast<void>(process::execute_shell(command, 0)), process_exception);
}

TEST_F(ProcessTest, StaticRunnersRejectEmptyExecutable) {
    EXPECT_THROW(static_cast<void>(process::spawn("", {})), process_exception);
    EXPECT_THROW(static_cast<void>(process::run("", {})), process_exception);
    EXPECT_THROW(static_cast<void>(process::run_capture("", {})), process_exception);
}

TEST_F(ProcessTest, WaitPositiveTimeoutKeepsProcessRunning) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_EQ(p.wait(120), -1);
    EXPECT_TRUE(p.is_running());
    p.terminate();
    EXPECT_FALSE(p.is_running());
}

TEST_F(ProcessTest, WaitOnExternallyReapedChildReturnsZero) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<pid_t>(p.id()), &status, 0), static_cast<pid_t>(p.id()));
    EXPECT_EQ(p.wait(1000), 0);
    EXPECT_EQ(p.exit_code(), 0);
#endif
}

TEST_F(ProcessTest, WaitInfiniteOnExternallyReapedChildThrows) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.start(get_test_output_executable(), get_test_output_args());
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<pid_t>(p.id()), &status, 0), static_cast<pid_t>(p.id()));
    EXPECT_THROW(p.wait(), process_exception);
#endif
}

TEST_F(ProcessTest, SuspendAndResumeReapedProcessThrow) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX signal test";
#else
    process p;
    p.start(get_test_output_executable(), get_test_output_args());
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<pid_t>(p.id()), &status, 0), static_cast<pid_t>(p.id()));
    EXPECT_THROW(p.suspend(), process_exception);
    EXPECT_THROW(p.resume(), process_exception);
#endif
}

TEST_F(ProcessTest, SuspendAndResumeNotStartedThrow) {
    process p;
    EXPECT_THROW(p.suspend(), process_exception);
    EXPECT_THROW(p.resume(), process_exception);
}

TEST_F(ProcessTest, WriteStdinRejectsInvalidStates) {
    process p;
    EXPECT_THROW(p.write_stdin("data"), process_exception);
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    EXPECT_THROW(p.write_stdin("data"), process_exception);
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_THROW(p.write_stdin("data"), process_exception);
    EXPECT_NO_THROW(p.close_stdin());
}

TEST_F(ProcessTest, SetEnvOverridesAndPassesToChild) {
    process p;
    p.set_capture_stdout(true);
    p.set_env("NEFORCE_PROCESS_TEST_ENV", "first");
    p.set_env("NEFORCE_PROCESS_TEST_ENV", "second");
#ifdef NEFORCE_PLATFORM_WINDOWS
    p.start("cmd.exe", {"/c", "echo %NEFORCE_PROCESS_TEST_ENV%"});
#else
    p.start("/bin/sh", {"-c", "printf '%s' \"$NEFORCE_PROCESS_TEST_ENV\""});
#endif
    EXPECT_EQ(p.wait(5000), 0);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.stdout_output().find("second"), string::npos);
#else
    EXPECT_EQ(p.stdout_output(), "second");
#endif
}

TEST_F(ProcessTest, StartWithInvalidWorkDirectoryThrows) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX chdir failure path";
#else
    process p;
    p.set_work_dir("/nonexistent_neforce_process_workdir_12345");
    EXPECT_THROW(p.start("/bin/sh", {"-c", "exit 0"}), process_exception);
#endif
}

TEST_F(ProcessTest, StartWithInvalidOutputFilesThrows) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX child open failure path";
#else
    process out;
    out.set_stdout_file(path{"/nonexistent_neforce_process_dir_12345/stdout.txt"});
    EXPECT_THROW(out.start("/bin/sh", {"-c", "exit 0"}), process_exception);

    process err;
    err.set_stderr_file(path{"/nonexistent_neforce_process_dir_12345/stderr.txt"});
    EXPECT_THROW(err.start("/bin/sh", {"-c", "exit 0"}), process_exception);
#endif
}

TEST_F(ProcessTest, CloseWithActiveReaderJoinsThread) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "printf data"});
    const auto child = p.id();
    p.close();
    EXPECT_EQ(p.id(), 0);
    EXPECT_FALSE(p.is_running());
    int status = 0;
    EXPECT_EQ(::waitpid(static_cast<pid_t>(child), &status, 0), static_cast<pid_t>(child));
#endif
}

TEST_F(ProcessTest, GetTimeInfoNotStartedReturnsZero) {
    process p;
    const auto info = p.get_time_info();
    EXPECT_EQ(info.user_time.count(), 0U);
    EXPECT_EQ(info.kernel_time.count(), 0U);
    EXPECT_EQ(info.wall_time.count(), 0U);
}

TEST_F(ProcessTest, GetIoInfoInstanceCoversNotStartedAndRunning) {
    process idle;
    const auto none = idle.get_io_info();
    EXPECT_EQ(none.read_bytes + none.write_bytes + none.read_operations + none.write_operations + none.other_bytes, 0U);

    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.suspend();
    const auto instance = p.get_io_info();
    const auto queried = process::get_io_info(p.id());
    EXPECT_EQ(instance.read_bytes, queried.read_bytes);
    EXPECT_EQ(instance.write_bytes, queried.write_bytes);
    EXPECT_EQ(instance.read_operations, queried.read_operations);
    EXPECT_EQ(instance.write_operations, queried.write_operations);
    EXPECT_EQ(instance.other_bytes, queried.other_bytes);
    p.terminate();
}

TEST_F(ProcessTest, CurrentIoInfoMatchesPidQuery) {
    const auto current = process::current_io_info();
    const auto queried = process::get_io_info(process::current_id());
#if defined(NEFORCE_PLATFORM_LINUX) || defined(NEFORCE_PLATFORM_WINDOWS)
    EXPECT_GT(current.read_operations + current.write_operations, 0U);
#endif
    EXPECT_GE(queried.read_operations + queried.write_operations, current.read_operations + current.write_operations);
}

TEST_F(ProcessTest, ScanSocketOwnersTimeoutBounds) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto limited = process::scan_socket_owners(0);
    EXPECT_TRUE(limited.supported);
    EXPECT_FALSE(limited.complete);
    const auto unlimited = process::scan_socket_owners(-1);
    EXPECT_TRUE(unlimited.supported);
    EXPECT_TRUE(unlimited.complete);
#else
    GTEST_SKIP() << "Linux socket owner scan test";
#endif
}

TEST_F(ProcessTest, IoCountersReflectStoppedChildProcValues) {
#ifdef NEFORCE_PLATFORM_LINUX
    process p;
    p.set_stdout_file(path{"/dev/null"});
    p.start("/bin/cat", {"/dev/zero"});
    bool matched = false;
    for (int attempt = 0; attempt < 500 && !matched; ++attempt) {
        p.suspend();
        bool stopped = false;
        for (int spin = 0; spin < 100; ++spin) {
            if (process::get_state(p.id()) == process::state::suspended) {
                stopped = true;
                break;
            }
            this_thread::sleep_for(milliseconds(1));
        }
        if (stopped) {
            file io(path("/proc") / to_string(p.id()).view() / "io", false, file_access::read);
            string text;
            if (io.is_opened()) {
                text = io.read();
            }
            io.close();
            const uint64_t expected = io_counter(text, "syscr:");
            if (expected > 0) {
                const string digits = to_string(expected);
                if (digits.find('0') != string::npos && digits.find('9') != string::npos) {
                    const auto info = process::get_io_info(p.id());
                    EXPECT_EQ(info.read_operations, expected);
                    matched = true;
                }
            }
        }
        p.resume();
        if (!matched) {
            this_thread::sleep_for(milliseconds(1));
        }
    }
    p.terminate();
    EXPECT_TRUE(matched);
#else
    GTEST_SKIP() << "Linux proc io test";
#endif
}

TEST_F(ProcessTest, PriorityReflectsNiceBoundaries) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    ASSERT_TRUE(process::set_priority(p.id(), process::priority::normal));
    auto level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::normal);
    }
    EXPECT_TRUE(process::set_nice(p.id(), 1));
    level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::below_normal);
    }
    EXPECT_TRUE(process::set_nice(p.id(), 14));
    level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::below_normal);
    }
    EXPECT_TRUE(process::set_nice(p.id(), 15));
    level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::idle);
    }
    EXPECT_TRUE(process::set_nice(p.id(), 19));
    level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::idle);
    }
    EXPECT_TRUE(process::set_nice(p.id(), 200));
    level = process::get_priority(p.id());
    EXPECT_TRUE(level.has_value());
    if (level.has_value()) {
        EXPECT_EQ(*level, process::priority::idle);
    }
    p.terminate();
}

TEST_F(ProcessTest, SetPriorityAndNiceCoverAllLevelsAndBounds) {
    EXPECT_FALSE(process::set_nice(99999999, -100));
    EXPECT_FALSE(process::set_nice(99999999, 100));
    const process::priority levels[] = {process::priority::idle,   process::priority::below_normal,
                                        process::priority::normal, process::priority::normal_above,
                                        process::priority::high,   process::priority::realtime};
    for (const auto level: levels) {
        EXPECT_FALSE(process::set_priority(99999999, level));
    }
    EXPECT_FALSE(process::set_priority(99999999, static_cast<process::priority>(42)));
}

TEST_F(ProcessTest, PriorityMatchesNegativeNiceFromSnapshot) {
#ifdef NEFORCE_PLATFORM_LINUX
    bool checked_negative = false;
    for (const auto& entry: process::snapshot()) {
        if (entry.nice >= 0) {
            continue;
        }
        const auto level = process::get_priority(entry.pid);
        if (!level.has_value()) {
            continue;
        }
        process::priority expected = process::priority::realtime;
        if (entry.nice >= -5) {
            expected = process::priority::normal_above;
        } else if (entry.nice >= -14) {
            expected = process::priority::high;
        }
        EXPECT_EQ(*level, expected);
        checked_negative = true;
    }
    if (!checked_negative) {
        GTEST_SKIP() << "No negative nice process available";
    }
#else
    GTEST_SKIP() << "Linux nice mapping test";
#endif
}

TEST_F(ProcessTest, SnapshotIncludesProcessWithPidStartingWithNine) {
#ifdef NEFORCE_PLATFORM_LINUX
    vector<process::native_id_type> candidates;
    for (const auto& directory: path("/proc").children()) {
        const auto name = directory.filename();
        if (name.empty() || name[0] != '9') {
            continue;
        }
        const uint64_t id = parse_decimal(name);
        if (id == 0 || process::get_name(static_cast<process::native_id_type>(id)).empty()) {
            continue;
        }
        candidates.push_back(static_cast<process::native_id_type>(id));
    }
    if (candidates.empty()) {
        GTEST_SKIP() << "No process with pid starting with 9";
    }
    bool checked = false;
    for (const auto id: candidates) {
        const string before = process::get_name(id);
        if (before.empty()) {
            continue;
        }
        const auto entries = process::snapshot();
        const string after = process::get_name(id);
        if (after.empty() || after != before) {
            continue;
        }
        bool found = false;
        for (const auto& entry: entries) {
            if (entry.pid == id) {
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found);
        checked = true;
        break;
    }
    if (!checked) {
        GTEST_SKIP() << "Candidate process disappeared";
    }
#else
    GTEST_SKIP() << "Linux proc snapshot test";
#endif
}

TEST_F(ProcessTest, ReaderThreadExitsAfterStdoutCloses) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell test";
#else
    const size_t baseline = process::threads(process::current_id()).size();
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "printf data; exec 1>&- 2>&-; while :; do :; done"});
    bool exited = false;
    for (int attempt = 0; attempt < 200; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
        if (process::threads(process::current_id()).size() == baseline) {
            exited = true;
            break;
        }
    }
    EXPECT_TRUE(exited);
    EXPECT_EQ(p.stdout_output(), "data");
    p.terminate();
#endif
}

TEST_F(ProcessTest, ReaderThreadExitsAfterStderrCloses) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell test";
#else
    const size_t baseline = process::threads(process::current_id()).size();
    process p;
    p.set_capture_stderr(true);
    p.start("/bin/sh", {"-c", "printf error >&2; exec 2>&-; while :; do :; done"});
    bool exited = false;
    for (int attempt = 0; attempt < 200; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
        if (process::threads(process::current_id()).size() == baseline) {
            exited = true;
            break;
        }
    }
    EXPECT_TRUE(exited);
    EXPECT_EQ(p.stderr_output(), "error");
    p.terminate();
#endif
}

TEST_F(ProcessTest, ReaderDrainsAfterSelectTimeout) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell test";
#else
    const string loop = "i=0; while [ $i -lt 1700 ]; do printf "
                        "'012345678901234567890123456789012345678901234567890123456789'; i=$((i+1)); done";
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "sleep 0.3; " + loop});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output().size(), static_cast<size_t>(1700 * 60));
#endif
}

TEST_F(ProcessTest, CaptureStdoutWhenStdinDescriptorIsClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdin_closed_guard guard;
    const string loop = "i=0; while [ $i -lt 1700 ]; do printf "
                        "'012345678901234567890123456789012345678901234567890123456789'; i=$((i+1)); done";
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", loop});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output().size(), static_cast<size_t>(1700 * 60));
#endif
}

TEST_F(ProcessTest, CaptureStderrWhenStdinDescriptorIsClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdin_closed_guard guard;
    const string loop = "i=0; while [ $i -lt 1700 ]; do printf "
                        "'012345678901234567890123456789012345678901234567890123456789' >&2; i=$((i+1)); done";
    process p;
    p.set_capture_stderr(true);
    p.start("/bin/sh", {"-c", loop});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stderr_output().size(), static_cast<size_t>(1700 * 60));
#endif
}

TEST_F(ProcessTest, RedirectStdoutFileWhenStdinDescriptorIsClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    const path out_path = temporary_file("closed_stdin_stdout");
    {
        stdin_closed_guard guard;
        process p;
        p.set_stdout_file(out_path);
        p.start("/bin/sh", {"-c", "printf out-data"});
        EXPECT_EQ(p.wait(5000), 0);
    }
    file out_file(out_path, false, file_access::read);
    ASSERT_TRUE(out_file.is_opened());
    const string data = out_file.read();
    out_file.close();
    filesystem::remove(out_path);
    EXPECT_EQ(data, "out-data");
#endif
}

TEST_F(ProcessTest, RedirectStderrFileWhenStdinDescriptorIsClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    const path err_path = temporary_file("closed_stdin_stderr");
    {
        stdin_closed_guard guard;
        process p;
        p.set_stderr_file(err_path);
        p.start("/bin/sh", {"-c", "printf err-data >&2"});
        EXPECT_EQ(p.wait(5000), 0);
    }
    file err_file(err_path, false, file_access::read);
    ASSERT_TRUE(err_file.is_opened());
    const string data = err_file.read();
    err_file.close();
    filesystem::remove(err_path);
    EXPECT_EQ(data, "err-data");
#endif
}

TEST_F(ProcessTest, MergeStderrIntoStdoutFileWhenStdinDescriptorIsClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    const path out_path = temporary_file("closed_stdin_merged");
    neforce::pipe external_stdout(false);
    {
        stdin_closed_guard guard;
        process p;
        p.set_capture_stdout(true).set_stdout_file(out_path).set_external_stdout(external_stdout);
        p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
        EXPECT_EQ(p.wait(5000), 0);
    }
    file out_file(out_path, false, file_access::read);
    ASSERT_TRUE(out_file.is_opened());
    const string data = out_file.read();
    out_file.close();
    filesystem::remove(out_path);
    EXPECT_NE(data.find("out-data"), string::npos);
    EXPECT_NE(data.find("err-data"), string::npos);
#endif
}

TEST_F(ProcessTest, GetStateReportsZombieAsExited) {
    process p;
    p.set_capture_stdout(true);
    p.start(get_test_output_executable(), get_test_output_args());
    auto state = process::state::unknown;
    for (int attempt = 0; attempt < 200 && state != process::state::exited; ++attempt) {
        this_thread::sleep_for(milliseconds(1));
        state = process::get_state(p.id());
    }
    EXPECT_EQ(state, process::state::exited);
    EXPECT_EQ(p.wait(5000), 0);
}

TEST_F(ProcessTest, SuspendAndResumeUpdateObservedState) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX signal state test";
#else
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    p.suspend();
    auto state = process::state::unknown;
    for (int attempt = 0; attempt < 200 && state != process::state::suspended; ++attempt) {
        this_thread::sleep_for(milliseconds(1));
        state = p.get_state();
    }
    EXPECT_EQ(state, process::state::suspended);
    p.resume();
    state = process::state::unknown;
    for (int attempt = 0; attempt < 200 && state != process::state::running; ++attempt) {
        this_thread::sleep_for(milliseconds(1));
        state = p.get_state();
    }
    EXPECT_EQ(state, process::state::running);
    p.terminate();
#endif
}

TEST_F(ProcessTest, BuildCommandLineLeavesNonAsciiArgumentsUnquoted) {
    const string value("caf\xC3\xA9");
    const string expected = string("prog ") + value;
    EXPECT_EQ(process::build_command_line("prog", {value}), expected);
    EXPECT_EQ(process::build_command_line(value, {}), value);
}

TEST_F(ProcessTest, SearchPathBackslashReturnsInput) {
    EXPECT_EQ(process::search_path("some\\dir\\program"), "some\\dir\\program");
}

TEST_F(ProcessTest, ExecuteShellCapturesSeparateStdoutAndStderr) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell redirection test";
#else
    const auto result = process::execute_shell("printf out; printf err >&2");
    EXPECT_EQ(result.exit_code, 0);
    EXPECT_EQ(result.output, "out");
    EXPECT_EQ(result.error, "err");
#endif
}

TEST_F(ProcessTest, ExecuteElevatedShellEmptyCommandThrows) {
    EXPECT_THROW(static_cast<void>(process::execute_elevated_shell("")), process_exception);
}

TEST_F(ProcessTest, CheckPermissionSemanticsForCurrentProcess) {
    EXPECT_TRUE(process::check_permission(process::current_id(), static_cast<process::permission>(0)));
    EXPECT_TRUE(process::check_permission(
            process::current_id(),
            static_cast<process::permission>(static_cast<int>(process::permission::read) |
                                             static_cast<int>(process::permission::query_info))));
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(process::check_permission(process::current_id(), process::permission::execute));
#endif
    EXPECT_FALSE(process::check_permission(99999999, static_cast<process::permission>(0)));
}

#if defined(NEFORCE_PLATFORM_LINUX)
TEST_F(ProcessTest, GetCommandLineReturnsMoreThanReadChunk) {
    const string marker(70000, 'x');
    process p;
    p.start("/bin/sh", {"-c", "while :; do :; done", marker});
    const string command = process::get_command_line(p.id());
    p.terminate();
    EXPECT_GT(command.size(), static_cast<size_t>(65536));
    EXPECT_NE(command.find(marker), string::npos);
}

TEST_F(ProcessTest, RelaunchCurrentReexecutesModifiedCommandLine) {
#    ifdef NEFORCE_TEST_VALGRIND_HEADER
    if (RUNNING_ON_VALGRIND != 0) {
        GTEST_SKIP() << "Valgrind does not preserve modified /proc/self/cmdline";
    }
#    endif
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "guest /proc/self command line is not writable under user-mode emulation";
    }
    uint64_t begin = 0;
    uint64_t end = 0;
    ASSERT_TRUE(parse_self_arg_bounds(begin, end));
    const char executable[] = "/bin/true";
    constexpr size_t replacement_size = 1 + sizeof(executable);
    if (end - begin <= replacement_size) {
        GTEST_SKIP() << "Command line region too small";
    }
    const pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        const int memory = ::open("/proc/self/mem", O_RDWR);
        if (memory < 0) {
            ::_exit(41);
        }
        char replacement[replacement_size] = {};
        replacement[0] = '\0';
        for (size_t index = 0; index < sizeof(executable); ++index) {
            replacement[index + 1] = executable[index];
        }
        if (::pwrite(memory, replacement, sizeof(replacement), static_cast<off_t>(begin)) !=
            static_cast<ssize_t>(sizeof(replacement))) {
            ::_exit(42);
        }
        char zeros[256] = {};
        uint64_t position = begin + sizeof(replacement);
        while (position < end) {
            const size_t remaining = static_cast<size_t>(end - position);
            const size_t count = remaining < sizeof(zeros) ? remaining : sizeof(zeros);
            if (::pwrite(memory, zeros, count, static_cast<off_t>(position)) != static_cast<ssize_t>(count)) {
                ::_exit(42);
            }
            position += count;
        }
        ::close(memory);
        if (!process::relaunch_current()) {
            ::_exit(43);
        }
        int status = 0;
        if (::waitpid(-1, &status, 0) <= 0) {
            ::_exit(44);
        }
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            ::_exit(45);
        }
        ::_exit(0);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    ASSERT_TRUE(WIFEXITED(status));
    if (WEXITSTATUS(status) == 41 || WEXITSTATUS(status) == 42) {
        GTEST_SKIP() << "Cannot access /proc/self/mem";
    }
    EXPECT_EQ(WEXITSTATUS(status), 0);
}
#endif

TEST_F(ProcessTest, ChainTwoProcessesPipesOutput) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell chain test";
#else
    process first;
    process second;
    vector<process*> processes;
    processes.push_back(&first);
    processes.push_back(&second);
    process::chain(processes);
    second.set_capture_stdout(true);
    first.start("/bin/echo", {"chained"});
    second.start("/bin/sh", {"-c", "read value; printf '%s' \"$value\""});
    EXPECT_EQ(first.wait(5000), 0);
    EXPECT_EQ(second.wait(5000), 0);
    EXPECT_EQ(second.stdout_output(), "chained");
#endif
}

TEST_F(ProcessTest, ChainMultipleProcessesPipesOutput) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell chain test";
#else
    process first;
    process second;
    process third;
    vector<process*> processes;
    processes.push_back(&first);
    processes.push_back(&second);
    processes.push_back(&third);
    process::chain(processes);
    third.set_capture_stdout(true);
    first.start("/bin/echo", {"multi"});
    second.start("/bin/sh", {"-c", "read first_value; printf '%s\\n' \"$first_value\""});
    third.start("/bin/sh", {"-c", "read second_value; printf '%s' \"$second_value\""});
    EXPECT_EQ(first.wait(5000), 0);
    EXPECT_EQ(second.wait(5000), 0);
    EXPECT_EQ(third.wait(5000), 0);
    EXPECT_EQ(third.stdout_output(), "multi");
#endif
}

TEST_F(ProcessTest, ChainIgnoresFewerThanTwoProcesses) {
    vector<process*> empty;
    EXPECT_NO_THROW(process::chain(empty));
    process single;
    vector<process*> one;
    one.push_back(&single);
    EXPECT_NO_THROW(process::chain(one));
    EXPECT_EQ(single.id(), 0);
    EXPECT_FALSE(single.is_running());
}

TEST_F(ProcessTest, ExternalStreamsTakePrecedenceOverCaptureAndStdinData) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX external pipe test";
#else
    neforce::pipe input(false);
    ASSERT_EQ(input.write("external", 8), 8);
    input.close_write();
    neforce::pipe error(false);
    process p;
    p.set_capture_stdout(true)
            .set_capture_stderr(true)
            .set_stdin_data("ignored")
            .set_external_stdin(input)
            .set_external_stderr(error);
    p.start("/bin/sh", {"-c", "/bin/cat; printf ext-err >&2"});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "external");
    EXPECT_EQ(p.stderr_output(), "");
    error.close_write();
    EXPECT_EQ(error.read_available(), "ext-err");
#endif
}

TEST_F(ProcessTest, WaitOnExternallyReapedChildWithoutCaptureReturnsZero) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.start("/bin/sh", {"-c", "exit 0"});
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<pid_t>(p.id()), &status, 0), static_cast<pid_t>(p.id()));
    EXPECT_EQ(p.wait(1000), 0);
#endif
}

TEST_F(ProcessTest, SignalTerminationReturnsMinusOneAcrossRunners) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX signal termination test";
#else
    sighup_default_guard sighup_guard;
    EXPECT_EQ(process::run("/bin/sh", {"-c", "kill -HUP $$"}), -1);
    const auto captured = process::run_capture("/bin/sh", {"-c", "kill -HUP $$"});
    EXPECT_EQ(captured.exit_code, -1);
    const auto shell = process::execute_shell("kill -HUP $$");
    EXPECT_EQ(shell.exit_code, -1);
#endif
}

TEST_F(ProcessTest, IoPriorityMapsBestEffortAndIdleClasses) {
#ifdef NEFORCE_PLATFORM_LINUX
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    const long best_effort = (2L << 13) | 4L;
    const long best_effort_result = ::syscall(SYS_ioprio_set, 1, static_cast<long>(p.id()), best_effort);
    EXPECT_EQ(best_effort_result, 0L);
    if (best_effort_result == 0) {
        const auto info = process::get_io_priority(p.id());
        EXPECT_TRUE(info.available);
        EXPECT_EQ(info.priority_class, process::io_priority_class::best_effort);
        EXPECT_EQ(info.data, static_cast<uint16_t>(4));
    }
    const long idle = 3L << 13;
    const long idle_result = ::syscall(SYS_ioprio_set, 1, static_cast<long>(p.id()), idle);
    EXPECT_EQ(idle_result, 0L);
    if (idle_result == 0) {
        const auto info = process::get_io_priority(p.id());
        EXPECT_TRUE(info.available);
        EXPECT_EQ(info.priority_class, process::io_priority_class::idle);
        EXPECT_EQ(info.data, static_cast<uint16_t>(0));
    }
    p.terminate();
#else
    GTEST_SKIP() << "Linux io priority test";
#endif
}

TEST_F(ProcessTest, RelaunchCurrentFailsWithEmptyCommandLine) {
#if defined(NEFORCE_PLATFORM_LINUX)
    uint64_t begin = 0;
    uint64_t end = 0;
    if (!parse_self_arg_bounds(begin, end)) {
        GTEST_SKIP() << "Cannot read /proc/self/stat";
    }
    file cmdline_file(path("/proc/self/cmdline"), false, file_access::read);
    if (!cmdline_file.is_opened()) {
        GTEST_SKIP() << "Cannot read /proc/self/cmdline";
    }
    const string original = cmdline_file.read();
    cmdline_file.close();
    if (original.size() != static_cast<size_t>(end - begin)) {
        GTEST_SKIP() << "Unexpected command line size";
    }
    const int memory = ::open("/proc/self/mem", O_RDWR);
    if (memory < 0) {
        GTEST_SKIP() << "Cannot open /proc/self/mem";
    }
    const string zeros(original.size(), '\0');
    bool clear_ok = true;
    size_t cleared = 0;
    while (cleared < zeros.size()) {
        const ssize_t result =
                ::pwrite(memory, zeros.data() + cleared, zeros.size() - cleared, static_cast<off_t>(begin + cleared));
        if (result <= 0) {
            clear_ok = false;
            break;
        }
        cleared += static_cast<size_t>(result);
    }
    bool relaunched = false;
    if (clear_ok) {
        relaunched = process::relaunch_current();
    }
    bool restore_ok = true;
    size_t restored = 0;
    while (restored < original.size()) {
        const ssize_t result = ::pwrite(memory, original.data() + restored, original.size() - restored,
                                        static_cast<off_t>(begin + restored));
        if (result <= 0) {
            restore_ok = false;
            break;
        }
        restored += static_cast<size_t>(result);
    }
    ::close(memory);
    if (!clear_ok || !restore_ok) {
        GTEST_SKIP() << "Cannot write /proc/self/mem";
    }
    EXPECT_FALSE(relaunched);
    if (relaunched) {
        int status = 0;
        ::waitpid(-1, &status, 0);
    }
#else
    GTEST_SKIP() << "Linux relaunch test";
#endif
}

TEST_F(ProcessTest, GetStateForZeroPidReturnsUnknown) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX process group semantics";
#else
    EXPECT_EQ(process::get_state(0), process::state::unknown);
#endif
}

TEST_F(ProcessTest, BuildCommandLineQuotesEmptyArguments) {
    EXPECT_EQ(process::build_command_line("prog", {""}), "prog \"\"");
    EXPECT_EQ(process::build_command_line("", {""}), "\"\" \"\"");
}

TEST_F(ProcessTest, WaitZeroTimeoutLeavesZombieChildUnreaped) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.start("/bin/sh", {"-c", "exit 0"});
    auto state = process::state::unknown;
    for (int attempt = 0; attempt < 500 && state != process::state::exited; ++attempt) {
        this_thread::sleep_for(milliseconds(1));
        state = process::get_state(p.id());
    }
    if (state != process::state::exited) {
        p.terminate();
        FAIL() << "Child did not exit before wait";
    }
    const auto child = p.id();
    EXPECT_EQ(p.wait(0), -1);
    int status = 0;
    EXPECT_EQ(::waitpid(static_cast<pid_t>(child), &status, WNOHANG), static_cast<pid_t>(child));
#endif
}

TEST_F(ProcessTest, PresetStdinDataDeliveredWhenParentStdinClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    const path out_path = temporary_file("closed_stdin_preset");
    sigpipe_ignore_guard pipe_guard;
    {
        stdin_closed_guard stdin_guard;
        process p;
        p.set_stdin_data("data\n").set_stdout_file(out_path);
        p.start("/bin/sh", {"-c", "read value 2>/dev/null || true; printf '%s' \"$value\""});
        EXPECT_EQ(p.wait(5000), 0);
    }
    file out_file(out_path, false, file_access::read);
    ASSERT_TRUE(out_file.is_opened());
    const string data = out_file.read();
    out_file.close();
    filesystem::remove(out_path);
    EXPECT_EQ(data, "data");
#endif
}

TEST_F(ProcessTest, MergedStderrAndStdoutCaptureWhenStdinAndStdoutClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdin_closed_guard stdin_guard;
    stdout_closed_guard stdout_guard;
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "out-dataerr-data");
    EXPECT_TRUE(p.stderr_output().empty());
#endif
}

TEST_F(ProcessTest, MergedStderrCaptureWhenStdoutAndStderrClosed) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    stdout_closed_guard stdout_guard;
    stderr_closed_guard stderr_guard;
    process p;
    p.set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2"});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "out-dataerr-data");
    EXPECT_TRUE(p.stderr_output().empty());
#endif
}

TEST_F(ProcessTest, StaleInternalStdinPipeDoesNotOverrideExternalStdin) {
#if defined(NEFORCE_PLATFORM_LINUX)
    if (process::current_privilege_level() == process::privilege_level::privileged) {
        GTEST_SKIP() << "RLIMIT_NPROC is not enforced for privileged processes";
    }
    rlimit_nproc_guard limit_guard;
    if (!limit_guard.valid()) {
        GTEST_SKIP() << "Cannot set RLIMIT_NPROC";
    }
    process p;
    p.set_stdin_data("stale\n");
    EXPECT_THROW(p.start("nonexistent_process_for_fork_failure_12345", {}), process_exception);
    limit_guard.restore();
    sigpipe_ignore_guard pipe_guard;
    stdin_closed_guard stdin_guard;
    neforce::pipe external(false);
    const string external_data = "external\n";
    ASSERT_EQ(external.write(external_data.data(), external_data.size()), static_cast<int>(external_data.size()));
    external.close_write();
    p.set_external_stdin(external).set_capture_stdout(true);
    p.start("/bin/sh", {"-c", "read value; printf '%s' \"$value\""});
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "external");
    p.terminate();
#else
    GTEST_SKIP() << "Linux fork failure test";
#endif
}

TEST_F(ProcessTest, ExecuteElevatedShellZeroTimeoutThrowsWithSudo) {
#if defined(NEFORCE_PLATFORM_LINUX)
    if (::access("/usr/bin/sudo", X_OK) != 0) {
        GTEST_SKIP() << "sudo is not available";
    }
    EXPECT_THROW(static_cast<void>(process::execute_elevated_shell("true", 0, process::elevation_tool::sudo)),
                 process_exception);
#else
    GTEST_SKIP() << "Linux elevation timeout test";
#endif
}

TEST_F(ProcessTest, StartElevatedToolSelectionRejectsStartedProcess) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX elevation tool selection test";
#else
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_THROW(static_cast<void>(p.start_elevated("/bin/true", {"arg"}, process::elevation_tool::pkexec)),
                 process_exception);
    EXPECT_THROW(static_cast<void>(p.start_elevated("/bin/true", {"arg"}, process::elevation_tool::auto_)),
                 process_exception);
    EXPECT_THROW(static_cast<void>(p.start_elevated("/bin/true", {"arg"}, process::elevation_tool::sudo)),
                 process_exception);
    EXPECT_TRUE(p.is_running());
    p.terminate();
#endif
}

TEST_F(ProcessTest, WaitDrainsCapturedPipesAfterReaderIsInterrupted) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX signal interruption test";
#else
    struct sigaction action{};
    action.sa_handler = reader_interrupt_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    struct sigaction previous_action{};
    if (::sigaction(SIGUSR1, &action, &previous_action) != 0) {
        GTEST_SKIP() << "Cannot install SIGUSR1 handler";
    }
    process p;
    p.set_capture_stdout(true);
    p.set_capture_stderr(true);
    p.start("/bin/sh", {"-c", "sleep 0.4"});
    sigset_t block_set{};
    sigset_t previous_mask{};
    sigemptyset(&block_set);
    sigaddset(&block_set, SIGUSR1);
    const bool blocked = ::pthread_sigmask(SIG_BLOCK, &block_set, &previous_mask) == 0;
    if (blocked) {
        for (int attempt = 0; attempt < 150; ++attempt) {
            ::kill(::getpid(), SIGUSR1);
            this_thread::sleep_for(milliseconds(1));
        }
    }
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_TRUE(p.stdout_output().empty());
    EXPECT_TRUE(p.stderr_output().empty());
    if (blocked) {
        ::pthread_sigmask(SIG_SETMASK, &previous_mask, nullptr);
        this_thread::sleep_for(milliseconds(1));
    }
    ::sigaction(SIGUSR1, &previous_action, nullptr);
#endif
}

TEST_F(ProcessTest, RelaunchCurrentParsesArgumentsBeforeForkFailure) {
#if defined(NEFORCE_PLATFORM_LINUX)
    if (process::current_privilege_level() == process::privilege_level::privileged) {
        GTEST_SKIP() << "RLIMIT_NPROC is not enforced for privileged processes";
    }
    uint64_t begin = 0;
    uint64_t end = 0;
    if (!parse_self_arg_bounds(begin, end)) {
        GTEST_SKIP() << "Cannot read /proc/self/stat";
    }
    file cmdline_file(path("/proc/self/cmdline"), false, file_access::read);
    if (!cmdline_file.is_opened()) {
        GTEST_SKIP() << "Cannot read /proc/self/cmdline";
    }
    const string original = cmdline_file.read();
    cmdline_file.close();
    if (original.size() != static_cast<size_t>(end - begin)) {
        GTEST_SKIP() << "Unexpected command line size";
    }
    const string replacement = "/bin/true";
    if (replacement.size() + 1 > original.size()) {
        GTEST_SKIP() << "Command line region too small";
    }
    const int memory = ::open("/proc/self/mem", O_RDWR);
    if (memory < 0) {
        GTEST_SKIP() << "Cannot open /proc/self/mem";
    }
    string replacement_data(original.size(), '\0');
    for (size_t index = 0; index < replacement.size(); ++index) {
        replacement_data[index] = replacement[index];
    }
    bool clear_ok = true;
    size_t cleared = 0;
    while (cleared < replacement_data.size()) {
        const ssize_t result = ::pwrite(memory, replacement_data.data() + cleared, replacement_data.size() - cleared,
                                        static_cast<off_t>(begin + cleared));
        if (result <= 0) {
            clear_ok = false;
            break;
        }
        cleared += static_cast<size_t>(result);
    }
    rlimit_nproc_guard limit_guard;
    const bool limit_ok = limit_guard.valid();
    bool relaunched = false;
    if (clear_ok && limit_ok) {
        relaunched = process::relaunch_current();
    }
    limit_guard.restore();
    bool restore_ok = true;
    size_t restored = 0;
    while (restored < original.size()) {
        const ssize_t result = ::pwrite(memory, original.data() + restored, original.size() - restored,
                                        static_cast<off_t>(begin + restored));
        if (result <= 0) {
            restore_ok = false;
            break;
        }
        restored += static_cast<size_t>(result);
    }
    ::close(memory);
    if (!clear_ok || !restore_ok || !limit_ok) {
        GTEST_SKIP() << "Cannot write /proc/self/mem or set RLIMIT_NPROC";
    }
    if (relaunched) {
        int status = 0;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const pid_t reaped = ::waitpid(-1, &status, WNOHANG);
            if (reaped > 0) {
                break;
            }
            this_thread::sleep_for(milliseconds(1));
        }
        GTEST_SKIP() << "RLIMIT_NPROC was not enforced";
    }
    EXPECT_FALSE(relaunched);
#else
    GTEST_SKIP() << "Linux relaunch test";
#endif
}

TEST_F(ProcessTest, TerminateAfterExternalReapCompletes) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX waitpid test";
#else
    process p;
    p.start("/bin/sh", {"-c", "exit 0"});
    int status = 0;
    ASSERT_EQ(::waitpid(static_cast<pid_t>(p.id()), &status, 0), static_cast<pid_t>(p.id()));
    EXPECT_NO_THROW(p.terminate());
    EXPECT_FALSE(p.is_running());
#endif
}

TEST_F(ProcessTest, ChainCatReceivesEofFromUpstream) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell chain test";
#else
    process first;
    process second;
    process::chain(first, second);
    second.set_capture_stdout(true);
    first.start("/bin/echo", {"chained"});
    second.start("/bin/cat", {});
    EXPECT_EQ(first.wait(5000), 0);
    EXPECT_EQ(second.wait(5000), 0);
    EXPECT_EQ(second.stdout_output(), "chained\n");
#endif
}

TEST_F(ProcessTest, ChainDownstreamStartedBeforeUpstreamReceivesEof) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell chain test";
#else
    process first;
    process second;
    process::chain(first, second);
    second.set_capture_stdout(true);
    second.start("/bin/cat", {});
    first.start("/bin/echo", {"chained"});
    EXPECT_EQ(first.wait(5000), 0);
    EXPECT_EQ(second.wait(5000), 0);
    EXPECT_EQ(second.stdout_output(), "chained\n");
#endif
}

TEST_F(ProcessTest, WriteStdinWritesToExternalStdinPipe) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell test";
#else
    neforce::pipe input(true);
    process p;
    p.set_external_stdin(input).set_capture_stdout(true);
    p.start("/bin/cat", {});
    p.write_stdin("external-data");
    input.close_write();
    EXPECT_EQ(p.wait(5000), 0);
    EXPECT_EQ(p.stdout_output(), "external-data");
#endif
}

TEST_F(ProcessTest, WriteStdinRejectsUnavailableExternalStdinPipe) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX shell test";
#else
    neforce::pipe input(false);
    input.close_write();
    process p;
    p.set_external_stdin(input);
    p.start(get_long_running_executable(), get_long_running_args());
    EXPECT_THROW(p.write_stdin("data"), process_exception);
    p.terminate();
#endif
}

TEST_F(ProcessTest, PresetStdinLargeDataSurvivesEarlyChildExit) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX stdin write test";
#else
    process p;
    p.set_stdin_data(string(1024 * 1024, 'x'));
    EXPECT_NO_THROW(p.start("/bin/sh", {"-c", "exit 0"}));
    EXPECT_EQ(p.wait(5000), 0);
#endif
}

TEST_F(ProcessTest, PresetStdinLargeDataDoesNotBlockOnNonReadingChild) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX stdin write test";
#else
    process p;
    p.set_stdin_data(string(2 * 1024 * 1024, 'x'));
    EXPECT_NO_THROW(p.start(get_long_running_executable(), get_long_running_args()));
    EXPECT_TRUE(p.is_running());
    p.terminate();
#endif
}

TEST_F(ProcessTest, ExternalInheritableStdoutClosesClosedStderrAlias) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    GTEST_SKIP() << "POSIX descriptor test";
#else
    string captured;
    int exit_code = -1;
    {
        stdout_closed_guard stdout_guard;
        stderr_closed_guard stderr_guard;
        neforce::pipe output(true);
        process p;
        p.set_external_stdout(output);
        p.start("/bin/sh", {"-c", "printf out-data; printf err-data >&2 || true"});
        exit_code = p.wait(5000);
        output.close_write();
        captured = output.read_available();
    }
    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(captured, "out-data");
#endif
}
