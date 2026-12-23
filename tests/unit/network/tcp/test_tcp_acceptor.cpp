#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TcpAcceptorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TcpAcceptorTest, DefaultConstructorIsNotOpen) {
    tcp_acceptor acceptor;
    EXPECT_FALSE(acceptor.is_open());
}

TEST_F(TcpAcceptorTest, OpenWithInvalidEndpointThrows) {
    tcp_acceptor acceptor;
    ip_address invalid;
    EXPECT_THROW(acceptor.open(invalid, 128), value_exception);
}

TEST_F(TcpAcceptorTest, OpenWithAnyPortSucceeds) {
    tcp_acceptor acceptor;
    auto addr = ip_address::any(ports(0u), ip_family::inet4);
    EXPECT_NO_THROW(acceptor.open(addr, 128));
    EXPECT_TRUE(acceptor.is_open());
    acceptor.close();
}

TEST_F(TcpAcceptorTest, AcceptWithoutOpenThrows) {
    tcp_acceptor acceptor;
    EXPECT_THROW(ignore = acceptor.accept(), value_exception);
}

TEST_F(TcpAcceptorTest, AcceptNonblockWithoutOpenReturnsNone) {
    tcp_acceptor acceptor;
    auto result = acceptor.accept_nonblock();
    EXPECT_FALSE(result.has_value());
}

TEST_F(TcpAcceptorTest, AcceptNonblockWithNoPendingConnectionsReturnsNone) {
    tcp_acceptor acceptor;
    auto addr = ip_address::any();
    acceptor.open(addr, 128);
    acceptor.set_nonblocking(true);

    auto result = acceptor.accept_nonblock();
    EXPECT_FALSE(result.has_value());
    acceptor.close();
}

TEST_F(TcpAcceptorTest, UsingSocketBaseOpenCompiles) {
    tcp_acceptor acceptor;
    EXPECT_NO_THROW(acceptor.socket_base::open(ip_family::inet4));
    EXPECT_TRUE(acceptor.is_open());
    acceptor.close();
}

TEST_F(TcpAcceptorTest, AcceptLoopbackConnection) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds{2000}));
    tcp_socket server = acceptor.accept();
    ASSERT_TRUE(server.is_open());
    const auto peer = server.remote_endpoint();
    ASSERT_TRUE(peer.has_value());
    EXPECT_EQ(peer->address_family(), ip_family::inet4);

    client.send_all(memory_view<const char>("accepted", 8));
    char buffer[16]{};
    EXPECT_EQ(server.receive(memory_view<char>(buffer, sizeof(buffer))), 8);
    EXPECT_EQ(string_view(buffer, 8), "accepted");
    server.send_all(memory_view<const char>("reply", 5));
    EXPECT_EQ(client.receive(memory_view<char>(buffer, sizeof(buffer))), 5);
    EXPECT_EQ(string_view(buffer, 5), "reply");

    client.close();
    server.close();
    acceptor.close();
}

TEST_F(TcpAcceptorTest, AcceptNonblockWithPendingConnection) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
    ASSERT_TRUE(acceptor.set_nonblocking(true));
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds{2000}));
    optional<tcp_socket> accepted;
    for (int i = 0; i < 500 && !accepted; ++i) {
        accepted = acceptor.accept_nonblock();
        if (!accepted) {
            this_thread::sleep_for_ms(2);
        }
    }
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->is_open());
    EXPECT_FALSE(accepted->is_nonblocking());
    accepted->close();
    client.close();
    acceptor.close();
}

TEST_F(TcpAcceptorTest, OpenBindFailureThrows) {
    tcp_acceptor acceptor;
    auto nonlocal = ip_address::parse("192.0.2.1", ports(0u));
    ASSERT_TRUE(nonlocal.has_value());
    EXPECT_THROW(acceptor.open(*nonlocal, 16), socket_exception);
    EXPECT_FALSE(acceptor.is_open());
}
