#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/system/environment.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/atomic/atomic.hpp>
#    include <NeForce/core/file/file.hpp>
#    include <NeForce/core/file/filesystem.hpp>
#    include <NeForce/core/string/to_string.hpp>
#    include <NeForce/core/system/process.hpp>
#    include <NeForce/core/thread/thread.hpp>
#    include <NeForce/core/time/clocks.hpp>
#    include <cerrno>
#    include <csignal>
#    include <signal.h>
#    include <cstddef>
#    include <cstdlib>
#    include <fcntl.h>
#    include <poll.h>
#    include <linux/filter.h>
#    include <linux/seccomp.h>
#    include <sys/file.h>
#    include <sys/prctl.h>
#    include <sys/resource.h>
#    include <sys/syscall.h>
#    include <sys/socket.h>
#    include <sys/stat.h>
#    include <sys/un.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace neforce;
#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    path temp_pid_path(const char* tag) {
        string directory = environment::get("TMPDIR");
        if (directory.empty()) {
            directory = "/tmp";
        }
        return path{directory + "/neforce_daemon_" + tag + "_" +
                    to_string(static_cast<int64_t>(process::current_id())) + "_" +
                    to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count())) + ".pid"};
    }

    class stdin_scope {
    public:
        stdin_scope() :
        saved_(::fcntl(0, F_DUPFD, 10)) {
            ::close(0);
        }

        ~stdin_scope() {
            ::close(0);
            if (saved_ >= 0) {
                ::dup2(saved_, 0);
                ::close(saved_);
            }
        }

        stdin_scope(const stdin_scope&) = delete;
        stdin_scope& operator=(const stdin_scope&) = delete;

    private:
        int saved_;
    };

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

    void cleanup_daemon_signals() {
        auto& mgr = system_signal::instance();
        mgr.unsubscribe(system_signal::signal::terminate);
        mgr.unsubscribe(system_signal::signal::interrupt);
        mgr.unsubscribe(system_signal::signal::hangup);
    }

    using daemon_state_type = decltype(neforce::daemon::state::stopped);

    bool wait_for_daemon_state(neforce::daemon& service, const daemon_state_type expected,
                               const int timeout_ms = 3000) {
        for (int waited = 0; waited < timeout_ms; waited += 10) {
            if (service.state() == expected) {
                return true;
            }
            this_thread::sleep_for(milliseconds(10));
        }
        return service.state() == expected;
    }

    bool install_syscall_deny_filter(const long* denied, const size_t count) {
        if (count == 0 || count > 4) {
            return false;
        }
        if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
            return false;
        }
        struct ::sock_filter filter[12]{};
        size_t index = 0;
        filter[index++] = BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct ::seccomp_data, nr));
        for (size_t i = 0; i < count; ++i) {
            filter[index++] = BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, static_cast<unsigned int>(denied[i]), 0, 1);
            filter[index++] = BPF_STMT(BPF_RET | BPF_K,
                                       SECCOMP_RET_ERRNO | (static_cast<unsigned int>(EPERM) & SECCOMP_RET_DATA));
        }
        filter[index++] = BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
        struct ::sock_fprog program{};
        program.len = static_cast<unsigned short>(index);
        program.filter = filter;
        return ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
    }

    void report_daemonize(const int fd, const string& work_dir, const int close_fd, bool limit_descriptors,
                          const int deny_mode) {
        if (close_fd == 0) {
            const int marker = ::open("/dev/zero", O_RDONLY);
            if (marker >= 0) {
                ::dup2(marker, 1);
                if (marker != 1) {
                    ::close(marker);
                }
            }
        }
        if (close_fd >= 0) {
            ::close(close_fd);
        }
        struct ::rlimit saved_limit{};
        if (limit_descriptors && ::getrlimit(RLIMIT_NOFILE, &saved_limit) == 0) {
            struct ::rlimit limited = saved_limit;
            limited.rlim_cur = 0;
            if (::setrlimit(RLIMIT_NOFILE, &limited) != 0) {
                limit_descriptors = false;
            }
        } else {
            limit_descriptors = false;
        }
        bool filter_ok = true;
        if (deny_mode == 1) {
            long denied[3]{};
            size_t denied_count = 0;
#    ifdef SYS_clone
            denied[denied_count++] = SYS_clone;
#    endif
#    ifdef SYS_clone3
            denied[denied_count++] = SYS_clone3;
#    endif
#    ifdef SYS_fork
            denied[denied_count++] = SYS_fork;
#    endif
            filter_ok = install_syscall_deny_filter(denied, denied_count);
        } else if (deny_mode == 2) {
#    ifdef SYS_setsid
            long denied[1] = {SYS_setsid};
            filter_ok = install_syscall_deny_filter(denied, 1);
#    else
            filter_ok = false;
#    endif
        }
        if (limit_descriptors && !filter_ok) {
            ::setrlimit(RLIMIT_NOFILE, &saved_limit);
        }
        if (!filter_ok) {
            char skipped[6] = {'s', '0', '0', '0', '0', '0'};
            ::write(fd, skipped, sizeof(skipped));
            ::close(fd);
            ::exit(0);
        }
        neforce::daemon service;
        const bool ok = service.daemonize(path{work_dir});
        if (limit_descriptors) {
            ::setrlimit(RLIMIT_NOFILE, &saved_limit);
        }
        char report[6]{};
        report[0] = ok ? '1' : '0';
        for (int i = 0; i < 3; ++i) {
            report[1 + i] = ::fcntl(i, F_GETFD) >= 0 ? '1' : '0';
        }
        struct ::stat first{};
        struct ::stat second{};
        struct ::stat third{};
        if (::fstat(0, &first) == 0) {
            if (::fstat(1, &second) == 0 && first.st_dev == second.st_dev && first.st_ino == second.st_ino &&
                first.st_rdev == second.st_rdev) {
                report[4] = '1';
            }
            if (::fstat(2, &third) == 0 && first.st_dev == third.st_dev && first.st_ino == third.st_ino &&
                first.st_rdev == third.st_rdev) {
                report[5] = '1';
            }
        }
        ::write(fd, report, sizeof(report));
        ::close(fd);
        ::exit(0);
    }

    bool run_daemonize_probe(const string& work_dir, const int close_fd, char (&report)[6],
                             const bool limit_descriptors = false, const int deny_mode = 0) {
        int pipe_fds[2] = {-1, -1};
        if (::pipe(pipe_fds) != 0) {
            return false;
        }
        const ::pid_t child = ::fork();
        if (child < 0) {
            ::close(pipe_fds[0]);
            ::close(pipe_fds[1]);
            return false;
        }
        if (child == 0) {
            ::close(pipe_fds[0]);
            report_daemonize(pipe_fds[1], work_dir, close_fd, limit_descriptors, deny_mode);
            ::_exit(0);
        }
        ::close(pipe_fds[1]);
        ::pollfd entry{};
        entry.fd = pipe_fds[0];
        entry.events = POLLIN;
        const int ready = ::poll(&entry, 1, 5000);
        ssize_t count = 0;
        if (ready > 0) {
            count = ::read(pipe_fds[0], report, 6);
        }
        ::close(pipe_fds[0]);
        int status = 0;
        ::waitpid(child, &status, 0);
        return count == 6;
    }
} // namespace


class DaemonTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (environment::exists("NOTIFY_SOCKET")) {
            original_socket_value_ = environment::get("NOTIFY_SOCKET");
        }
        environment::unset("NOTIFY_SOCKET");
    }

    void TearDown() override {
        if (!original_socket_value_.empty()) {
            environment::set("NOTIFY_SOCKET", original_socket_value_);
        }
    }

    string original_socket_value_;
};

TEST_F(DaemonTest, NotifyReady_NoThrow) { EXPECT_NO_THROW(neforce::daemon::notify_ready()); }

TEST_F(DaemonTest, NotifyStatus_NoThrow) { EXPECT_NO_THROW(neforce::daemon::notify_status("test status message")); }

TEST_F(DaemonTest, NotifyWatchdog_NoThrow) { EXPECT_NO_THROW(neforce::daemon::notify_watchdog()); }

#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(DaemonTest, WritePidFileLifecycleAndLocking) {
    string directory = environment::get("TMPDIR");
    if (directory.empty()) {
        directory = "/tmp";
    }
    const path path_text =
            path{directory + "/neforce_daemon_" + to_string(static_cast<int64_t>(process::current_id())) + "_" +
                 to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count())) + ".pid"};
    filesystem::remove(path_text);

    EXPECT_FALSE(neforce::daemon::is_pid_file_locked(path_text));
    neforce::daemon owner;
    ASSERT_TRUE(owner.write_pid_file(path_text));
    {
        neforce::daemon contender;
        EXPECT_FALSE(contender.write_pid_file(path_text));
    }
    EXPECT_TRUE(neforce::daemon::is_pid_file_locked(path_text));
    owner.remove_pid_file();
    EXPECT_FALSE(neforce::daemon::is_pid_file_locked(path_text));
    EXPECT_THROW(owner.write_pid_file(path{"/nonexistent_neforce_directory/daemon.pid"}), daemon_exception);

    {
        file unlocked(path(path_text), false, file_access::write, file_shared::share_read_write,
                      file_creation::create_force);
        ASSERT_TRUE(unlocked.is_opened());
        unlocked.close();
    }
    EXPECT_FALSE(neforce::daemon::is_pid_file_locked(path_text));
    filesystem::remove(path(path_text));
    owner.remove_pid_file();
}

