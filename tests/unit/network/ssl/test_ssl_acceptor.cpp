#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/network/ssl/sni_manager.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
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

TEST_F(SslAcceptorTest, InvalidContextIsRejectedByAcceptPaths) {
    ssl_acceptor acceptor;
    acceptor.context().reset();
    acceptor.open(ip_address::loopback());
    EXPECT_THROW(ignore = acceptor.accept_ssl(), ssl_exception);
    EXPECT_THROW(ignore = acceptor.accept_ssl_nonblock(), ssl_exception);
    ssl_context valid_ctx(ssl_method::tls_server);
    ssl_context moved = move(valid_ctx);
    EXPECT_THROW(acceptor.set_ssl_context(move(valid_ctx)), ssl_exception);
    acceptor.set_ssl_context(move(moved));
    EXPECT_TRUE(acceptor.context().is_valid());
    acceptor.close();
}

TEST_F(SslAcceptorTest, NonblockingAcceptReturnsNoneWhenNoClientPending) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    EXPECT_FALSE(acceptor.accept_ssl_nonblock().has_value());
    acceptor.close();
}

TEST_F(SslAcceptorTest, SniManagerLifecycleAndSelectWithoutManager) {
    ssl_acceptor acceptor;
    ssl_context ctx(ssl_method::tls_server);
    acceptor.set_ssl_context(move(ctx));
    EXPECT_FALSE(acceptor.has_sni_manager());
    auto manager = make_shared<sni_manager>();
    ssl_context special(ssl_method::tls_server);
    manager->add_host("special.example", move(special));
    acceptor.set_sni_manager(manager);
    EXPECT_TRUE(acceptor.has_sni_manager());
    acceptor.clear_sni_manager();
    EXPECT_FALSE(acceptor.has_sni_manager());
    const ssl_acceptor& const_acceptor = acceptor;
    EXPECT_EQ(&const_acceptor.context(), &acceptor.context());
    reactor ioc;
    ssl_acceptor unopened;
    ssl_context async_ctx(ssl_method::tls_server);
    unopened.set_ssl_context(move(async_ctx));
    const auto outcome = test::run(ioc, unopened.async_accept());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}
