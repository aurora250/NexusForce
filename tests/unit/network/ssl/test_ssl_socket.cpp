#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/thread.hpp>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/async/io/registered_buffer.hpp>
#    include <sys/socket.h>
#    include <unistd.h>
#endif
#include <helper/tls_vectors.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;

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
    const auto outcome = ::test::run(ioc, sock.async_handshake());
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(SslSocketTest, AsyncReadWithoutTlsRoutesToTcpSocket) {
    reactor ioc;
    ssl_socket sock;
    sock.open(ip_family::inet4);
    char buf[16];
    const auto outcome = ::test::run(ioc, sock.async_read_some({buf, sizeof(buf)}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    sock.close();
}

TEST_F(SslSocketTest, AsyncWriteWithoutTlsRoutesToTcpSocket) {
    reactor ioc;
    ssl_socket sock;
    sock.open(ip_family::inet4);
    const auto outcome = ::test::run(ioc, sock.async_write_some({"x", 1}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
    sock.close();
}

TEST_F(SslSocketTest, DtlsSocketReportsDtlsAndValidatesTransport) {
    ssl_socket sock;
    ssl_context ctx(ssl_method::dtls_client);
    EXPECT_FALSE(sock.is_dtls());
    sock.open(ip_family::inet4);
    sock.prepare_client_ssl(ctx, "127.0.0.1");
    EXPECT_TRUE(sock.is_ssl());
    EXPECT_TRUE(sock.is_dtls());
    EXPECT_FALSE(sock.read_would_block());
    EXPECT_FALSE(sock.session_reused());
    EXPECT_NO_THROW(sock.drain_session_tickets());
    EXPECT_EQ(sock.peer_certificate_info(), "");
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
    sock.close();
    EXPECT_FALSE(sock.is_ssl());
    EXPECT_FALSE(sock.is_dtls());
}

TEST_F(SslSocketTest, DtlsInitRequiresAnOpenSocketAndValidContext) {
    ssl_context server_ctx(ssl_method::dtls_server);
    ssl_socket server;
    EXPECT_THROW(server.init_server_ssl(server_ctx), value_exception);
    server.open(ip_family::inet4);
    ssl_context invalid_ctx(ssl_method::dtls_server);
    ssl_context moved = move(invalid_ctx);
    EXPECT_THROW(server.init_server_ssl(invalid_ctx), ssl_exception);
    EXPECT_FALSE(server.is_open());
    ssl_socket loaded;
    loaded.open(ip_family::inet4);
    ssl_socket moved_into(move(loaded));
    ssl_socket assigned;
    assigned = move(moved_into);
    EXPECT_TRUE(assigned.is_open());
    assigned.close();
}

TEST_F(SslSocketTest, ModelAndAsyncPathRejectDisabledTlsBuffers) {
    ssl_socket sock;
    EXPECT_EQ(sock.model(), io_model::readiness);
    sock.open(ip_family::inet4);
    ssl_context ctx(ssl_method::tls_client);
    sock.prepare_client_ssl(ctx, "localhost");
    reactor ioc;
    const auto empty_read = ::test::run(ioc, sock.async_read_some(memory_view<char>()));
    ASSERT_TRUE(empty_read);
    EXPECT_EQ(*empty_read, 0u);
    const auto empty_write = ::test::run(ioc, sock.async_write_some(memory_view<const char>()));
    ASSERT_TRUE(empty_write);
    EXPECT_EQ(*empty_write, 0u);
    sock.close();
}

TEST_F(SslSocketTest, PeerCertificateInfoAndAlpnAfterTlsHandshake) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_alpn_protos({"http/1.1"});
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    thread server_thread([&]() {
        try {
            auto accepted = acceptor.accept();
            ssl_socket socket(move(accepted));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char request[8] = {};
            static_cast<void>(socket.receive(memory_view<char>(request, sizeof(request))));
            socket.send_all(memory_view<const char>("ok", 2));
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"http/1.1"});
    ssl_socket client;
    client.open();
    const bool connected = client.connect(*endpoint, milliseconds(2000));
    bool handshake_ok = false;
    if (connected) {
        try {
            client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000));
            handshake_ok = true;
        } catch (...) {
        }
    }
    if (!connected || !handshake_ok) {
        server_thread.join();
        FAIL() << "client handshake failed";
        return;
    }
    EXPECT_FALSE(client.session_reused());
    EXPECT_FALSE(client.read_would_block());
    EXPECT_EQ(client.get_alpn_negotiated(), "http/1.1");
    const x509_cert certificate = client.get_ssl_stream().peer_certificate();
    ASSERT_TRUE(certificate.is_valid());
    const string info = client.peer_certificate_info();
    EXPECT_NE(info.find("Subject:"), string::npos) << info.data();
    EXPECT_NE(info.find("Issuer:"), string::npos) << info.data();
    EXPECT_EQ(client.send(memory_view<const char>()), 0);
    EXPECT_EQ(client.receive(memory_view<char>()), 0);
    EXPECT_EQ(client.send(memory_view<const char>("hi", 2)), 2);
    char response[8] = {};
    EXPECT_EQ(client.receive(memory_view<char>(response, sizeof(response))), 2);
    EXPECT_EQ(memcmp(response, "ok", 2), 0);
    client.close();
    server_thread.join();
}

TEST_F(SslSocketTest, ExportKeyingMaterialWithoutSslThrows) {
    ssl_socket socket;
    const byte_t context[2] = {1, 2};
    EXPECT_THROW(ignore = socket.export_keying_material("label", const_byte_view(context, sizeof(context)), 16),
                 ssl_exception);
}

TEST_F(SslSocketTest, PeerOcspResponsesWithoutSslReturnsEmpty) {
    ssl_socket socket;
    EXPECT_TRUE(socket.peer_ocsp_responses().empty());
    socket.open();
    EXPECT_TRUE(socket.peer_ocsp_responses().empty());
    socket.close();
}

TEST_F(SslSocketTest, PreparedClientWithoutHostnameCoversEmptyBranches) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_socket sock;
    sock.open(ip_family::inet4);
    EXPECT_NO_THROW(sock.prepare_client_ssl(ctx));
    EXPECT_TRUE(sock.is_ssl());
    EXPECT_FALSE(sock.is_dtls());
    sock.close();
}

TEST_F(SslSocketTest, InvalidPreparedStreamExercisesFallbackAndGuards) {
    ssl_context ctx(ssl_method::tls_client);
    ssl_socket sock;
    sock.open(ip_family::inet4);
    sock.prepare_client_ssl(ctx, "localhost");
    EXPECT_TRUE(sock.is_ssl());
    EXPECT_FALSE(sock.is_dtls());
    const ssl_socket& const_sock = sock;
    EXPECT_TRUE(const_sock.get_ssl_stream().is_valid());
    void* state = sock.get_ssl_stream().release();
    ASSERT_NE(state, nullptr);
    sock.get_ssl_stream().destroy_released(state);
    EXPECT_FALSE(sock.get_ssl_stream().is_valid());
    EXPECT_FALSE(sock.is_dtls());
    EXPECT_EQ(sock.peer_certificate_info(), "");
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
    EXPECT_THROW(ignore = sock.export_keying_material("label", const_byte_view(), 16), ssl_exception);
    EXPECT_NO_THROW(sock.drain_session_tickets());
    EXPECT_EQ(sock.send(memory_view<const char>()), 0);
    EXPECT_EQ(sock.receive(memory_view<char>()), 0);
    EXPECT_FALSE(sock.session_reused());
    reactor ioc;
    const auto handshake = ::test::run(ioc, sock.async_handshake());
    ASSERT_FALSE(handshake);
    EXPECT_TRUE(handshake.error());
    char buffer[4] = {};
    const auto read_result = ::test::run(ioc, sock.async_read_some({buffer, sizeof(buffer)}));
    ASSERT_FALSE(read_result);
    EXPECT_TRUE(read_result.error());
    const auto write_result = ::test::run(ioc, sock.async_write_some({"x", 1}));
    ASSERT_FALSE(write_result);
    EXPECT_TRUE(write_result.error());
    sock.close();
}

TEST_F(SslSocketTest, DtlsClientInitFailureSkipsNonblockingHandshakePath) {
    ssl_context ctx(ssl_method::dtls_client);
    udp_socket udp;
    udp.open(ip_family::inet4);
    ssl_socket sock(udp.release());
    EXPECT_TRUE(sock.is_open());
    EXPECT_THROW(sock.init_client_ssl(ctx, "127.0.0.1", nullptr, milliseconds(1)), ssl_exception);
    EXPECT_FALSE(sock.is_open());
}

TEST_F(SslSocketTest, AsyncHandshakeAndIoOnLoopback) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_ok{false};
    thread server_thread([&]() {
        try {
            tcp_socket raw = acceptor.accept();
            ssl_socket server(move(raw));
            server.init_server_ssl(server_ctx, milliseconds(3000));
            const char pong[] = "pong";
            server.send_all({pong, 4});
            char buffer[8] = {};
            const ssize_t count = server.receive({buffer, sizeof(buffer)});
            if (count == 4 && string_view(buffer, 4) == "ping") {
                server_ok.store(true);
            }
            server.close();
        } catch (...) {
        }
    });
    ssl_context client_ctx(ssl_method::tls_client);
    client_ctx.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(3000)));
    client.prepare_client_ssl(client_ctx, "localhost");
    reactor ioc;
    const auto handshake = ::test::run(ioc, client.async_handshake());
    ASSERT_TRUE(handshake);
    char reply[8] = {};
    const auto read_result = ::test::run(ioc, client.async_read_some({reply, sizeof(reply)}));
    ASSERT_TRUE(read_result);
    EXPECT_EQ(*read_result, 4u);
    EXPECT_EQ(string_view(reply, *read_result), "pong");
    const auto write_result = ::test::run(ioc, client.async_write_some({"ping", 4}));
    ASSERT_TRUE(write_result);
    EXPECT_EQ(*write_result, 4u);
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_ok.load());
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(SslSocketTest, ReadIntoRegisteredBufferCoversOwnerAndCompletionPaths) {
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    ASSERT_EQ(::write(fds[1], "fixed", 5), 5);
    reactor::options options;
    options.kind = reactor::backend::completion;
    options.batch = 8;
    options.buffer_pool_size = 2;
    reactor ioc(options);
    if (ioc.kind() != reactor::backend::completion || !ioc.has_registered_buffers()) {
        ::close(fds[0]);
        ::close(fds[1]);
        GTEST_SKIP() << "io_uring or registered buffers are unavailable";
    }
    auto buffer = registered_buffer::acquire(ioc);
    ASSERT_TRUE(buffer);
    ssl_socket socket(fds[0]);
    socket.bind_reactor(ioc);
    const auto read = ::test::run(ioc, socket.read_into(*buffer));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, 5u);
    EXPECT_EQ(string_view(buffer->bytes().data(), *read), "fixed");
    ssl_socket unbound;
    const auto mismatch = ::test::run(ioc, unbound.read_into(*buffer));
    ASSERT_FALSE(mismatch);
    EXPECT_TRUE(mismatch.error());
    ::close(fds[1]);
    socket.close();
}