TEST_F(DaemonTest, ChildBookkeepingTracksAddRemoveAndStatus) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    EXPECT_FALSE(service.add_child(config));
    config.name = "worker";
    config.executable = path{"/bin/true"};
    config.args = {"arg1"};
    EXPECT_TRUE(service.add_child(config));
    EXPECT_FALSE(service.add_child(config));

    const auto status = service.get_child_status("worker");
    EXPECT_EQ(status.name, "worker");
    EXPECT_FALSE(status.running);
    EXPECT_EQ(status.pid, 0);
    EXPECT_EQ(status.exit_code, 0);
    EXPECT_EQ(status.restart_count, 0);

    const auto missing = service.get_child_status("missing");
    EXPECT_TRUE(missing.name.empty());
    EXPECT_EQ(missing.pid, 0);

    const auto all = service.all_child_statuses();
    ASSERT_EQ(all.size(), 1u);
    EXPECT_EQ(all[0].name, "worker");

    service.remove_child("missing");
    EXPECT_EQ(service.all_child_statuses().size(), 1u);
    service.remove_child("worker");
    EXPECT_TRUE(service.all_child_statuses().empty());
    service.remove_child("worker");
}

TEST_F(DaemonTest, RunStartsAndStopsChildrenInvokingCallbacks) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sleep"};
    config.args = {"30"};
    config.capture_output = true;
    config.work_dir = path{"/tmp"};
    config.envs.push_back({"NEFORCE_DAEMON_TEST", "1"});
    config.max_restarts = 0;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    bool started = false;
    bool stopped = false;
    service.on_start([&started, &service] {
        started = true;
        service.request_shutdown();
    });
    service.on_stop([&stopped] { stopped = true; });
    EXPECT_EQ(service.run(), 0);
    EXPECT_TRUE(started);
    EXPECT_TRUE(stopped);
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
    const auto status = service.get_child_status("worker");
    EXPECT_FALSE(status.running);
    EXPECT_EQ(status.pid, 0);
    auto& mgr = system_signal::instance();
    mgr.unsubscribe(system_signal::signal::terminate);
    mgr.unsubscribe(system_signal::signal::interrupt);
    mgr.unsubscribe(system_signal::signal::hangup);
}

TEST_F(DaemonTest, RunReportsChildExitAndRestartsConfiguredChild) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 1;
    config.restart_delay = 0;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    string exited_name;
    int exited_code = -99;
    service.on_child_exit([&](const string& name, const int code) {
        exited_name = name;
        exited_code = code;
        service.request_shutdown();
    });
    EXPECT_EQ(service.run(), 0);
    EXPECT_EQ(exited_name, "worker");
    (void) exited_code;
    const auto status = service.get_child_status("worker");
    EXPECT_EQ(status.restart_count, 1);
    EXPECT_FALSE(status.running);
    auto& mgr = system_signal::instance();
    mgr.unsubscribe(system_signal::signal::terminate);
    mgr.unsubscribe(system_signal::signal::interrupt);
    mgr.unsubscribe(system_signal::signal::hangup);
}

TEST_F(DaemonTest, WatchdogTimeoutRequestsShutdown) {
    neforce::daemon service;
    service.set_watchdog_timeout(10);
    bool stopped = false;
    service.on_stop([&stopped] { stopped = true; });
    EXPECT_EQ(service.run(), 0);
    EXPECT_TRUE(stopped);
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
    auto& mgr = system_signal::instance();
    mgr.unsubscribe(system_signal::signal::terminate);
    mgr.unsubscribe(system_signal::signal::interrupt);
    mgr.unsubscribe(system_signal::signal::hangup);
}

TEST_F(DaemonTest, NotifyFunctionsHandleUnreachableSocketPath) {
    environment::set("NOTIFY_SOCKET", "/tmp/neforce_missing_notify_socket_xyz");
    EXPECT_NO_THROW(neforce::daemon::notify_ready());
    EXPECT_NO_THROW(neforce::daemon::notify_status("status"));
    EXPECT_NO_THROW(neforce::daemon::notify_watchdog());
    environment::unset("NOTIFY_SOCKET");
}

