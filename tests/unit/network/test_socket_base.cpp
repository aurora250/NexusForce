#include <NeForce/network/socket_base.hpp>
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