TEST_F(SslSocketTest, InitOnClosedDescriptorCoversNonblockingFailureBranches) {
    ssl_context server_ctx(ssl_method::tls_server);
    socket_base base;
    base.open(ip_family::inet4);
    const native_socket_type fd = base.release();
    ::close(fd);
    ssl_socket server(fd);
    EXPECT_TRUE(server.is_open());
    EXPECT_THROW(server.init_server_ssl(server_ctx), ssl_exception);

    ssl_context client_ctx(ssl_method::tls_client);
    socket_base client_base;
    client_base.open(ip_family::inet4);
    const native_socket_type client_fd = client_base.release();
    ::close(client_fd);
    ssl_socket client(client_fd);
    EXPECT_TRUE(client.is_open());
    EXPECT_THROW(client.init_client_ssl(client_ctx, "localhost"), ssl_exception);

    ssl_context dtls_server_ctx(ssl_method::dtls_server);
    socket_base dtls_server_base;
    dtls_server_base.open(ip_family::inet4);
    const native_socket_type dtls_server_fd = dtls_server_base.release();
    ::close(dtls_server_fd);
    ssl_socket dtls_server(dtls_server_fd);
    EXPECT_THROW(dtls_server.init_server_ssl(dtls_server_ctx, milliseconds(10)), ssl_exception);

    ssl_context dtls_client_ctx(ssl_method::dtls_client);
    socket_base dtls_client_base;
    dtls_client_base.open(ip_family::inet4);
    const native_socket_type dtls_client_fd = dtls_client_base.release();
    ::close(dtls_client_fd);
    ssl_socket dtls_client(dtls_client_fd);
    EXPECT_THROW(dtls_client.init_client_ssl(dtls_client_ctx, "127.0.0.1", nullptr, milliseconds(10)), ssl_exception);
}