TEST_F(DaemonTest, NotifyFunctions_EmptySocketPathNoThrow) {
    environment::set("NOTIFY_SOCKET", "");
    EXPECT_NO_THROW(neforce::daemon::notify_ready());
    EXPECT_NO_THROW(neforce::daemon::notify_status("status"));
    EXPECT_NO_THROW(neforce::daemon::notify_watchdog());
    environment::unset("NOTIFY_SOCKET");
}

TEST_F(DaemonTest, NotifyReady_DeliversDatagramToNotifySocket) {
    string directory = environment::get("TMPDIR");
    if (directory.empty()) {
        directory = "/tmp";
    }
    const string socket_path =
            directory + "/neforce_notify_" + to_string(static_cast<int64_t>(process::current_id())) + "_" +
            to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count())) + ".sock";
    ::unlink(socket_path.data());
    const int server = ::socket(AF_UNIX, SOCK_DGRAM, 0);
    ASSERT_GE(server, 0);
    struct ::sockaddr_un address{};
    address.sun_family = AF_UNIX;
    for (size_t i = 0; i < socket_path.size() && i < sizeof(address.sun_path) - 1; ++i) {
        address.sun_path[i] = socket_path.data()[i];
    }
    ASSERT_EQ(::bind(server, reinterpret_cast<struct ::sockaddr*>(&address), sizeof(address)), 0);
    environment::set("NOTIFY_SOCKET", socket_path);
    {
        stdin_scope scope;
        neforce::daemon::notify_ready();
    }
    environment::unset("NOTIFY_SOCKET");
    ::pollfd entry{};
    entry.fd = server;
    entry.events = POLLIN;
    const int ready = ::poll(&entry, 1, 1000);
    EXPECT_GT(ready, 0);
    if (ready > 0) {
        char buffer[64]{};
        const ssize_t count = ::recv(server, buffer, sizeof(buffer) - 1, 0);
        EXPECT_GT(count, 0);
        if (count > 0) {
            EXPECT_EQ(string(buffer, static_cast<size_t>(count)), "READY=1");
        }
    }
    ::close(server);
    ::unlink(socket_path.data());
}

TEST_F(DaemonTest, WritePidFile_HandlesLowestDescriptor) {
    stdin_scope scope;
    const path path_text = temp_pid_path("fd0");
    filesystem::remove(path(path_text));
    neforce::daemon owner;
    bool written = false;
    EXPECT_NO_THROW(written = owner.write_pid_file(path_text));
    EXPECT_TRUE(written);
    EXPECT_TRUE(neforce::daemon::is_pid_file_locked(path_text));
    owner.remove_pid_file();
    EXPECT_FALSE(path(path_text).exists());
    EXPECT_FALSE(neforce::daemon::is_pid_file_locked(path_text));
    filesystem::remove(path(path_text));
}

TEST_F(DaemonTest, IsPidFileLocked_DetectsLockWithLowestDescriptor) {
    const path path_text = temp_pid_path("lock0");
    filesystem::remove(path(path_text));
    const int lock_fd = ::open(path_text.data(), O_CREAT | O_RDWR, 0644);
    ASSERT_GE(lock_fd, 0);
    ASSERT_EQ(::flock(lock_fd, LOCK_EX | LOCK_NB), 0);
    {
        stdin_scope scope;
        EXPECT_TRUE(neforce::daemon::is_pid_file_locked(path_text));
    }
    ::flock(lock_fd, LOCK_UN);
    ::close(lock_fd);
    filesystem::remove(path(path_text));
}

TEST_F(DaemonTest, Daemonize_DetachesChildAndRedirectsDescriptors) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", -1, report));
    EXPECT_EQ(report[0], '1');
    EXPECT_EQ(report[1], '1');
    EXPECT_EQ(report[2], '1');
    EXPECT_EQ(report[3], '1');
    EXPECT_EQ(report[4], '1');
    EXPECT_EQ(report[5], '1');
}

TEST_F(DaemonTest, Daemonize_ClosesStdinAndStillRedirectsDescriptors) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", 0, report));
    EXPECT_EQ(report[0], '1');
    EXPECT_EQ(report[1], '1');
    EXPECT_EQ(report[2], '1');
    EXPECT_EQ(report[3], '1');
    EXPECT_EQ(report[4], '1');
    EXPECT_EQ(report[5], '1');
}

TEST_F(DaemonTest, Daemonize_ClosesStderrAndStillRedirectsDescriptors) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", 2, report));
    EXPECT_EQ(report[0], '1');
    EXPECT_EQ(report[1], '1');
    EXPECT_EQ(report[2], '1');
    EXPECT_EQ(report[3], '1');
    EXPECT_EQ(report[4], '1');
    EXPECT_EQ(report[5], '1');
}

