#include <NeForce/network/udp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class UdpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(UdpSocketTest, DefaultConstructor) {
    udp_socket sock;
    EXPECT_FALSE(sock.is_open());
}

TEST_F(UdpSocketTest, SendToUnopenedThrows) {
    udp_socket sock;
    auto addr = ip_address::loopback(ports(80u), ip_family::inet4);
    char data[] = "test";
    EXPECT_THROW(sock.send_to(memory_view<const char>(data, 4), addr), value_exception);
}

TEST_F(UdpSocketTest, SendToInvalidEndpointThrows) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    ip_address invalid;
    char data[] = "test";
    EXPECT_THROW(sock.send_to(memory_view<const char>(data, 4), invalid), value_exception);
    sock.close();
}

TEST_F(UdpSocketTest, SendToEmptyDataReturnsZero) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    ip_address addr = ip_address::loopback(ports(12345u), ip_family::inet4);
    EXPECT_EQ(sock.send_to(memory_view<const char>(), addr), 0);
    sock.close();
}

TEST_F(UdpSocketTest, SendUnopenedThrows) {
    udp_socket sock;
    char data[] = "test";
    EXPECT_THROW(sock.send(memory_view<const char>(data, 4)), value_exception);
}

TEST_F(UdpSocketTest, ReceiveFromUnopenedThrows) {
    udp_socket sock;
    char buf[64];
    EXPECT_THROW(sock.receive_from(memory_view<char>(buf, 64)), value_exception);
}

TEST_F(UdpSocketTest, ReceiveFromEmptyBufferThrows) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_THROW(sock.receive_from(memory_view<char>()), value_exception);
    sock.close();
}

TEST_F(UdpSocketTest, ReceiveUnopenedThrows) {
    udp_socket sock;
    char buf[64];
    EXPECT_THROW(sock.receive(memory_view<char>(buf, 64)), value_exception);
}

TEST_F(UdpSocketTest, ReceiveEmptyBufferThrows) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_THROW(sock.receive(memory_view<char>()), value_exception);
    sock.close();
}

TEST_F(UdpSocketTest, OpenCloseAndReopen) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
    sock.close();
    EXPECT_FALSE(sock.is_open());
    sock.open(ip_family::inet6);
    EXPECT_TRUE(sock.is_open());
    sock.close();
}

TEST_F(UdpSocketTest, SendAndReceiveOnLoopback) {
    udp_socket sock;
    sock.open(ip_family::inet4);
    sock.set_reuse_address(true);

    auto addr = ip_address::loopback(ports(0u), ip_family::inet4);
    sock.bind(addr);
    auto bound = sock.local_endpoint();
    ASSERT_TRUE(bound.has_value());

    const char* msg = "hello udp";
    ssize_t sent = sock.send_to(memory_view<const char>(msg, 9), *bound);
    EXPECT_EQ(sent, 9);

    char buf[64];
    auto [received, sender] = sock.receive_from(memory_view<char>(buf, 64));
    EXPECT_EQ(received, 9);
    EXPECT_EQ(string_view(buf, 9), "hello udp");
    sock.close();
}
