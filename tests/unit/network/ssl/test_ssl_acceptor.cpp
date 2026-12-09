#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
using namespace neforce;

class SslAcceptorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslAcceptorTest, DefaultConstructor) {
    ssl_acceptor acceptor;
    EXPECT_FALSE(acceptor.is_open());
}

TEST_F(SslAcceptorTest, SetSslContextValid) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(acceptor.set_ssl_context(move(ctx)));
}

TEST_F(SslAcceptorTest, SetSslContextInvalidThrows) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    ssl_context moved_from = move(ctx);
    EXPECT_THROW(acceptor.set_ssl_context(move(ctx)), ssl_exception);
}

TEST_F(SslAcceptorTest, ContextAccessorReturnsRef) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_TRUE(acceptor.context().is_valid());
}

TEST_F(SslAcceptorTest, AcceptSslWithoutOpenThrows) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_THROW(ignore = acceptor.accept_ssl(), value_exception);
}

TEST_F(SslAcceptorTest, AcceptSslNonblockWithoutOpenReturnsNone) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    auto result = acceptor.accept_ssl_nonblock();
    EXPECT_FALSE(result.has_value());
}

TEST_F(SslAcceptorTest, AsyncAcceptWithoutOpenDeliversError) {
    reactor ioc;
    ssl_acceptor acceptor;
    const auto outcome = test::run(ioc, acceptor.async_accept());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}