TEST_F(DaemonTest, Daemonize_InvalidWorkDirectoryIsIgnored) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/nonexistent_neforce_daemon_directory_xyz", -1, report));
    EXPECT_EQ(report[0], '1');
    EXPECT_EQ(report[1], '1');
    EXPECT_EQ(report[2], '1');
    EXPECT_EQ(report[3], '1');
    EXPECT_EQ(report[4], '1');
    EXPECT_EQ(report[5], '1');
}

TEST_F(DaemonTest, RunInBackground_ReportsRunningChildrenAndStatuses) {
    neforce::daemon service;
    service.set_watchdog_timeout(60000);
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sleep"};
    config.args = {"30"};
    config.max_restarts = 0;
    config.health_check_interval = 600;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    EXPECT_THROW(service.run(), daemon_exception);
    const auto status = service.get_child_status("worker");
    EXPECT_TRUE(status.running);
    EXPECT_GT(status.pid, 0);
    const auto all = service.all_child_statuses();
    EXPECT_EQ(all.size(), 1u);
    if (!all.empty()) {
        EXPECT_TRUE(all[0].running);
        EXPECT_GT(all[0].pid, 0);
    }
    neforce::daemon::child_config extra;
    extra.name = "extra";
    extra.executable = path{"/bin/true"};
    extra.max_restarts = 0;
    EXPECT_TRUE(service.add_child(extra));
    service.request_reload();
    this_thread::sleep_for(milliseconds(1300));
    service.remove_child("worker");
    EXPECT_TRUE(service.get_child_status("worker").name.empty());
    EXPECT_EQ(service.all_child_statuses().size(), 1u);
    service.request_shutdown();
    runner.join();
    EXPECT_EQ(run_result, 0);
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
    const auto extra_status = service.get_child_status("extra");
    EXPECT_FALSE(extra_status.running);
    EXPECT_EQ(extra_status.pid, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RunInBackground_ReloadCallbackHandlesSighup) {
    sighup_default_guard sighup_guard;
    neforce::daemon service;
    atomic<int> reload_calls{0};
    service.on_reload([&reload_calls]() -> bool {
        ++reload_calls;
        return true;
    });
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    EXPECT_EQ(::raise(SIGHUP), 0);
    for (int i = 0; i < 300 && reload_calls.load() == 0; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    service.request_shutdown();
    runner.join();
    EXPECT_GT(reload_calls.load(), 0);
    EXPECT_EQ(run_result, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RunInBackground_ReloadCallbackReturningFalseStops) {
    neforce::daemon service;
    atomic<int> reload_calls{0};
    service.on_reload([&reload_calls]() -> bool {
        ++reload_calls;
        return false;
    });
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    service.request_reload();
    runner.join();
    EXPECT_EQ(run_result, 0);
    EXPECT_EQ(reload_calls.load(), 1);
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RequestReload_WhenStoppedLeavesStateStopped) {
    neforce::daemon service;
    service.request_reload();
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
}

TEST_F(DaemonTest, RunInBackground_ChildExitWithoutRestartIsRecorded) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 0;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    bool observed = false;
    for (int i = 0; i < 300 && !observed; ++i) {
        const auto status = service.get_child_status("worker");
        if (!status.running) {
            observed = true;
            EXPECT_EQ(status.pid, 0);
            break;
        }
        this_thread::sleep_for(milliseconds(10));
    }
    service.request_shutdown();
    runner.join();
    EXPECT_TRUE(observed);
    EXPECT_EQ(run_result, 0);
    EXPECT_EQ(service.get_child_status("worker").restart_count, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RestartBoundary_StopsAtMaxRestarts) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 1;
    config.restart_delay = 0;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    atomic<int> exits{0};
    service.on_child_exit([&service, &exits](const string&, int) {
        if (++exits == 2) {
            service.request_shutdown();
        }
    });
    EXPECT_EQ(service.run(), 0);
    EXPECT_EQ(exits.load(), 2);
    EXPECT_EQ(service.get_child_status("worker").restart_count, 1);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, Watchdog_DisabledAtRuntimeDoesNotStopDaemon) {
    neforce::daemon service;
    service.set_watchdog_timeout(1000);
    service.on_start([&service] { service.set_watchdog_timeout(0); });
    int run_result = -1;
    atomic<bool> finished{false};
    thread runner([&service, &run_result, &finished] {
        run_result = service.run();
        finished.store(true);
    });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    this_thread::sleep_for(milliseconds(1200));
    const bool stopped_early = finished.load();
    service.request_shutdown();
    runner.join();
    EXPECT_FALSE(stopped_early);
    EXPECT_EQ(run_result, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, Watchdog_NotEnabledWhenTimeoutStartsAtZero) {
    neforce::daemon service;
    service.set_watchdog_timeout(0);
    service.on_start([&service] { service.set_watchdog_timeout(10); });
    int run_result = -1;
    atomic<bool> finished{false};
    thread runner([&service, &run_result, &finished] {
        run_result = service.run();
        finished.store(true);
    });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    this_thread::sleep_for(milliseconds(1200));
    const bool stopped_early = finished.load();
    service.request_shutdown();
    runner.join();
    EXPECT_FALSE(stopped_early);
    EXPECT_EQ(run_result, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, ThrowingOnStart_UnwindsWithoutLeavingHandlersActive) {
    {
        neforce::daemon service;
        service.on_start([] { throw daemon_exception("startup failure"); });
        EXPECT_THROW(service.run(), daemon_exception);
        EXPECT_EQ(service.state(), neforce::daemon::state::starting);
    }
    cleanup_daemon_signals();
    EXPECT_FALSE(system_signal::instance().is_running());
}

TEST_F(DaemonTest, RunWithDisappearingExecutable_RecordsRestartFailure) {
    string directory = environment::get("TMPDIR");
    if (directory.empty()) {
        directory = "/tmp";
    }
    const path script_path =
            path{directory + "/neforce_daemon_script_" + to_string(static_cast<int64_t>(process::current_id())) + "_" +
                 to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count())) + ".sh"};
    ::unlink(script_path.data());
    const int fd = ::open(script_path.data(), O_CREAT | O_WRONLY | O_TRUNC, 0755);
    ASSERT_GE(fd, 0);
    const char script_text[] = "#!/bin/sh\nexit 0\n";
    ASSERT_EQ(::write(fd, script_text, sizeof(script_text) - 1), static_cast<ssize_t>(sizeof(script_text) - 1));
    ::close(fd);
    {
        process probe;
        bool launched = true;
        try {
            probe.start(script_path);
        } catch (...) {
            launched = false;
        }
        if (!launched) {
            filesystem::remove(script_path);
            GTEST_SKIP() << "temporary directory does not allow execution";
        }
        EXPECT_EQ(probe.wait(2000), 0);
    }
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = script_path;
    config.max_restarts = 1;
    config.restart_delay = 0;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    atomic<bool> exit_seen{false};
    service.on_child_exit([&script_path, &exit_seen](const string&, int) {
        ::unlink(script_path.data());
        exit_seen.store(true);
    });
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        filesystem::remove(path(script_path));
        FAIL() << "daemon did not reach running state";
    }
    for (int i = 0; i < 300 && !exit_seen.load(); ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    this_thread::sleep_for(milliseconds(150));
    service.request_shutdown();
    runner.join();
    EXPECT_TRUE(exit_seen.load());
    EXPECT_EQ(run_result, 0);
    const auto status = service.get_child_status("worker");
    EXPECT_EQ(status.restart_count, 0);
    EXPECT_FALSE(status.running);
    EXPECT_EQ(status.pid, 0);
    filesystem::remove(path(script_path));
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, NotifyReady_SocketFailureIsHandled) {
    environment::set("NOTIFY_SOCKET", "/tmp/neforce_missing_notify_socket_xyz");
    struct ::rlimit original{};
    ASSERT_EQ(::getrlimit(RLIMIT_NOFILE, &original), 0);
    struct ::rlimit limited = original;
    limited.rlim_cur = 0;
    ASSERT_EQ(::setrlimit(RLIMIT_NOFILE, &limited), 0);
    neforce::daemon::notify_ready();
    neforce::daemon::notify_status("status");
    neforce::daemon::notify_watchdog();
    ASSERT_EQ(::setrlimit(RLIMIT_NOFILE, &original), 0);
    environment::unset("NOTIFY_SOCKET");
}

TEST_F(DaemonTest, Daemonize_DescriptorLimitFailureStillSucceeds) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", -1, report, true));
    EXPECT_EQ(report[0], '1');
    EXPECT_EQ(report[1], '1');
    EXPECT_EQ(report[2], '1');
    EXPECT_EQ(report[3], '1');
}

TEST_F(DaemonTest, ShutdownHandler_ReactsToTerminateSignal) {
    neforce::daemon service;
    atomic<bool> stopped{false};
    service.on_stop([&stopped] { stopped.store(true); });
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    EXPECT_EQ(::raise(SIGTERM), 0);
    runner.join();
    EXPECT_EQ(run_result, 0);
    EXPECT_TRUE(stopped.load());
    EXPECT_EQ(service.state(), neforce::daemon::state::stopped);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RunWithHealthCheckEnabled_DetectsExitedChild) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 0;
    config.health_check_interval = 500;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    atomic<bool> exited{false};
    service.on_child_exit([&service, &exited](const string&, int) {
        exited.store(true);
        service.request_shutdown();
    });
    EXPECT_EQ(service.run(), 0);
    EXPECT_TRUE(exited.load());
    EXPECT_EQ(service.get_child_status("worker").restart_count, 0);
    cleanup_daemon_signals();
}
TEST_F(DaemonTest, Daemonize_ForkFailureReturnsFalse) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", -1, report, false, 1));
    if (report[0] == 's') {
        GTEST_SKIP() << "seccomp filter unavailable";
    }
    EXPECT_EQ(report[0], '0');
}

