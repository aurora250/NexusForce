#include <NeForce/network/icmp/icmp_socket.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
#include "../../../helper/utils.hpp"
using namespace neforce;
using namespace neforce::icmp;

class IcmpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IcmpSocketTest, DefaultConstructor) {
    icmp_socket sock;
    EXPECT_FALSE(sock.is_open());
}

TEST_F(IcmpSocketTest, PingInvalidIpThrows) {
    icmp_socket sock;
    ip_address invalid;
    EXPECT_THROW(ignore = sock.ping(invalid, milliseconds(100)), value_exception);
}

TEST_F(IcmpSocketTest, PingIpv6Throws) {
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    EXPECT_THROW(ignore = sock.ping(*ip, milliseconds(100)), value_exception);
}

TEST_F(IcmpSocketTest, TracerouteInvalidIpThrows) {
    icmp_socket sock;
    ip_address invalid;
    EXPECT_THROW(ignore = sock.traceroute(invalid), value_exception);
}

TEST_F(IcmpSocketTest, TracerouteIpv6Throws) {
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    EXPECT_THROW(ignore = sock.traceroute(*ip), value_exception);
}

TEST_F(IcmpSocketTest, OpenRequiresRoot) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    EXPECT_NO_THROW(sock.open());
    EXPECT_TRUE(sock.is_open());
}

TEST_F(IcmpSocketTest, PingLocalhost) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    auto result = sock.ping(dest, milliseconds(500));
    EXPECT_TRUE(result.success);
    EXPECT_GE(result.rtt.count(), 0);
}

TEST_F(IcmpSocketTest, AsyncPingInvalidIpDeliversError) {
    reactor ioc;
    icmp_socket sock;
    ip_address invalid;
    const auto outcome = test::run(ioc, sock.async_ping(invalid, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingIpv6DeliversError) {
    reactor ioc;
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    const auto outcome = test::run(ioc, sock.async_ping(*ip, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingUnopenedSocketDeliversError) {
    reactor ioc;
    icmp_socket sock;
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto outcome = test::run(ioc, sock.async_ping(dest, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingLoopbackSucceeds) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto outcome = test::run(ioc, sock.async_ping(dest, milliseconds(1000)), seconds(3));
    ASSERT_TRUE(outcome);
    EXPECT_TRUE(outcome->success);
    EXPECT_GE(outcome->rtt.count(), 0);
}

TEST_F(IcmpSocketTest, AsyncPingTimeoutReportsUnsuccessful) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::parse("192.0.2.1", ports::undef);
    ASSERT_TRUE(dest.has_value());
    const auto outcome = test::run(ioc, sock.async_ping(*dest, milliseconds(200)), seconds(3));
    ASSERT_TRUE(outcome);
    EXPECT_FALSE(outcome->success);
}

TEST_F(IcmpSocketTest, ChecksumProducesValidResult) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    char payload[] = "checksum-test";
    auto result = sock.ping(dest, milliseconds(500), 0, payload, sizeof(payload));
    EXPECT_TRUE(result.success);
    EXPECT_GT(result.reply_size, 0u);
}
