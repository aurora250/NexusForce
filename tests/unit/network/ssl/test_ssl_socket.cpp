#include <NeForce/network/ssl/ssl_socket.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
using namespace neforce;

class SslSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslSocketTest, DefaultConstructorIsNotSsl) {
    ssl_socket sock;
    EXPECT_FALSE(sock.is_ssl());
}

TEST_F(SslSocketTest, ConstructorFromFd) {
    socket_base base;
    base.open(ip_family::inet4);
    auto fd = base.release();
    ssl_socket sock(fd);
    EXPECT_TRUE(sock.is_open());
    sock.close();
}

TEST_F(SslSocketTest, ConstructorFromTcpSocket) {
    tcp_socket tcp;
    tcp.open(ip_family::inet4);
    ssl_socket ssl(move(tcp));
    EXPECT_TRUE(ssl.is_open());
    ssl.close();
}

TEST_F(SslSocketTest, IsSslInitiallyFalse) {
    ssl_socket sock;
    EXPECT_FALSE(sock.is_ssl());
    EXPECT_EQ(sock.is_ssl(), false);
}

TEST_F(SslSocketTest, SslAccessorThrowsWhenNotInitialized) {
    ssl_socket sock;
    EXPECT_THROW(ignore = sock.get_ssl_stream(), ssl_exception);
}

TEST_F(SslSocketTest, SslConstAccessorThrowsWhenNotInitialized) {
    const ssl_socket sock;
    EXPECT_THROW(ignore = sock.get_ssl_stream(), ssl_exception);
}

TEST_F(SslSocketTest, InitServerSslWithoutOpenThrows) {
    ssl_socket sock;
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_THROW(sock.init_server_ssl(ctx), value_exception);
}

TEST_F(SslSocketTest, InitClientSslWithoutOpenThrows) {
    ssl_socket sock;
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_THROW(sock.init_client_ssl(ctx, "localhost"), value_exception);
}

TEST_F(SslSocketTest, InitServerSslWithInvalidContextThrows) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_server);
    ssl_context moved_from = move(ctx);
    EXPECT_THROW(sock.init_server_ssl(ctx), ssl_exception);
    sock.close();
}

TEST_F(SslSocketTest, PeerCertificateInfoWithoutSslReturnsEmpty) {
    ssl_socket sock;
    EXPECT_EQ(sock.peer_certificate_info(), "");
}

TEST_F(SslSocketTest, SendWithoutSslFallsBackToTcp) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.send(memory_view<const char>()), 0);
    sock.close();
}

TEST_F(SslSocketTest, SendEmptyDataReturnsZeroAfterOpen) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.send(memory_view<const char>()), 0);
    sock.close();
}

TEST_F(SslSocketTest, ReceiveEmptyBufferReturnsZeroAfterOpen) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.receive(memory_view<char>()), 0);
    sock.close();
}

TEST_F(SslSocketTest, ReceiveWithoutSslFallsBackToTcp) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_EQ(sock.receive(memory_view<char>()), 0);
    sock.close();
}

TEST_F(SslSocketTest, CloseReturnsTrueWhenAlreadyClosed) {
    ssl_socket sock;
    EXPECT_TRUE(sock.close());
}

TEST_F(SslSocketTest, MoveConstructorPreservesOpenState) {
    ssl_socket sock1;
    sock1.open(ip_family::inet4);
    EXPECT_TRUE(sock1.is_open());

    ssl_socket sock2(move(sock1));
    EXPECT_TRUE(sock2.is_open());
    EXPECT_FALSE(sock1.is_open());
    sock2.close();
}

class SslAlpnNegotiateTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(SslAlpnNegotiateTest, StreamWithoutSslReturnsEmpty) {
    ssl_stream stream;
    EXPECT_TRUE(stream.alpn_negotiated().empty());
}

TEST_F(SslAlpnNegotiateTest, StreamBeforeHandshakeReturnsEmpty) {
    ssl_context ctx(ssl_method::tls_server);
    ssl_stream stream(ctx);
    auto alpn = stream.alpn_negotiated();
    EXPECT_TRUE(alpn.empty());
}

