#include <NeForce/network/socket_base.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class SocketExceptionTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SocketExceptionTest, LastErrorReturnsValue) { EXPECT_NO_THROW(socket_exception::last_error()); }

TEST_F(SocketExceptionTest, IsWouldBlockWithEwouldblock) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(socket_exception::is_would_block(WSAEWOULDBLOCK));
#else
    EXPECT_TRUE(socket_exception::is_would_block(EWOULDBLOCK));
#endif
}

TEST_F(SocketExceptionTest, IsWouldBlockWithOtherError) { EXPECT_FALSE(socket_exception::is_would_block(EINVAL)); }

TEST_F(SocketExceptionTest, IsWouldBlockWithZero) { EXPECT_FALSE(socket_exception::is_would_block(0)); }

TEST_F(SocketExceptionTest, ConstructWithDefaultArgs) {
    socket_exception ex;
    EXPECT_NE(string(ex.what()), "");
}

class SocketBaseTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SocketBaseTest, DefaultConstructorIsNotOpen) {
    socket_base sock;
    EXPECT_FALSE(sock.is_open());
    EXPECT_FALSE(static_cast<bool>(sock));
}

TEST_F(SocketBaseTest, NativeHandleConstructor) {
    socket_base sock(42);
    EXPECT_TRUE(sock.is_open());
    EXPECT_EQ(sock.native_handle(), 42);
}

TEST_F(SocketBaseTest, MoveConstructor) {
    socket_base sock1(42);
    socket_base sock2(move(sock1));
    EXPECT_TRUE(sock2.is_open());
    EXPECT_EQ(sock2.native_handle(), 42);
    EXPECT_FALSE(sock1.is_open());
}

TEST_F(SocketBaseTest, MoveAssignment) {
    socket_base sock1(42);
    socket_base sock2;
    sock2 = move(sock1);
    EXPECT_TRUE(sock2.is_open());
    EXPECT_EQ(sock2.native_handle(), 42);
    EXPECT_FALSE(sock1.is_open());
}

TEST_F(SocketBaseTest, MoveAssignmentSelf) {
    socket_base sock(42);
    sock = move(sock);
    EXPECT_TRUE(sock.is_open());
}

TEST_F(SocketBaseTest, MoveAssignmentClosesExisting) {
    socket_base sock1(42);
    socket_base sock2(99);
    sock2 = move(sock1);
    EXPECT_EQ(sock2.native_handle(), 42);
}

TEST_F(SocketBaseTest, CloseUnopenedReturnsTrue) {
    socket_base sock;
    EXPECT_TRUE(sock.close());
}

TEST_F(SocketBaseTest, ReleaseTransfersOwnership) {
    socket_base sock(42);
    auto fd = sock.release();
    EXPECT_EQ(fd, 42);
    EXPECT_FALSE(sock.is_open());
}

TEST_F(SocketBaseTest, SetReuseAddressUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_reuse_address(true));
}

TEST_F(SocketBaseTest, SetReusePortUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_reuse_port(true));
}

TEST_F(SocketBaseTest, SetKeepAliveUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_keep_alive(true));
}

TEST_F(SocketBaseTest, SetTcpNodelayUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_tcp_nodelay(true));
}

TEST_F(SocketBaseTest, SetReceiveBufferSizeUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_receive_buffer_size(8192));
}

TEST_F(SocketBaseTest, SetSendBufferSizeUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_send_buffer_size(8192));
}

TEST_F(SocketBaseTest, SetSendTimeoutUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_send_timeout(milliseconds(1000)));
}

TEST_F(SocketBaseTest, SetReceiveTimeoutUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_receive_timeout(milliseconds(1000)));
}

TEST_F(SocketBaseTest, SetNonblockingUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.set_nonblocking(true));
}

TEST_F(SocketBaseTest, ShutdownSendUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.shutdown_send());
}

TEST_F(SocketBaseTest, ShutdownReceiveUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.shutdown_receive());
}

