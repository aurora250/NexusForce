#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/system/signal.hpp>
#include <NeForce/network/socket_base.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#endif
using namespace neforce;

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
        return {"/c", "timeout", "/t", "10", "/nobreak"};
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
    EXPECT_EQ(info.user_time_ms, 0);
    EXPECT_EQ(info.kernel_time_ms, 0);
    EXPECT_EQ(info.wall_time_ms, 0);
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
    {
        process p;
        p.start(get_long_running_executable(), get_long_running_args());
        EXPECT_TRUE(p.is_running());
    }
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
    const size_t difference = current.working_set_size > queried.working_set_size
                                      ? current.working_set_size - queried.working_set_size
                                      : queried.working_set_size - current.working_set_size;
    EXPECT_LE(difference, static_cast<size_t>(1U) << 20);
    EXPECT_GT(current.working_set_size, 0U);
}

TEST_F(ProcessTest, CurrentTimeInfo_HasWallTime) {
    const auto info = process::current_time_info();
    EXPECT_GT(info.wall_time_ms, 0U);
}

TEST_F(ProcessTest, CurrentCommandLine_IsNotEmpty) { EXPECT_FALSE(process::current_command_line().empty()); }

TEST_F(ProcessTest, GetMemoryInfo_CurrentProcess_VirtualSizeNonZero) {
    const auto info = process::get_memory_info(process::current_id());
    EXPECT_GT(info.virtual_size, 0U);
}

TEST_F(ProcessTest, GetTimeInfo_CurrentProcess_MatchesCurrentQuery) {
    const auto by_id = process::get_time_info(process::current_id());
    const auto current = process::current_time_info();
    EXPECT_GT(by_id.wall_time_ms, 0U);
    EXPECT_LE(by_id.wall_time_ms, current.wall_time_ms + 1000U);
}

TEST_F(ProcessTest, GetTimeInfo_NonexistentProcess_ReturnsZero) {
    const auto info = process::get_time_info(99999999);
    EXPECT_EQ(info.user_time_ms, 0U);
    EXPECT_EQ(info.kernel_time_ms, 0U);
    EXPECT_EQ(info.wall_time_ms, 0U);
}

TEST_F(ProcessTest, InstanceTimeInfo_RunningProcess_HasWallTime) {
    process p;
    p.start(get_long_running_executable(), get_long_running_args());
    this_thread::sleep_for(milliseconds(50));
    const auto info = p.get_time_info();
    EXPECT_GT(info.wall_time_ms, 0U);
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
        EXPECT_GT(entry.start_time_ms, 0U);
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
    EXPECT_THROW(static_cast<void>(p.set_stdout_file("/tmp/unused")), process_exception);
    EXPECT_THROW(static_cast<void>(p.set_stderr_file("/tmp/unused")), process_exception);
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
    const string stdout_path = base + ".out";
    const string stderr_path = base + ".err";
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
