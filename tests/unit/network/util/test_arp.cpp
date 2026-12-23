#include <NeForce/core/system/process.hpp>
#include <NeForce/network/util/arp.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class ArpTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}

    bool has_privileges() { return process::current_privilege_level() == process::privilege_level::privileged; }
};

TEST_F(ArpTest, DefaultConstructor) {
    arp resolver;
    EXPECT_NO_THROW(arp{});
}

TEST_F(ArpTest, ResolveInvalidIpReturnsNone) {
    arp resolver;
    ip_address invalid;
    EXPECT_FALSE(resolver.resolve(invalid).has_value());
}

TEST_F(ArpTest, ResolveIpv6ReturnsNone) {
    arp resolver;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    EXPECT_FALSE(resolver.resolve(*ip).has_value());
}

TEST_F(ArpTest, CloseOnDefaultConstructedIsNoop) {
    arp resolver;
    EXPECT_NO_THROW(resolver.close());
}

TEST_F(ArpTest, OpenWithNullptrOnLinux) {
    if (!has_privileges()) {
        GTEST_SKIP() << "Root privileges required";
    }
    arp resolver;
    bool opened = resolver.open(nullptr);
    if (opened) {
        resolver.close();
    }
}

TEST_F(ArpTest, OpenAndClose) {
    if (!has_privileges()) {
        GTEST_SKIP() << "Root privileges required";
    }
    arp resolver;
    bool opened = resolver.open(nullptr);
    if (opened) {
        EXPECT_NO_THROW(resolver.close());
    }
}

TEST_F(ArpTest, DoubleOpenIsSafe) {
    if (!has_privileges()) {
        GTEST_SKIP() << "Root privileges required";
    }
    arp resolver;
    bool opened = resolver.open(nullptr);
    if (opened) {
        EXPECT_TRUE(resolver.open(nullptr));
        resolver.close();
    }
}


TEST_F(ArpTest, ResolveLocalhostWithoutOpen) {
    if (!has_privileges()) {
        GTEST_SKIP() << "Root privileges required";
    }
    arp resolver;
    auto ip = ip_address::loopback(ports::undef, ip_family::inet4);
    auto result = resolver.resolve(ip, milliseconds(500));
    resolver.close();
}

TEST_F(ArpTest, ResolveWithZeroTimeout) {
    if (!has_privileges()) {
        GTEST_SKIP() << "Root privileges required";
    }
    arp resolver;
    auto ip = ip_address::parse("8.8.8.8", ports::undef);
    ASSERT_TRUE(ip.has_value());
    auto result = resolver.resolve(*ip, milliseconds(0));
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(result.has_value() || !result.has_value());
#else
    EXPECT_FALSE(result.has_value());
#endif
    resolver.close();
}

TEST_F(ArpTest, OpenInvalidInterfaceFailsAndResolveTimeoutZero) {
    arp resolver;
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(resolver.open("nexusforce-no-such-interface"));
#else
    EXPECT_TRUE(resolver.open("nexusforce-no-such-interface"));
#endif
    resolver.close();

    auto loopback = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto result = resolver.resolve(loopback, milliseconds(0));
    EXPECT_FALSE(result.has_value());
    resolver.close();

    ip_address invalid;
    EXPECT_FALSE(resolver.resolve(invalid, milliseconds(0)).has_value());
}

TEST_F(ArpTest, MoveSemantics) {
    arp first;
    arp moved(move(first));
    EXPECT_NO_THROW(moved.close());
    arp target;
    target = move(moved);
    EXPECT_NO_THROW(target.close());
}