TEST_F(SocketBaseTest, ShutdownBothUnopenedReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.shutdown_both());
}

TEST_F(SocketBaseTest, GetOptionUnopenedReturnsFalse) {
    socket_base sock;
    int val = 0;
    ::socklen_t len = sizeof(val);
    EXPECT_FALSE(sock.get_option(socket_level::socket, SO_KEEPALIVE, &val, &len));
}

TEST_F(SocketBaseTest, LocalEndpointUnopenedReturnsNone) {
    socket_base sock;
    EXPECT_FALSE(sock.local_endpoint().has_value());
}

TEST_F(SocketBaseTest, RemoteEndpointUnopenedReturnsNone) {
    socket_base sock;
    EXPECT_FALSE(sock.remote_endpoint().has_value());
}

TEST_F(SocketBaseTest, BindUnopenedThrows) {
    socket_base sock;
    auto addr = ip_address::loopback(ports(80u));
    EXPECT_THROW(sock.bind(addr), value_exception);
}

TEST_F(SocketBaseTest, ListenUnopenedThrows) {
    socket_base sock;
    EXPECT_THROW(sock.listen(128), value_exception);
}

TEST_F(SocketBaseTest, OpenInvalidFamilyThrows) {
    socket_base sock;
    EXPECT_THROW(sock.open(ip_family::undef), value_exception);
}

TEST_F(SocketBaseTest, TryOpenInvalidFamilyReturnsFalse) {
    socket_base sock;
    EXPECT_FALSE(sock.try_open(ip_family::undef));
}

TEST_F(SocketBaseTest, OpenAndClose) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
    EXPECT_TRUE(static_cast<bool>(sock));
    sock.close();
    EXPECT_FALSE(sock.is_open());
}

TEST_F(SocketBaseTest, OpenReplacesExistingSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
    sock.open(ip_family::inet4, socket_type::dgram);
    EXPECT_TRUE(sock.is_open());
    sock.close();
}

TEST_F(SocketBaseTest, SetReuseAddressOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_reuse_address(true));
    sock.close();
}

TEST_F(SocketBaseTest, SetKeepAliveOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_keep_alive(true));
    sock.close();
}

TEST_F(SocketBaseTest, SetTcpNodelayOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_tcp_nodelay(true));
    sock.close();
}

TEST_F(SocketBaseTest, SetBufferSizesOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_receive_buffer_size(65536));
    EXPECT_TRUE(sock.set_send_buffer_size(65536));
    sock.close();
}

TEST_F(SocketBaseTest, SetNonblockingOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_nonblocking(true));
    EXPECT_TRUE(sock.set_nonblocking(false));
    sock.close();
}

TEST_F(SocketBaseTest, SetTimeoutsOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_send_timeout(milliseconds(5000)));
    EXPECT_TRUE(sock.set_receive_timeout(milliseconds(5000)));
    sock.close();
}

TEST_F(SocketBaseTest, ShutdownOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_NO_THROW(sock.shutdown_both());
    sock.close();
}

TEST_F(SocketBaseTest, LocalEndpointOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    sock.set_reuse_address(true);
    auto addr = ip_address::any();
    sock.bind(addr);
    auto local = sock.local_endpoint();
    EXPECT_TRUE(local.has_value());
    EXPECT_TRUE(local->is_ipv4());
    sock.close();
}

TEST_F(SocketBaseTest, ListenAndLocalEndpoint) {
    socket_base sock;
    sock.open(ip_family::inet4);
    sock.set_reuse_address(true);
    auto addr = ip_address::any();
    sock.bind(addr);
    sock.listen(8);
    auto local = sock.local_endpoint();
    EXPECT_TRUE(local.has_value());
    sock.close();
}

TEST_F(SocketBaseTest, BindInvalidEndpointThrows) {
    socket_base sock;
    sock.open(ip_family::inet4);
    ip_address invalid;
    EXPECT_THROW(sock.bind(invalid), value_exception);
    sock.close();
}

