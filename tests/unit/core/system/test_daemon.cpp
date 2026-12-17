#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/system/environment.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/file/file.hpp>
#    include <NeForce/core/file/filesystem.hpp>
#    include <NeForce/core/string/to_string.hpp>
#    include <NeForce/core/system/process.hpp>
#    include <NeForce/core/time/clocks.hpp>
#endif
using namespace neforce;
#ifdef NEFORCE_PLATFORM_LINUX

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

TEST_F(DaemonTest, NotifyReady_NoThrow) { EXPECT_NO_THROW(daemon::notify_ready()); }

TEST_F(DaemonTest, NotifyStatus_NoThrow) { EXPECT_NO_THROW(daemon::notify_status("test status message")); }

TEST_F(DaemonTest, NotifyWatchdog_NoThrow) { EXPECT_NO_THROW(daemon::notify_watchdog()); }

#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(DaemonTest, WritePidFileLifecycleAndLocking) {
    string directory = environment::get("TMPDIR");
    if (directory.empty()) {
        directory = "/tmp";
    }
    const string path_text =
            directory + "/neforce_daemon_" + to_string(static_cast<int64_t>(process::current_id())) + "_" +
            to_string(static_cast<int64_t>(steady_clock::now().since_epoch().to_milli().count())) + ".pid";
    filesystem::remove(path(path_text));

    EXPECT_FALSE(daemon::is_pid_file_locked(path_text));
    neforce::daemon owner;
    ASSERT_TRUE(owner.write_pid_file(path_text));
    {
        neforce::daemon contender;
        EXPECT_FALSE(contender.write_pid_file(path_text));
    }
    EXPECT_TRUE(daemon::is_pid_file_locked(path_text));
    owner.remove_pid_file();
    EXPECT_FALSE(daemon::is_pid_file_locked(path_text));
    EXPECT_THROW(owner.write_pid_file("/nonexistent_neforce_directory/daemon.pid"), daemon_exception);

    {
        file unlocked(path(path_text), false, file_access::write, file_shared::share_read_write,
                      file_creation::create_force);
        ASSERT_TRUE(unlocked.is_opened());
        unlocked.close();
    }
    EXPECT_FALSE(daemon::is_pid_file_locked(path_text));
    filesystem::remove(path(path_text));
    owner.remove_pid_file();
}

TEST_F(DaemonTest, ChildBookkeepingTracksAddRemoveAndStatus) {
    neforce::daemon service;
    daemon::child_config config;
    EXPECT_FALSE(service.add_child(config));
    config.name = "worker";
    config.executable = "/bin/true";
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
    daemon::child_config config;
    config.name = "worker";
    config.executable = "/bin/sleep";
    config.args = {"30"};
    config.capture_output = true;
    config.work_dir = "/tmp";
    config.envs.push_back({"NEFORCE_DAEMON_TEST", "1"});
    config.max_restarts = 0;
    config.graceful_timeout_ms = 1000;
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
    EXPECT_EQ(service.state(), daemon::state::stopped);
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
    daemon::child_config config;
    config.name = "worker";
    config.executable = "/bin/sh";
    config.args = {"-c", "exit 0"};
    config.max_restarts = 1;
    config.restart_delay_ms = 0;
    config.graceful_timeout_ms = 1000;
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
    EXPECT_EQ(service.state(), daemon::state::stopped);
    auto& mgr = system_signal::instance();
    mgr.unsubscribe(system_signal::signal::terminate);
    mgr.unsubscribe(system_signal::signal::interrupt);
    mgr.unsubscribe(system_signal::signal::hangup);
}

TEST_F(DaemonTest, NotifyFunctionsHandleUnreachableSocketPath) {
    environment::set("NOTIFY_SOCKET", "/tmp/neforce_missing_notify_socket_xyz");
    EXPECT_NO_THROW(daemon::notify_ready());
    EXPECT_NO_THROW(daemon::notify_status("status"));
    EXPECT_NO_THROW(daemon::notify_watchdog());
    environment::unset("NOTIFY_SOCKET");
}

#endif