TEST_F(SslSocketTest, InvalidPreparedNonEmptyIoFallsBackToTcp) {
    int fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    ssl_context ctx(ssl_method::tls_client);
    ssl_socket sock(fds[0]);
    sock.prepare_client_ssl(ctx, "localhost");
    void* state = sock.get_ssl_stream().release();
    ASSERT_NE(state, nullptr);
    sock.get_ssl_stream().destroy_released(state);
    ASSERT_FALSE(sock.get_ssl_stream().is_valid());
    ASSERT_EQ(::write(fds[1], "ab", 2), 2);
    char buffer[4] = {};
    EXPECT_EQ(sock.receive({buffer, sizeof(buffer)}), 2);
    EXPECT_EQ(string_view(buffer, 2), "ab");
    EXPECT_EQ(sock.send({"cd", 2}), 2);
    char peer[4] = {};
    ASSERT_EQ(::read(fds[1], peer, 2), 2);
    EXPECT_EQ(string_view(peer, 2), "cd");
    sock.close();
    ::close(fds[1]);

    int plain_fds[2] = {-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, plain_fds), 0);
    ssl_socket plain(plain_fds[0]);
    EXPECT_EQ(plain.send({"ef", 2}), 2);
    char plain_peer[4] = {};
    ASSERT_EQ(::read(plain_fds[1], plain_peer, 2), 2);
    EXPECT_EQ(string_view(plain_peer, 2), "ef");
    plain.close();
    ::close(plain_fds[1]);
}
#endif