TEST_F(SocketBaseTest, CloseIsIdempotent) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.close());
    EXPECT_TRUE(sock.close());
}

TEST_F(SocketBaseTest, DestructorClosesSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.is_open());
}

TEST_F(SocketBaseTest, TryOpenValidFamily) {
    socket_base sock;
    EXPECT_TRUE(sock.try_open(ip_family::inet4));
    EXPECT_TRUE(sock.is_open());
    sock.close();
}

TEST_F(SocketBaseTest, EnumerateSocketsRejectsUnsupportedFamily) {
    socket_base sock;
    EXPECT_FALSE(sock.enumerate_sockets(ip_family::unix, socket_base::protocol::tcp).has_value());
}

TEST_F(SocketBaseTest, EnumerateSocketsRejectsUnsupportedProtocol) {
    socket_base sock;
    EXPECT_FALSE(sock.enumerate_sockets(ip_family::inet4, socket_base::protocol::icmp).has_value());
}

TEST_F(SocketBaseTest, EnumerateTcpSocketsFindsListener) {
    socket_base sock;
    sock.open(ip_family::inet4, socket_base::type::stream, socket_base::protocol::tcp);
    sock.bind(ip_address::loopback(ports(0u), ip_family::inet4));
    sock.listen(1);

    const auto local = sock.local_endpoint();
    ASSERT_TRUE(local.has_value());

    const auto table = sock.enumerate_sockets(ip_family::inet4, socket_base::protocol::tcp);
    if (!table.has_value()) {
        GTEST_SKIP() << "socket table enumeration is not available";
    }
    bool found = false;
    for (const auto& entry: *table) {
        if (entry.local != local->to_string()) {
            continue;
        }
        found = true;
        EXPECT_EQ(entry.family, ip_family::inet4);
        EXPECT_EQ(entry.proto, socket_base::protocol::tcp);
        EXPECT_EQ(entry.status, socket_base::state::listen);
    }
    EXPECT_TRUE(found);
}

TEST_F(SocketBaseTest, EnumerateUdpSocketsFindsBoundSocket) {
    socket_base sock;
    sock.open(ip_family::inet4, socket_base::type::dgram, socket_base::protocol::udp);
    sock.bind(ip_address::any(ports(0u), ip_family::inet4));

    const auto local = sock.local_endpoint();
    ASSERT_TRUE(local.has_value());

    const auto table = sock.enumerate_sockets(ip_family::inet4, socket_base::protocol::udp);
    if (!table.has_value()) {
        GTEST_SKIP() << "socket table enumeration is not available";
    }
    bool found = false;
    for (const auto& entry: *table) {
        if (entry.local != local->to_string()) {
            continue;
        }
        found = true;
        EXPECT_EQ(entry.proto, socket_base::protocol::udp);
        EXPECT_EQ(entry.status, socket_base::state::unconnected);
    }
    EXPECT_TRUE(found);
}

TEST_F(SocketBaseTest, OptionGettersUnopened) {
    socket_base sock;
    EXPECT_FALSE(sock.get_reuse_address());
    EXPECT_FALSE(sock.get_reuse_port());
    EXPECT_FALSE(sock.get_keep_alive());
    EXPECT_FALSE(sock.get_tcp_nodelay());
    EXPECT_EQ(sock.get_receive_buffer_size(), -1);
    EXPECT_EQ(sock.get_send_buffer_size(), -1);
    EXPECT_FALSE(sock.get_send_timeout().has_value());
    EXPECT_FALSE(sock.get_receive_timeout().has_value());
    EXPECT_FALSE(sock.is_nonblocking());
    int value = 1;
    EXPECT_FALSE(sock.set_option(socket_level::socket, SO_KEEPALIVE, &value, sizeof(value)));
}

