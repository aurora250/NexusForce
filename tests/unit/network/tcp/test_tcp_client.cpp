#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TcpClientTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(TcpClientTest, DefaultConstructor) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.is_connected());
    EXPECT_EQ(client.connected_host(), "");
}

TEST_F(TcpClientTest, SetConnectTimeoutPositive) {
    tcp_client client(ctx_);
    EXPECT_NO_THROW(client.set_connect_timeout(milliseconds(3000)));
    EXPECT_EQ(client.connect_timeout(), milliseconds(3000));
}

TEST_F(TcpClientTest, SetConnectTimeoutZeroThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_connect_timeout(milliseconds(0)), value_exception);
}

TEST_F(TcpClientTest, SetConnectTimeoutNegativeThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_connect_timeout(milliseconds(-1)), value_exception);
}

TEST_F(TcpClientTest, SetSendTimeoutZeroThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_send_timeout(milliseconds(0)), value_exception);
}

TEST_F(TcpClientTest, SetRecvTimeoutZeroThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_recv_timeout(milliseconds(0)), value_exception);
}

TEST_F(TcpClientTest, SetAutoReconnectZeroAttemptsThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_auto_reconnect(true, 0), value_exception);
}

TEST_F(TcpClientTest, SetReconnectDelayNegativeThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(client.set_reconnect_delay(milliseconds(-1)), value_exception);
}

TEST_F(TcpClientTest, DefaultAutoReconnectDisabled) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.is_auto_reconnect());
    EXPECT_FALSE(client.is_reconnecting());
}

TEST_F(TcpClientTest, SocketAccessorWithoutConnectThrows) {
    tcp_client client(ctx_);
    EXPECT_THROW(ignore = client.socket(), value_exception);
}

TEST_F(TcpClientTest, ConstSocketAccessorWithoutConnectThrows) {
    const tcp_client client(ctx_);
    EXPECT_THROW(ignore = client.socket(), value_exception);
}

TEST_F(TcpClientTest, ConnectEmptyHostReturnsFalse) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.connect("", ports(80)));
}

TEST_F(TcpClientTest, ConnectZeroPortReturnsFalse) {
    tcp_client client(ctx_);
    ports zero(0u);
    EXPECT_FALSE(client.connect("localhost", zero));
}

TEST_F(TcpClientTest, DisconnectWithoutConnectIsSafe) {
    tcp_client client(ctx_);
    EXPECT_NO_THROW(client.disconnect());
}

TEST_F(TcpClientTest, SetPreferIpv6) {
    tcp_client client(ctx_);
    client.set_prefer_ipv6(true);
    EXPECT_TRUE(client.prefer_ipv6());
    client.set_prefer_ipv6(false);
    EXPECT_FALSE(client.prefer_ipv6());
}

TEST_F(TcpClientTest, SendNullDataReturnsMinusOne) {
    tcp_client client(ctx_);
    EXPECT_EQ(client.send(nullptr, 16), -1);
}

TEST_F(TcpClientTest, SendZeroLengthReturnsZero) {
    tcp_client client(ctx_);
    EXPECT_EQ(client.send(nullptr, 0), 0);
}

TEST_F(TcpClientTest, ReceiveNullDataReturnsMinusOne) {
    tcp_client client(ctx_);
    EXPECT_EQ(client.receive(nullptr, 16), -1);
}

TEST_F(TcpClientTest, ReceiveZeroLengthReturnsZero) {
    tcp_client client(ctx_);
    EXPECT_EQ(client.receive(nullptr, 0), 0);
}

TEST_F(TcpClientTest, SendAllNullDataReturnsFalse) {
    tcp_client client(ctx_);
    EXPECT_FALSE(client.send_all(nullptr, 16));
}

TEST_F(TcpClientTest, SendAllZeroLengthReturnsTrue) {
    tcp_client client(ctx_);
    EXPECT_TRUE(client.send_all(nullptr, 0));
}

TEST_F(TcpClientTest, ExceptionHandlerIsCalled) {
    tcp_client client(ctx_);
    bool called = false;
    client.set_exception_handler([&called](const neforce::exception&) { called = true; });
    client.connect("", ports(80));
    EXPECT_TRUE(called);
}

TEST_F(TcpClientTest, ConnectInvalidHostReturnsFalse) {
    dns::dns_resolver::config cfg;
    cfg.server = "127.0.0.1";
    cfg.port = ports(9u);
    cfg.timeout = milliseconds(200);
    tcp_client client(cfg, ctx_);
    client.get_dns_resolver().set_max_udp_retries(0);

    EXPECT_FALSE(client.connect("invalid-host-that-does-not-exist.test", ports(80)));
    EXPECT_FALSE(client.is_connected());
}

class SslClientTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(SslClientTest, DefaultConstructor) {
    ssl_client client(ctx_);
    EXPECT_FALSE(client.is_connected());
    EXPECT_FALSE(client.is_ssl_initialized());
}

TEST_F(SslClientTest, HasSslContextInitiallyFalse) {
    ssl_client client(ctx_);
    EXPECT_FALSE(client.has_ssl_context());
}

TEST_F(SslClientTest, ConstructorWithSslContext) {
    ssl_context ssl_ctx(ssl_method::tls_client);
    ssl_client client(ctx_, move(ssl_ctx));
    EXPECT_TRUE(client.has_ssl_context());
}

TEST_F(SslClientTest, LoadCaFileCreatesContext) {
    ssl_client client(ctx_);
    client.load_ca_file(path{"/nonexistent/ca.pem"});
    EXPECT_TRUE(client.has_ssl_context());
}

TEST_F(SslClientTest, SetSslContextValid) {
    ssl_client client(ctx_);
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_NO_THROW(client.set_ssl_context(move(ctx)));
    EXPECT_TRUE(client.has_ssl_context());
}

TEST_F(SslClientTest, SetSslContextInvalidThrows) {
    ssl_client client(ctx_);
    ssl_context ctx(ssl_method::tls_client);
    ssl_context moved_from = move(ctx);
    EXPECT_THROW(client.set_ssl_context(move(ctx)), ssl_exception);
}

TEST_F(SslClientTest, SetVerifyPeerDefaultTrue) {
    ssl_client client(ctx_);
    EXPECT_TRUE(client.get_verify_peer());
}

TEST_F(SslClientTest, SetVerifyPeerFalse) {
    ssl_client client(ctx_);
    EXPECT_NO_THROW(client.set_verify_peer(false));
    EXPECT_FALSE(client.get_verify_peer());
}

TEST_F(SslClientTest, PeerCertificateInfoNotConnectedReturnsEmpty) {
    ssl_client client(ctx_);
    auto info = client.peer_certificate_info();
    EXPECT_EQ(info, "");
}

TEST_F(SslClientTest, CipherNameNotConnectedReturnsEmpty) {
    ssl_client client(ctx_);
    auto name = client.cipher_name();
    EXPECT_EQ(name, "");
}

TEST_F(SslClientTest, ProtocolVersionNotConnectedReturnsEmpty) {
    ssl_client client(ctx_);
    auto version = client.protocol_version();
    EXPECT_EQ(version, "");
}

TEST_F(SslClientTest, PeerCertificateInfoReturnsStringNotStringView) {
    ssl_client client(ctx_);
    auto info = client.peer_certificate_info();
    EXPECT_TRUE((is_same_v<decltype(info), string>) );
}

TEST_F(SslClientTest, CipherNameReturnsStringNotStringView) {
    ssl_client client(ctx_);
    auto name = client.cipher_name();
    EXPECT_TRUE((is_same_v<decltype(name), string>) );
}

TEST_F(SslClientTest, ProtocolVersionReturnsStringNotStringView) {
    ssl_client client(ctx_);
    auto version = client.protocol_version();
    EXPECT_TRUE((is_same_v<decltype(version), string>) );
}

TEST_F(SslClientTest, SslSocketRefNotConnectedThrows) {
    ssl_client client(ctx_);
    EXPECT_THROW(ignore = client.get_ssl_socket(), value_exception);
}

TEST_F(SslClientTest, LoadCaPathCreatesContext) {
    ssl_client client(ctx_);
    client.load_ca_path(path{"/nonexistent/ca_dir"});
    EXPECT_TRUE(client.has_ssl_context());
}


