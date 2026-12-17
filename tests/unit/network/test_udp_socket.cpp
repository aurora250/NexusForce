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

TEST_F(UdpSocketTest, ConnectedSendReceiveAndNonblocking) {
    udp_socket server;
    server.open(ip_family::inet4);
    server.bind(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto server_addr = server.local_endpoint();
    ASSERT_TRUE(server_addr.has_value());

    udp_socket client;
    client.open(ip_family::inet4);
    client.bind(ip_address::loopback(ports(0u), ip_family::inet4));
    EXPECT_NO_THROW(client.connect(*server_addr));
    char outgoing[] = "udp-ping";
    EXPECT_EQ(client.send(memory_view<const char>(outgoing, 8)), 8);

    char buffer[64]{};
    const auto received = server.receive_from(memory_view<char>(buffer, sizeof(buffer)));
    EXPECT_EQ(received.first, 8);
    EXPECT_EQ(string_view(buffer, 8), "udp-ping");
    EXPECT_TRUE(received.second.is_valid());

    const auto client_local = client.local_endpoint();
    ASSERT_TRUE(client_local.has_value());
    EXPECT_NO_THROW(server.connect(*client_local));
    char reply[] = "udp-pong";
    EXPECT_EQ(server.send(memory_view<const char>(reply, 8)), 8);
    EXPECT_EQ(client.receive(memory_view<char>(buffer, sizeof(buffer))), 8);
    EXPECT_EQ(string_view(buffer, 8), "udp-pong");

    EXPECT_TRUE(client.set_nonblocking(true));
    const auto empty_receive = client.receive_from(memory_view<char>(buffer, sizeof(buffer)));
    EXPECT_EQ(empty_receive.first, 0);
    EXPECT_FALSE(empty_receive.second.is_valid());
    EXPECT_EQ(client.receive(memory_view<char>(buffer, sizeof(buffer))), 0);

    client.close();
    server.close();
}

TEST_F(UdpSocketTest, MoveSemanticsAndFlags) {
    udp_socket first;
    first.open(ip_family::inet4);
    udp_socket moved(move(first));
    EXPECT_TRUE(moved.is_open());
    EXPECT_FALSE(first.is_open());
    udp_socket target;
    target = move(moved);
    EXPECT_TRUE(target.is_open());
    EXPECT_FALSE(moved.is_open());
    EXPECT_TRUE(target.is_ipv4());
    target.close();
}