TEST_F(SocketBaseTest, OptionRoundTripsOnOpenSocket) {
    socket_base sock;
    sock.open(ip_family::inet4);
    EXPECT_TRUE(sock.set_reuse_address(true));
    EXPECT_TRUE(sock.get_reuse_address());
    EXPECT_TRUE(sock.set_reuse_address(false));
    EXPECT_FALSE(sock.get_reuse_address());

    if (sock.set_reuse_port(true)) {
        EXPECT_TRUE(sock.get_reuse_port());
    }
    socket_base reuse_port_sock;
    reuse_port_sock.open(ip_family::inet4);
    if (reuse_port_sock.set_reuse_port(true)) {
        EXPECT_TRUE(reuse_port_sock.get_reuse_port());
        reuse_port_sock.set_reuse_port(false);
        EXPECT_FALSE(reuse_port_sock.get_reuse_port());
    }

    EXPECT_TRUE(sock.set_keep_alive(true));
    EXPECT_TRUE(sock.get_keep_alive());
    EXPECT_TRUE(sock.set_keep_alive(false));
    EXPECT_FALSE(sock.get_keep_alive());

    EXPECT_TRUE(sock.set_tcp_nodelay(true));
    EXPECT_TRUE(sock.get_tcp_nodelay());
    EXPECT_TRUE(sock.set_tcp_nodelay(false));
    EXPECT_FALSE(sock.get_tcp_nodelay());

    EXPECT_TRUE(sock.set_receive_buffer_size(32768));
    EXPECT_GT(sock.get_receive_buffer_size(), 0);
    EXPECT_TRUE(sock.set_send_buffer_size(32768));
    EXPECT_GT(sock.get_send_buffer_size(), 0);

    EXPECT_TRUE(sock.set_send_timeout(milliseconds(250)));
    const auto send_timeout = sock.get_send_timeout();
    ASSERT_TRUE(send_timeout.has_value());
    EXPECT_EQ(send_timeout->count(), 250);
    EXPECT_TRUE(sock.set_receive_timeout(milliseconds(750)));
    const auto receive_timeout = sock.get_receive_timeout();
    ASSERT_TRUE(receive_timeout.has_value());
    EXPECT_EQ(receive_timeout->count(), 750);

    EXPECT_TRUE(sock.set_nonblocking(true));
    EXPECT_TRUE(sock.is_nonblocking());
    EXPECT_TRUE(sock.set_nonblocking(false));
    EXPECT_FALSE(sock.is_nonblocking());
    EXPECT_NO_THROW(sock.shutdown_both());
    sock.close();
}

TEST_F(SocketBaseTest, BindListenFailureAndShutdownDirections) {
    {
        socket_base first;
        first.open(ip_family::inet4, socket_base::type::dgram, socket_base::protocol::udp);
        first.bind(ip_address::loopback(ports(0u), ip_family::inet4));
        const auto local = first.local_endpoint();
        ASSERT_TRUE(local.has_value());
        socket_base second;
        second.open(ip_family::inet4, socket_base::type::dgram, socket_base::protocol::udp);
        EXPECT_THROW(second.bind(ip_address::loopback(local->port(), ip_family::inet4)), socket_exception);
        EXPECT_THROW(second.listen(1), socket_exception);
        second.close();
        first.close();
    }
    {
        tcp_acceptor listener;
        listener.open(ip_address::loopback(ports(0u), ip_family::inet4));
        const auto endpoint = listener.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(1000)));
        tcp_socket server = listener.accept();
        const auto server_local = server.local_endpoint();
        ASSERT_TRUE(server_local.has_value());
        EXPECT_EQ(server_local->port(), endpoint->port());
        const auto server_remote = server.remote_endpoint();
        ASSERT_TRUE(server_remote.has_value());
        const auto client_local = client.local_endpoint();
        ASSERT_TRUE(client_local.has_value());
        EXPECT_EQ(server_remote->port(), client_local->port());
        EXPECT_TRUE(server.shutdown_send());
        EXPECT_TRUE(server.shutdown_receive());
        client.close();
        server.close();
    }
}