TEST_F(TcpClientTest, AsyncReadBeforeConnectDeliversError) {
    tcp_client client(ctx_);
    char buf[8];
    const auto outcome = test::run(ctx_, client.async_read_some({buf, sizeof(buf)}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(TcpClientTest, AsyncWriteBeforeConnectDeliversError) {
    tcp_client client(ctx_);
    const auto outcome = test::run(ctx_, client.async_write_some({"x", 1}));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(TcpClientTest, AsyncConnectInvalidEndpointDeliversError) {
    tcp_client client(ctx_);
    ip_address invalid;
    const auto outcome = test::run(ctx_, client.async_connect(invalid));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(TcpClientTest, AsyncConnectPreCancelledSlotAborts) {
    tcp_client client(ctx_);
    auto endpoint = ip_address::loopback(ports(9u), ip_family::inet4);

    cancellation_source stop_src;
    cancellation_slot slot(stop_src.signal());
    stop_src.cancel();

    const auto outcome = test::run(ctx_, client.async_connect(endpoint, slot));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::operation_canceled));
}

TEST_F(TcpClientTest, OptionsDNSAndUnconnectedIo) {
    tcp_client client(ctx_);
    client.set_connect_timeout(milliseconds(1500));
    client.set_send_timeout(milliseconds(2500));
    client.set_recv_timeout(milliseconds(3500));
    EXPECT_EQ(client.connect_timeout().count(), 1500);
    EXPECT_EQ(client.send_timeout().count(), 2500);
    EXPECT_EQ(client.recv_timeout().count(), 3500);
    client.set_auto_reconnect(true, 4);
    EXPECT_TRUE(client.is_auto_reconnect());
    EXPECT_EQ(client.reconnect_attempts(), 4);
    client.set_reconnect_delay(milliseconds(25));
    EXPECT_EQ(client.reconnect_delay().count(), 25);
    EXPECT_EQ(client.current_reconnect_attempt(), 0);
    client.set_auto_reconnect(false, 1);
    EXPECT_FALSE(client.is_auto_reconnect());
    EXPECT_EQ(client.reconnect_attempts(), 1);

    dns::dns_resolver::config dns_cfg;
    dns_cfg.server = "127.0.0.1";
    dns_cfg.port = ports(53u);
    dns_cfg.timeout = milliseconds(100);
    EXPECT_NO_THROW(client.set_dns_server(dns_cfg));
    EXPECT_NO_THROW((void) client.get_dns_resolver());
    const tcp_client& const_client = client;
    EXPECT_NO_THROW((void) const_client.get_dns_resolver());

    char data[] = "x";
    char buffer[4]{};
    EXPECT_EQ(client.send(data, 1), -1);
    EXPECT_EQ(client.receive(buffer, 1), -1);
    EXPECT_TRUE(client.receive_all().empty());
    EXPECT_FALSE(client.receive_exact(memory_view<char>(buffer, 1)));
    EXPECT_FALSE(client.receive_line(16).has_value());
    EXPECT_FALSE(client.send_all(data, 1));
    EXPECT_EQ(client.connected_port(), ports::undef);

    ssl_context ssl_ctx(ssl_method::tls_client);
    EXPECT_FALSE(client.upgrade_to_ssl(move(ssl_ctx), "example.com", false));
    EXPECT_FALSE(client.upgrade_to_ssl_for_origin(ssl_context(ssl_method::tls_client), "example.com"));
}

TEST_F(TcpClientTest, LoopbackConnectDataAndCallbacks) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    tcp_client client(ctx_);
    client.set_connect_timeout(milliseconds(2000));
    client.set_send_timeout(milliseconds(1000));
    client.set_recv_timeout(milliseconds(1000));
    bool connected_called = false;
    string callback_host;
    ports callback_port{};
    bool disconnected_called = false;
    client.set_connect_callback([&](const string& host, ports port) {
        connected_called = true;
        callback_host = host;
        callback_port = port;
    });
    client.set_disconnect_callback([&] { disconnected_called = true; });

    ASSERT_TRUE(client.connect("127.0.0.1", endpoint->port()));
    EXPECT_TRUE(connected_called);
    EXPECT_EQ(callback_host, "127.0.0.1");
    EXPECT_EQ(callback_port, endpoint->port());
    EXPECT_TRUE(client.is_connected());
    EXPECT_EQ(client.connected_host(), "127.0.0.1");
    EXPECT_EQ(client.connected_port(), endpoint->port());
    EXPECT_TRUE(client.socket().is_open());
    const tcp_client& const_client = client;
    EXPECT_TRUE(const_client.socket().is_open());

    tcp_socket server = acceptor.accept();
    ASSERT_TRUE(server.set_receive_timeout(milliseconds{1000}));
    EXPECT_EQ(client.send("hello", 5), 5);
    char buffer[64]{};
    EXPECT_EQ(server.receive(memory_view<char>(buffer, sizeof(buffer))), 5);
    EXPECT_EQ(string_view(buffer, 5), "hello");
    EXPECT_TRUE(client.send_all("abc"));
    EXPECT_EQ(server.receive(memory_view<char>(buffer, sizeof(buffer))), 3);

    server.send_all(memory_view<const char>("world", 5));
    EXPECT_EQ(client.receive(buffer, 5), 5);
    EXPECT_EQ(string_view(buffer, 5), "world");
    char exact[2]{};
    server.send_all(memory_view<const char>("ok", 2));
    EXPECT_TRUE(client.receive_exact(memory_view<char>(exact, 2)));
    EXPECT_EQ(string_view(exact, 2), "ok");
    server.send_all(memory_view<const char>("line\r\n", 6));
    const auto line = client.receive_line(64);
    ASSERT_TRUE(line.has_value());
    EXPECT_EQ(*line, "line");
    server.send_all(memory_view<const char>("abcdef", 6));
    const auto limited = client.receive_all(4);
    EXPECT_EQ(string_view(limited.data(), limited.size()), "abcd");
    server.close();
    const auto tail = client.receive_all();
    EXPECT_TRUE(tail.empty());

    client.disconnect();
    EXPECT_TRUE(disconnected_called);
    EXPECT_FALSE(client.is_connected());
    EXPECT_THROW((void) client.socket(), value_exception);
}

TEST_F(TcpClientTest, AutoReconnectSuccessAndFailure) {
    {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
        const auto endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        tcp_client client(ctx_);
        client.set_connect_timeout(milliseconds(1000));
        client.set_send_timeout(milliseconds(1000));
        client.set_recv_timeout(milliseconds(1000));
        client.set_auto_reconnect(true, 2);
        client.set_reconnect_delay(milliseconds(0));
        ASSERT_TRUE(client.connect("127.0.0.1", endpoint->port()));
        tcp_socket first_server = acceptor.accept();
        EXPECT_TRUE(client.socket().is_open());
        client.socket().close();
        EXPECT_FALSE(client.is_connected());
        EXPECT_TRUE(client.send_all("again"));
        tcp_socket second_server = acceptor.accept();
        char buffer[16]{};
        ASSERT_TRUE(second_server.set_receive_timeout(milliseconds{1000}));
        EXPECT_EQ(second_server.receive(memory_view<char>(buffer, sizeof(buffer))), 5);
        EXPECT_EQ(string_view(buffer, 5), "again");
        client.disconnect();
        first_server.close();
        second_server.close();
    }
    {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
        const auto endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        tcp_client client(ctx_);
        client.set_connect_timeout(milliseconds(200));
        int exception_count = 0;
        client.set_exception_handler([&](const exception&) { ++exception_count; });
        client.set_auto_reconnect(true, 1);
        client.set_reconnect_delay(milliseconds(0));
        ASSERT_TRUE(client.connect("127.0.0.1", endpoint->port()));
        tcp_socket first_server = acceptor.accept();
        acceptor.close();
        client.socket().close();
        EXPECT_EQ(client.send("x", 1), -1);
        EXPECT_GE(exception_count, 1);
        EXPECT_FALSE(client.is_connected());
        first_server.close();
    }
}

TEST_F(SslClientTest, SniAndContextManagement) {
    ssl_client client(ctx_);
    client.set_sni_hostname("example.com");
    EXPECT_EQ(client.sni_hostname(), "example.com");
    ssl_context ctx(ssl_method::tls_client);
    client.set_ssl_context(move(ctx));
    EXPECT_TRUE(client.has_ssl_context());
    client.set_verify_peer(false);
    EXPECT_FALSE(client.get_verify_peer());
    client.set_verify_peer(true);
    EXPECT_TRUE(client.get_verify_peer());
    client.clear_ssl_context();
    EXPECT_FALSE(client.has_ssl_context());
    client.load_ca_file(path{"/nonexistent/ca.pem"});
    EXPECT_TRUE(client.has_ssl_context());
    client.clear_ssl_context();
    client.load_ca_path(path{"/nonexistent/ca_dir"});
    EXPECT_TRUE(client.has_ssl_context());
    client.set_session_cache(shared_ptr<ssl_session_cache>{});
}

TEST_F(SslClientTest, PlainLoopbackAndConnectedGuards) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    ssl_client client(ctx_);
    client.set_connect_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", endpoint->port()));
    EXPECT_TRUE(client.is_connected());
    EXPECT_FALSE(client.is_ssl_initialized());
    EXPECT_EQ(client.peer_certificate_info(), "");
    EXPECT_EQ(client.cipher_name(), "");
    EXPECT_EQ(client.protocol_version(), "");
    EXPECT_EQ(client.sni_hostname(), "");
    EXPECT_THROW(client.set_verify_peer(false), ssl_exception);
    EXPECT_THROW(client.set_sni_hostname("x"), ssl_exception);
    ssl_context ctx(ssl_method::tls_client);
    EXPECT_THROW(client.set_ssl_context(move(ctx)), ssl_exception);
    EXPECT_THROW(client.clear_ssl_context(), ssl_exception);
    tcp_socket server = acceptor.accept();
    client.disconnect();
    EXPECT_FALSE(client.is_connected());
    server.close();
}

TEST_F(SslClientTest, InvalidContextConnectFailure) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback(ports(0u), ip_family::inet4));
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    ssl_context raw_ctx(ssl_method::tls_client);
    ssl_context moved_from = move(raw_ctx);
    ssl_client client(ctx_, move(raw_ctx));
    EXPECT_FALSE(client.has_ssl_context());
    int exceptions = 0;
    client.set_exception_handler([&](const exception&) { ++exceptions; });
    client.set_connect_timeout(milliseconds(1000));
    EXPECT_FALSE(client.connect("127.0.0.1", endpoint->port()));
    EXPECT_GE(exceptions, 1);
    EXPECT_FALSE(client.is_connected());
}