TEST_F(DaemonTest, Daemonize_SessionCreationFailureReturnsFalse) {
    char report[6]{};
    ASSERT_TRUE(run_daemonize_probe("/tmp", -1, report, false, 2));
    if (report[0] == 's') {
        GTEST_SKIP() << "seccomp filter unavailable";
    }
    EXPECT_EQ(report[0], '0');
}
TEST_F(DaemonTest, RunTeardown_RestoresPreviousSignalHandlers) {
    static volatile sig_atomic_t custom_called = 0;
    custom_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction custom{};
    custom.sa_handler = [](int) { custom_called = 1; };
    sigemptyset(&custom.sa_mask);
    custom.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGTERM, &custom, &previous), 0);
    struct ::sigaction previous_interrupt{};
    struct ::sigaction previous_hangup{};
    ASSERT_EQ(::sigaction(SIGINT, nullptr, &previous_interrupt), 0);
    ASSERT_EQ(::sigaction(SIGHUP, nullptr, &previous_hangup), 0);
    {
        neforce::daemon service;
        service.on_start([&service] { service.request_shutdown(); });
        EXPECT_EQ(service.run(), 0);
    }
    struct ::sigaction current{};
    struct ::sigaction current_interrupt{};
    struct ::sigaction current_hangup{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &current), 0);
    ASSERT_EQ(::sigaction(SIGINT, nullptr, &current_interrupt), 0);
    ASSERT_EQ(::sigaction(SIGHUP, nullptr, &current_hangup), 0);
    EXPECT_TRUE(current.sa_handler == custom.sa_handler);
    EXPECT_TRUE(current_interrupt.sa_handler == previous_interrupt.sa_handler);
    EXPECT_TRUE(current_hangup.sa_handler == previous_hangup.sa_handler);
    ASSERT_EQ(::raise(SIGTERM), 0);
    EXPECT_EQ(custom_called, 1);
    ::sigaction(SIGTERM, &previous, nullptr);
}

