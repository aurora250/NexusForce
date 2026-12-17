#include <NeForce/network/ip_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IpHeaderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IpHeaderTest, SizeMatchesRfc791) { EXPECT_EQ(sizeof(ip_header), 20u); }

TEST_F(IpHeaderTest, VersionIhlParsing) {
    ip_header hdr{};
    hdr.version_ihl = 0x45;
    EXPECT_EQ(hdr.version(), 4u);
    EXPECT_EQ(hdr.ihl(), 5u);
}

TEST_F(IpHeaderTest, VersionIhlMaxValues) {
    ip_header hdr{};
    hdr.version_ihl = 0xFF;
    EXPECT_EQ(hdr.version(), 0x0Fu);
    EXPECT_EQ(hdr.ihl(), 0x0Fu);
}

TEST_F(IpHeaderTest, VersionIhlMinValues) {
    ip_header hdr{};
    hdr.version_ihl = 0x00;
    EXPECT_EQ(hdr.version(), 0u);
    EXPECT_EQ(hdr.ihl(), 0u);
}

TEST_F(IpHeaderTest, VersionAndIhlIndependent) {
    ip_header hdr{};

    hdr.version_ihl = 0x40;
    EXPECT_EQ(hdr.version(), 4u);
    EXPECT_EQ(hdr.ihl(), 0u);

    hdr.version_ihl = 0x05;
    EXPECT_EQ(hdr.version(), 0u);
    EXPECT_EQ(hdr.ihl(), 5u);

    hdr.version_ihl = 0x46;
    EXPECT_EQ(hdr.version(), 4u);
    EXPECT_EQ(hdr.ihl(), 6u);
}

TEST_F(IpHeaderTest, TotalLenFieldOffset) {
    ip_header hdr{};
    hdr.version_ihl = 0x46;
    auto* raw = reinterpret_cast<uint8_t*>(&hdr);
    EXPECT_EQ(raw[0], 0x46u);
}

TEST_F(IpHeaderTest, DefaultConstructorZeroed) {
    ip_header hdr{};
    EXPECT_EQ(hdr.version(), 0u);
    EXPECT_EQ(hdr.ihl(), 0u);
    EXPECT_EQ(hdr.tos, 0u);
    EXPECT_EQ(hdr.ttl, 0u);
    EXPECT_EQ(hdr.protocol, 0u);
}

class IpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IpSocketTest, DefaultConstructorFamilyIsUnspec) {
    udp_socket sock;
    EXPECT_EQ(sock.address_family(), ip_family::undef);
    EXPECT_FALSE(sock.is_ipv4());
    EXPECT_FALSE(sock.is_ipv6());
}

TEST_F(IpSocketTest, ConnectUnopenedThrows) {
    udp_socket sock;
    auto addr = ip_address::loopback(ports(80u));
    EXPECT_THROW(sock.connect(addr), value_exception);
}

TEST_F(IpSocketTest, ConnectInvalidEndpointThrows) {
    udp_socket sock;
    sock.open();
    ip_address invalid;
    EXPECT_THROW(sock.connect(invalid), value_exception);
    sock.close();
}

TEST_F(IpSocketTest, CloseResetsFamilyToUnspec) {
    udp_socket sock;
    sock.open();
    EXPECT_EQ(sock.address_family(), ip_family::inet4);
    EXPECT_TRUE(sock.is_ipv4());
    sock.close();
    EXPECT_EQ(sock.address_family(), ip_family::undef);
    EXPECT_FALSE(sock.is_ipv4());
}

TEST_F(IpSocketTest, OpenIpv4SetsFamily) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.address_family(), ip_family::inet4);
    EXPECT_TRUE(sock.is_ipv4());
    EXPECT_FALSE(sock.is_ipv6());
    sock.close();
}

TEST_F(IpSocketTest, OpenIpv6SetsFamily) {
    udp_socket sock;
    sock.open(ip_family::inet6);
    EXPECT_EQ(sock.address_family(), ip_family::inet6);
    EXPECT_FALSE(sock.is_ipv4());
    EXPECT_TRUE(sock.is_ipv6());
    sock.close();
}

TEST_F(IpSocketTest, OpenIpInvalidFamilyThrows) {
    udp_socket sock;
    EXPECT_THROW(sock.open(ip_family::undef), value_exception);
}

TEST_F(IpSocketTest, NativeHandleAndDatagramConnect) {
    ip_socket invalid_handle(static_cast<native_socket_type>(-1));
    EXPECT_FALSE(invalid_handle.is_open());
    EXPECT_EQ(invalid_handle.address_family(), ip_family::undef);

    udp_socket sock;
    sock.open();
    const auto endpoint = ip_address::loopback(ports(12345u), ip_family::inet4);
    EXPECT_NO_THROW(sock.connect(endpoint));
    sock.close();
    EXPECT_EQ(sock.address_family(), ip_family::undef);
}