TEST(TcpServerTest, LifecycleAndClientHandling) {
    reactor io;
    tcp_server server(ports(0u), io, 1);
    EXPECT_TRUE(server.set_exception_handler([](const exception&) {}));
    EXPECT_FALSE(server.start());
    EXPECT_FALSE(server.start(0));
    ASSERT_TRUE(server.set_client_handler([](unique_ptr<tcp_socket> client) {
        if (client) {
            char buffer[16]{};
            const ssize_t n = client->receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n > 0) {
                client->send_all(memory_view<const char>(buffer, static_cast<size_t>(n)));
            }
        }
    }));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(server.is_running());
    EXPECT_NE(server.port().value(), 0);
    EXPECT_FALSE(server.set_client_handler([](unique_ptr<tcp_socket>) {}));
    EXPECT_FALSE(server.set_exception_handler([](const exception&) {}));
    EXPECT_TRUE(server.start());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(ip_address::loopback(server.port(), ip_family::inet4), milliseconds{2000}));
    ASSERT_TRUE(client.set_receive_timeout(milliseconds{2000}));
    client.send_all(memory_view<const char>("echo", 4));
    char response[16]{};
    const ssize_t received = client.receive(memory_view<char>(response, sizeof(response)));
    EXPECT_EQ(received, 4);
    EXPECT_EQ(string_view(response, 4), "echo");
    client.close();
    server.stop();
    EXPECT_FALSE(server.is_running());
    server.stop();
}