TEST_F(DaemonTest, RunOnStartThrows_RestoresPreviousSignalHandlers) {
    static volatile sig_atomic_t custom_called = 0;
    custom_called = 0;
    struct ::sigaction previous{};
    struct ::sigaction custom{};
    custom.sa_handler = [](int) { custom_called = 1; };
    sigemptyset(&custom.sa_mask);
    custom.sa_flags = SA_RESTART;
    ASSERT_EQ(::sigaction(SIGTERM, &custom, &previous), 0);
    {
        neforce::daemon service;
        service.on_start([] { throw daemon_exception("startup failure"); });
        EXPECT_THROW(service.run(), daemon_exception);
        EXPECT_EQ(service.state(), neforce::daemon::state::starting);
        EXPECT_FALSE(system_signal::instance().is_running());
    }
    struct ::sigaction current{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &current), 0);
    EXPECT_TRUE(current.sa_handler == custom.sa_handler);
    ASSERT_EQ(::raise(SIGTERM), 0);
    EXPECT_EQ(custom_called, 1);
    ::sigaction(SIGTERM, &previous, nullptr);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RunTeardown_KeepsExternalSubscriber) {
    struct ::sigaction original{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &original), 0);
    neforce::daemon service;
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    if (!wait_for_daemon_state(service, neforce::daemon::state::running)) {
        service.request_shutdown();
        runner.join();
        ::sigaction(SIGTERM, &original, nullptr);
        cleanup_daemon_signals();
        FAIL() << "daemon did not reach running state";
    }
    atomic<int> external_calls{0};
    system_signal::instance().subscribe(system_signal::signal::terminate,
                                        [&external_calls](system_signal::notification, void*) -> bool {
                                            external_calls.fetch_add(1);
                                            return true;
                                        });
    service.request_shutdown();
    runner.join();
    EXPECT_EQ(run_result, 0);
    struct ::sigaction current{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &current), 0);
    const bool active =
            current.sa_handler != SIG_DFL && current.sa_handler != SIG_IGN && (current.sa_flags & SA_SIGINFO) != 0;
    EXPECT_TRUE(active);
    if (active) {
        system_signal::instance().start_monitoring();
        EXPECT_EQ(::raise(SIGTERM), 0);
        for (int i = 0; i < 100 && external_calls.load() == 0; ++i) {
            this_thread::sleep_for(milliseconds(10));
        }
        system_signal::instance().stop_monitoring();
        EXPECT_EQ(external_calls.load(), 1);
    }
    system_signal::instance().unsubscribe(system_signal::signal::terminate);
    ::sigaction(SIGTERM, &original, nullptr);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, OnChildExitCallbackCanReenterDaemon) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 1;
    config.restart_delay = 100;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    atomic<bool> callback_called{false};
    atomic<bool> status_observed{false};
    atomic<bool> added_replacement{false};
    service.on_child_exit([&](const string& name, int) {
        const auto status = service.get_child_status(name);
        status_observed.store(status.name == name && !status.running && status.pid == 0);
        service.remove_child(name);
        neforce::daemon::child_config replacement;
        replacement.name = "replacement";
        replacement.executable = path{"/bin/true"};
        replacement.max_restarts = 0;
        added_replacement.store(service.add_child(replacement));
        callback_called.store(true);
        service.request_shutdown();
    });
    EXPECT_EQ(service.run(), 0);
    EXPECT_TRUE(callback_called.load());
    EXPECT_TRUE(status_observed.load());
    EXPECT_TRUE(added_replacement.load());
    const auto remaining = service.all_child_statuses();
    ASSERT_EQ(remaining.size(), 1u);
    EXPECT_EQ(remaining[0].name, "replacement");
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, ChildRestartDelayDoesNotBlockStatusQueries) {
    neforce::daemon service;
    neforce::daemon::child_config config;
    config.name = "worker";
    config.executable = path{"/bin/sh"};
    config.args = {"-c", "exit 0"};
    config.max_restarts = 1;
    config.restart_delay = 500;
    config.graceful_timeout = 1000;
    ASSERT_TRUE(service.add_child(config));
    atomic<bool> exited{false};
    service.on_child_exit([&service, &exited](const string&, int) {
        exited.store(true);
        service.request_shutdown();
    });
    atomic<bool> queried{false};
    thread observer([&] {
        for (int i = 0; i < 1000 && !exited.load(); ++i) {
            this_thread::sleep_for(milliseconds(2));
        }
        const auto status = service.get_child_status("worker");
        queried.store(status.name == "worker");
    });
    int run_result = -1;
    thread runner([&service, &run_result] { run_result = service.run(); });
    for (int i = 0; i < 1000 && !exited.load(); ++i) {
        this_thread::sleep_for(milliseconds(2));
    }
    const bool saw_exit = exited.load();
    for (int i = 0; i < 200 && !queried.load(); ++i) {
        this_thread::sleep_for(milliseconds(2));
    }
    const bool timely = queried.load();
    service.request_shutdown();
    runner.join();
    observer.join();
    EXPECT_TRUE(saw_exit);
    EXPECT_TRUE(timely);
    EXPECT_EQ(run_result, 0);
    cleanup_daemon_signals();
}