TEST_F(SocketBaseTest, StateConversionsAndNames) {
    EXPECT_EQ(socket_base::state_name(socket_base::state::established), "ESTABLISHED");
    EXPECT_EQ(socket_base::state_name(socket_base::state::syn_sent), "SYN_SENT");
    EXPECT_EQ(socket_base::state_name(socket_base::state::syn_recv), "SYN_RECV");
    EXPECT_EQ(socket_base::state_name(socket_base::state::fin_wait1), "FIN_WAIT1");
    EXPECT_EQ(socket_base::state_name(socket_base::state::fin_wait2), "FIN_WAIT2");
    EXPECT_EQ(socket_base::state_name(socket_base::state::time_wait), "TIME_WAIT");
    EXPECT_EQ(socket_base::state_name(socket_base::state::closed), "CLOSE");
    EXPECT_EQ(socket_base::state_name(socket_base::state::close_wait), "CLOSE_WAIT");
    EXPECT_EQ(socket_base::state_name(socket_base::state::last_ack), "LAST_ACK");
    EXPECT_EQ(socket_base::state_name(socket_base::state::listen), "LISTEN");
    EXPECT_EQ(socket_base::state_name(socket_base::state::closing), "CLOSING");
    EXPECT_EQ(socket_base::state_name(socket_base::state::new_syn_recv), "NEW_SYN_RECV");
    EXPECT_EQ(socket_base::state_name(socket_base::state::delete_tcb), "DELETE_TCB");
    EXPECT_EQ(socket_base::state_name(socket_base::state::unconnected), "UNCONN");
    EXPECT_EQ(socket_base::state_name(socket_base::state::unknown), "UNKNOWN");
    EXPECT_EQ(socket_base::state_name(static_cast<socket_base::state>(200)), "UNKNOWN");

#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(socket_base::to_state(0, true), socket_base::state::unconnected);
    EXPECT_EQ(socket_base::to_state(1, true), socket_base::state::established);
#else
    EXPECT_EQ(socket_base::to_state(7, true), socket_base::state::unconnected);
    EXPECT_EQ(socket_base::to_state(1, true), socket_base::state::established);
    EXPECT_EQ(socket_base::to_state(99, true), socket_base::state::unknown);
    EXPECT_EQ(socket_base::to_state(1, false), socket_base::state::established);
    EXPECT_EQ(socket_base::to_state(12, false), socket_base::state::new_syn_recv);
    EXPECT_EQ(socket_base::to_state(0, false), socket_base::state::unknown);
    EXPECT_EQ(socket_base::to_state(200, false), socket_base::state::unknown);
#endif
    EXPECT_EQ(socket_base::state_name(static_cast<uint8_t>(99), true), "UNKNOWN");
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(socket_base::state_name(static_cast<uint8_t>(1), true), "ESTABLISHED");
    EXPECT_EQ(socket_base::state_name(static_cast<uint8_t>(7), true), "UNCONN");
    EXPECT_EQ(socket_base::state_name(static_cast<uint8_t>(1), false), "ESTABLISHED");
#endif
}

TEST_F(SocketBaseTest, ConditionalRawOpenAndOpenFailure) {
    socket_base sock;
    try {
        sock.open(ip_family::inet4, socket_base::type::raw, socket_base::protocol::raw);
        EXPECT_TRUE(sock.is_open());
        sock.close();
    } catch (const socket_exception&) {
        EXPECT_FALSE(sock.is_open());
    }
    socket_base invalid;
    invalid.close();
    EXPECT_TRUE(invalid.try_open(ip_family::inet4, socket_base::type::dgram, socket_base::protocol::udp));
    EXPECT_TRUE(invalid.is_open());
    ignore = invalid.release();
    EXPECT_FALSE(invalid.is_open());
}
