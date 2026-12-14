#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TcpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TcpSocketTest, DefaultConstructorIsNotOpen) {
    tcp_socket sock;
    EXPECT_FALSE(sock.is_open());
}

TEST_F(TcpSocketTest, OpenIpv4) {
    tcp_socket sock;
    EXPECT_NO_THROW(sock.open(ip_family::inet4));
    EXPECT_TRUE(sock.is_open());
    EXPECT_TRUE(sock.is_ipv4());
    sock.close();
}

TEST_F(TcpSocketTest, OpenIpv6) {
    tcp_socket sock;
    EXPECT_NO_THROW(sock.open(ip_family::inet6));
    EXPECT_TRUE(sock.is_open());
    EXPECT_TRUE(sock.is_ipv6());
    sock.close();
}

TEST_F(TcpSocketTest, OpenDefaultIsIpv4) {
    tcp_socket sock;
    sock.open();
    EXPECT_TRUE(sock.is_ipv4());
    sock.close();
}

TEST_F(TcpSocketTest, ConnectWithInvalidEndpointThrows) {
    tcp_socket sock;
    sock.open(ip_family::inet4);
    ip_address invalid;
    EXPECT_THROW(sock.connect(invalid, milliseconds(1000)), value_exception);
    sock.close();
}

TEST_F(TcpSocketTest, ConnectWithoutOpenThrows) {
    tcp_socket sock;
    auto addr = ip_address::loopback(ports(8080u), ip_family::inet4);
    EXPECT_THROW(sock.connect(addr, milliseconds(1000)), value_exception);
}

TEST_F(TcpSocketTest, SendWithoutOpenThrows) {
    tcp_socket sock;
    EXPECT_THROW(sock.send(memory_view<const char>("x", 1)), value_exception);
}

TEST_F(TcpSocketTest, ReceiveWithoutOpenThrows) {
    tcp_socket sock;
    char buf[16];
    EXPECT_THROW(sock.receive(memory_view<char>(buf, sizeof(buf))), value_exception);
}

TEST_F(TcpSocketTest, SendEmptyDataReturnsZero) {
    tcp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.send(memory_view<const char>()), 0);
    sock.close();
}

TEST_F(TcpSocketTest, ReceiveEmptyBufferReturnsZero) {
    tcp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.receive(memory_view<char>()), 0);
    sock.close();
}

TEST_F(TcpSocketTest, ReceiveStatusDistinguishesWouldBlockFromEof) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback());
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    tcp_socket peer;
    peer.open();
    ASSERT_TRUE(peer.connect(*endpoint, milliseconds(1000)));
    auto server = listener.accept();
    ASSERT_TRUE(server.set_nonblocking(true));
    char storage[1]{};
    const memory_view<char> buffer(storage);
    EXPECT_FALSE(server.receive_with_status(buffer).has_value());
    EXPECT_EQ(server.receive(buffer), 0);

    ASSERT_TRUE(peer.close());
    ASSERT_TRUE(server.set_nonblocking(false));
    ASSERT_TRUE(server.set_receive_timeout(milliseconds(1000)));
    const auto eof = server.receive_with_status(buffer);
    ASSERT_TRUE(eof.has_value());
    EXPECT_EQ(*eof, 0);
}

TEST_F(TcpSocketTest, IsSslReturnsFalse) {
    tcp_socket sock;
    EXPECT_FALSE(sock.is_ssl());
}

TEST_F(TcpSocketTest, SendAllWithoutOpenThrows) {
    tcp_socket sock;
    EXPECT_THROW(sock.send_all(memory_view<const char>("test", 4)), value_exception);
}

TEST_F(TcpSocketTest, ReceiveAllWithoutOpenThrows) {
    tcp_socket sock;
    EXPECT_THROW(sock.receive_all(1024), value_exception);
}

TEST_F(TcpSocketTest, ConnectToRefusedPortFails) {
    tcp_socket sock;
    sock.open(ip_family::inet4);
    auto addr = ip_address::loopback(ports(12345u), ip_family::inet4);
    try {
        bool result = sock.connect(addr, milliseconds(500));
        EXPECT_FALSE(result);
    } catch (const socket_exception&) {
        EXPECT_TRUE(true);
    }
}

TEST_F(TcpSocketTest, DoubleOpenReplacesSocket) {
    tcp_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
    sock.close();
}

TEST_F(TcpSocketTest, MoveConstructorTransfersState) {
    tcp_socket sock1;
    sock1.open(ip_family::inet4);
    EXPECT_TRUE(sock1.is_open());

    tcp_socket sock2(move(sock1));
    EXPECT_TRUE(sock2.is_open());
    EXPECT_FALSE(sock1.is_open());
    sock2.close();
}
