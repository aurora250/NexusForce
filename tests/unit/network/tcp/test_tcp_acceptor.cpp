#include <NeForce/network/ssl/ssl_acceptor.hpp>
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
