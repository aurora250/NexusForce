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

TEST_F(TcpSocketTest, EnsureNonblockingIsIdempotent) {
    tcp_socket sock;
    sock.open();
    EXPECT_TRUE(sock.ensure_nonblocking());
    EXPECT_TRUE(sock.is_nonblocking());
    EXPECT_TRUE(sock.ensure_nonblocking());
    EXPECT_TRUE(sock.is_nonblocking());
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
    tcp_acceptor temp;
    temp.open(ip_address::loopback(ports{0u}, ip_family::inet4));
    const auto endpoint = temp.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    const ports refused = endpoint->port();
    temp.close();

    tcp_socket sock;
    sock.open(ip_family::inet4);
    const auto addr = ip_address::loopback(refused, ip_family::inet4);
    EXPECT_THROW(ignore = sock.connect(addr, milliseconds(5000)), socket_exception);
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

TEST_F(TcpSocketTest, ConnectedDataTransferPaths) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds{2000}));
    tcp_socket server = listener.accept();
    ASSERT_TRUE(server.set_receive_timeout(milliseconds{1000}));
    ASSERT_TRUE(client.set_send_timeout(milliseconds{1000}));

    EXPECT_EQ(client.send(memory_view<const char>("hello", 5), milliseconds{1000}), 5);
    char buffer[64]{};
    EXPECT_EQ(server.receive(memory_view<char>(buffer, sizeof(buffer))), 5);
    EXPECT_EQ(string_view(buffer, 5), "hello");

    client.send_all(memory_view<const char>("abc", 3));
    const auto received_all = server.receive_all(3);
    ASSERT_EQ(received_all.size(), 3U);
    EXPECT_EQ(string_view(received_all.data(), received_all.size()), "abc");

    server.send_all(memory_view<const char>("xy", 2));
    const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
    ASSERT_TRUE(status.has_value());
    EXPECT_EQ(*status, 2);
    EXPECT_EQ(string_view(buffer, 2), "xy");

    server.send_all(memory_view<const char>("abcdef", 6));
    const auto part = client.receive_all(3);
    ASSERT_EQ(part.size(), 3U);
    EXPECT_EQ(string_view(part.data(), 3), "abc");
    const auto remaining = client.receive_all(3);
    ASSERT_EQ(remaining.size(), 3U);
    EXPECT_EQ(string_view(remaining.data(), 3), "def");

    client.close();
    server.close();
}

TEST_F(TcpSocketTest, EmptyOperationsAndReceiveAllLimit) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds{2000}));
    tcp_socket server = listener.accept();

    EXPECT_NO_THROW(client.send_all(memory_view<const char>()));
    EXPECT_TRUE(client.receive_all(0).empty());
    server.send_all(memory_view<const char>("hello", 5));
    server.close();
    const auto received = client.receive_all(10);
    EXPECT_EQ(string_view(received.data(), received.size()), "hello");
    client.close();
    EXPECT_TRUE(server.is_open() == false);
}

TEST_F(TcpSocketTest, NonblockingConnectAndParameterErrors) {
    {
        tcp_acceptor listener;
        listener.open(ip_address::loopback(ports(0u), ip_family::inet4));
        const auto endpoint = listener.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.set_nonblocking(true));
        EXPECT_TRUE(client.connect(*endpoint, milliseconds{2000}));
        EXPECT_TRUE(client.is_nonblocking());
        tcp_socket server = listener.accept();
        client.close();
        server.close();
    }
    {
        tcp_socket sock;
        char buf[4]{};
        EXPECT_THROW(sock.receive_with_status(memory_view<char>(buf, sizeof(buf))), value_exception);
        EXPECT_THROW(sock.send(memory_view<const char>("x", 1), milliseconds{100}), value_exception);
        sock.open(ip_family::inet4);
        EXPECT_THROW(sock.receive_with_status(memory_view<char>()), value_exception);
        EXPECT_NO_THROW(sock.send_all(memory_view<const char>()));
        EXPECT_TRUE(sock.receive_all(0).empty());
        EXPECT_EQ(sock.send(memory_view<const char>(), milliseconds{100}), 0);
        sock.close();
    }
}