TEST_F(DaemonTest, RunTeardown_PreservesPreexistingSubscriber) {
    struct ::sigaction original{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &original), 0);
    atomic<int> external_calls{0};
    system_signal::instance().subscribe(system_signal::signal::terminate,
                                        [&external_calls](system_signal::notification, void*) -> bool {
                                            external_calls.fetch_add(1);
                                            return true;
                                        });
    {
        neforce::daemon service;
        service.on_start([&service] { service.request_shutdown(); });
        EXPECT_EQ(service.run(), 0);
    }
    struct ::sigaction current{};
    ASSERT_EQ(::sigaction(SIGTERM, nullptr, &current), 0);
    const bool active =
            current.sa_handler != SIG_DFL && current.sa_handler != SIG_IGN && (current.sa_flags & SA_SIGINFO) != 0;
    EXPECT_TRUE(active);
    if (active) {
        system_signal::instance().start_monitoring();
        EXPECT_EQ(::raise(SIGTERM), 0);
        for (int i = 0; i < 100 && external_calls.load() == 0; ++i) {
            this_thread::sleep_for(milliseconds(10));
        }
        system_signal::instance().stop_monitoring();
        EXPECT_EQ(external_calls.load(), 1);
    }
    system_signal::instance().unsubscribe(system_signal::signal::terminate);
    ::sigaction(SIGTERM, &original, nullptr);
    cleanup_daemon_signals();
}
#endif