TEST(TcpServerTest, ExceptionHandlerAndStartFailure) {
    {
        reactor io;
        tcp_server server(ports(0u), io, 1);
        atomic<bool> error_seen{false};
        ASSERT_TRUE(server.set_exception_handler([&](const exception&) { error_seen = true; }));
        ASSERT_TRUE(server.set_client_handler(
                [](unique_ptr<tcp_socket>) { NEFORCE_THROW_EXCEPTION(value_exception("handler failed")); }));
        ASSERT_TRUE(server.start());
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(ip_address::loopback(server.port(), ip_family::inet4), milliseconds{2000}));
        for (int i = 0; i < 500 && !error_seen.load(); ++i) {
            this_thread::sleep_for_ms(2);
        }
        EXPECT_TRUE(error_seen.load());
        client.close();
        server.stop();
    }
    {
        tcp_socket occupied;
        occupied.open(ip_family::inet4);
        occupied.bind(ip_address::loopback(ports(0u), ip_family::inet4));
        occupied.listen(1);
        const auto port = occupied.local_endpoint()->port();
        reactor io;
        tcp_server server(port, io, 1);
        ASSERT_TRUE(server.set_client_handler([](unique_ptr<tcp_socket>) {}));
        EXPECT_FALSE(server.start());
        EXPECT_FALSE(server.is_running());
        occupied.close();
    }
}

TEST(SslServerTest, ConfigurationValidation) {
    reactor io;
    ssl_server server(ports(0u), io, 1);
    EXPECT_FALSE(server.start());
    EXPECT_FALSE(server.load_certificate(path{}, path{}));
    EXPECT_FALSE(server.load_certificate(path{"/nonexistent/cert.pem"}, path{"/nonexistent/key.pem"}));
    ssl_context invalid(ssl_method::tls_server);
    EXPECT_THROW(server.set_ssl_context(move(invalid)), ssl_exception);
    EXPECT_FALSE(server.get_ssl_context().has_certificate());
    EXPECT_NO_THROW(server.set_sni_manager(nullptr));
    EXPECT_NO_THROW(server.set_handshake_observer([](milliseconds) {}));
    EXPECT_FALSE(server.is_running());
}