TEST_F(SslAlpnNegotiateTest, StreamWithClientContextNoHandshake) {
    ssl_context ctx(ssl_method::tls_client);
    ctx.set_alpn_protos({"h2", "http/1.1"});
    ssl_stream stream(ctx);
    auto alpn = stream.alpn_negotiated();
    EXPECT_TRUE(alpn.empty());
}

TEST_F(SslAlpnNegotiateTest, SocketWithoutSslReturnsEmpty) {
    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
}

TEST_F(SslAlpnNegotiateTest, SocketWithSslNoHandshakeReturnsEmpty) {
    ssl_context ctx(ssl_method::tls_server);
    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
}

TEST_F(SslAlpnNegotiateTest, ContextSetAlpnProtosH2) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_alpn_protos({"h2", "http/1.1"}));
}

TEST_F(SslAlpnNegotiateTest, ContextSetAlpnProtosHttp11Only) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_alpn_protos({"http/1.1"}));
}

TEST_F(SslAlpnNegotiateTest, ContextSetAlpnProtosEmpty) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_alpn_protos({}));
}

TEST_F(SslAlpnNegotiateTest, ContextSetAlpnProtosTwiceKeepsContextValid) {
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(ctx.set_alpn_protos({"h2", "http/1.1"}));
    EXPECT_NO_THROW(ctx.set_alpn_protos({"h2"}));
    EXPECT_TRUE(ctx.is_valid());
    EXPECT_NE(ctx.native_handle(), nullptr);
}

TEST_F(SslAlpnNegotiateTest, ContextSetAlpnProtosEmptyKeepsContextValid) {
    ssl_context ctx(ssl_method::tls_server);
    ctx.set_alpn_protos({"h2"});
    EXPECT_NO_THROW(ctx.set_alpn_protos({}));
    EXPECT_TRUE(ctx.is_valid());
    EXPECT_NE(ctx.native_handle(), nullptr);
}

TEST_F(SslSocketTest, PrepareServerSslWithoutOpenThrows) {
    ssl_socket sock;
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_THROW(sock.prepare_server_ssl(ctx), value_exception);
}

TEST_F(SslSocketTest, PrepareClientSslWithoutOpenThrows) {
    ssl_socket sock;
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_THROW(sock.prepare_client_ssl(ctx), value_exception);
}

TEST_F(SslSocketTest, PrepareServerSslInvalidContextThrows) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_server);
    ssl_context moved_from = move(ctx);
    (void) moved_from;
    EXPECT_THROW(sock.prepare_server_ssl(ctx), ssl_exception);
    sock.close();
}

TEST_F(SslSocketTest, PrepareClientSslInvalidContextThrows) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_client);
    ssl_context moved_from = move(ctx);
    (void) moved_from;
    EXPECT_THROW(sock.prepare_client_ssl(ctx), ssl_exception);
    sock.close();
}

TEST_F(SslSocketTest, PrepareServerSslMarksSslWithoutHandshake) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_server);
    EXPECT_NO_THROW(sock.prepare_server_ssl(ctx));
    EXPECT_TRUE(sock.is_ssl());
    sock.close();
}

TEST_F(SslSocketTest, PrepareClientSslWithHostnameMarksSsl) {
    ssl_socket sock;
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(sock.prepare_client_ssl(ctx, "localhost"));
    EXPECT_TRUE(sock.is_ssl());
    sock.close();
}

TEST_F(SslSocketTest, AsyncHandshakeBeforePrepareDeliversError) {
    reactor ioc;
    ssl_socket sock;
    const auto outcome = test::run(ioc, sock.async_handshake());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(SslSocketTest, AsyncReadWithoutTlsRoutesToTcpSocket) {
    reactor ioc;
    ssl_socket sock;
    sock.open(ip_family::inet4);
    char buf[16];
    const auto outcome = test::run(ioc, sock.async_read_some({buf, sizeof(buf)}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    sock.close();
}

TEST_F(SslSocketTest, AsyncWriteWithoutTlsRoutesToTcpSocket) {
    reactor ioc;
    ssl_socket sock;
    sock.open(ip_family::inet4);
    const auto outcome = test::run(ioc, sock.async_write_some({"x", 1}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    sock.close();
}