TEST_F(SslSocketTest, DrainSessionTicketsWithoutSslIsNoop) {
    ssl_socket sock;
    EXPECT_NO_THROW(sock.drain_session_tickets());
}

TEST_F(SslSocketTest, SessionReusedWithoutSslReturnsFalse) {
    ssl_socket sock;
    EXPECT_FALSE(sock.session_reused());
}

TEST_F(SslSocketTest, PeerCertificateInfoWithEmptySubjectAndIssuer) {
    const string certificate_pem = R"(-----BEGIN CERTIFICATE-----
MIHtMIGVoAMCAQICAQEwCgYIKoZIzj0EAwIwADAgFw0yMDAxMDEwMDAwMDBaGA8y
MDUwMDEwMTAwMDAwMFowADBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABIFDJfH/
1Eg58zISVXCGSqg70aFfeEfgX6+6mBF5KU7opGQ4IlnVyMPmrxQPO567ABqqoLio
WLuFmWf0jndtTQIwCgYIKoZIzj0EAwIDRwAwRAIgWl/fEEZxHbH+R2+tCVrM+jOC
7cXfVW/WIu4/gPS0Pk4CIByq/JfZxUXt+U5+tTfXhL808lJp/2bOys+V2hdm6XsJ
-----END CERTIFICATE-----
)";
    const string private_key_pem = R"(-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgWStPRGK8Jsv9g2Uj
Af2EyJ8IGC9RcUy8SfV/XYN5EI2hRANCAASBQyXx/9RIOfMyElVwhkqoO9GhX3hH
4F+vupgReSlO6KRkOCJZ1cjD5q8UDzueuwAaqqC4qFi7hZln9I53bU0C
-----END PRIVATE KEY-----
)";

    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(certificate_pem, private_key_pem));
    tcp_acceptor acceptor;
    const auto bind = ip_address::parse("127.0.0.1", ports{0});
    ASSERT_TRUE(bind);
    acceptor.open(*bind, 4);
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(3000)));
    atomic<bool> server_ok{false};
    thread server_thread([&]() {
        try {
            tcp_socket raw = acceptor.accept();
            ssl_socket server(move(raw));
            server.init_server_ssl(server_context, milliseconds(3000));
            server_ok.store(true);
            server.close();
        } catch (...) {
        }
    });
    bool handshake_ok = false;
    try {
        client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000));
        handshake_ok = true;
    } catch (...) {
    }
    if (!handshake_ok) {
        client.close();
        server_thread.join();
        FAIL() << "client handshake failed";
        return;
    }
    const x509_cert certificate = client.get_ssl_stream().peer_certificate();
    EXPECT_TRUE(certificate.is_valid());
    EXPECT_TRUE(certificate.subject().to_string().empty());
    EXPECT_TRUE(certificate.issuer().to_string().empty());
    EXPECT_EQ(client.peer_certificate_info(), "");
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_ok.load());
}
