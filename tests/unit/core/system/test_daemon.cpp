#include <NeForce/core/system/daemon.hpp>
#include <NeForce/core/system/environment.hpp>
#include <gtest/gtest.h>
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
