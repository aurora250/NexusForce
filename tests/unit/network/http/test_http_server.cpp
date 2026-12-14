#include <NeForce/network/http/http_server.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

class HttpServerAlpnTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(HttpServerAlpnTest, HttpsConstructorSetsAlpnProtocols) {
    ssl_context ctx(ssl_method::tls_server);
    bool cert_loaded = ctx.load_certificate(server_cert, server_key);
    if (!cert_loaded) {
        GTEST_SKIP() << "Test certificate not found (run 'openssl req -x509 ...' first)";
    }

    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor ioc;
    http_server server(test_port, ioc, move(ctx), 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    EXPECT_TRUE(server.is_running());
    server.stop();
}

TEST_F(HttpServerAlpnTest, LiveHttpsSelectsSniCertificateAndPreservesListenerAlpn) {
    path default_cert;
    path default_key;
    ASSERT_TRUE(test::resolve_test_certificate(default_cert, default_key));
    const auto fixture = default_cert.parent_path() / "vectors/quic/certs";
    ssl_context listener(ssl_method::tls_server);
    ASSERT_TRUE(listener.load_certificate(default_cert, default_key));
    ssl_context alternate(ssl_method::tls_server);
    const auto alternate_cert = fixture / "good.crt.pem";
    ASSERT_TRUE(alternate.load_certificate(alternate_cert, fixture / "good.key.pem"));
    alternate.set_alpn_protos({"unrelated"});
    http_server server(ports(0u), ctx_, move(listener), 2);
    server.add_sni_host("good.example.com", move(alternate));
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::loopback(server.port());

    for (const auto& host: {string("localhost"), string("good.example.com")}) {
        SCOPED_TRACE(host.data());
        ssl_context client_context(ssl_method::tls_client);
        ASSERT_TRUE(client_context.load_verify_locations(default_cert, path{}));
        ASSERT_TRUE(client_context.load_verify_locations(fixture / "ca.crt.pem", path{}));
        client_context.set_alpn_protos({"http/1.1"});
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(endpoint, milliseconds(1000)));
        try {
            client.init_client_ssl(client_context, host);
        } catch (const ssl_exception& error) {
            FAIL() << error.what();
        }
        EXPECT_EQ(client.get_alpn_negotiated(), "http/1.1");
        const string request = "GET / HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n";
        client.send_all(memory_view<const char>(request.data(), request.size()));
        char response[256]{};
        ASSERT_GT(client.receive(memory_view<char>(response, sizeof(response))), 0);
    }
    server.stop();
}

TEST_F(HttpServerAlpnTest, HttpServerWithoutSslDoesNotCrash) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    http_server server(test_port, ctx_, 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    EXPECT_TRUE(server.is_running());
    server.stop();
}

TEST_F(HttpServerAlpnTest, SslSocketGetAlpnNegotiatedProxyWorks) {
    ssl_socket sock;
    EXPECT_TRUE(sock.get_alpn_negotiated().empty());
    EXPECT_FALSE(sock.is_ssl());
}

TEST_F(HttpServerAlpnTest, SslStreamGetAlpnNegotiatedWithoutHandshake) {
    ssl_context ctx(ssl_method::tls_client);
    ctx.set_alpn_protos({"h2"});
    ssl_stream stream(ctx);
    EXPECT_TRUE(stream.alpn_negotiated().empty());
}

TEST_F(HttpServerAlpnTest, StopUnblocksKeepAliveConnection) {
    ports test_port(0u);
    {
        tcp_acceptor tmp;
        tmp.open(ip_address::loopback());
        auto bound = tmp.local_endpoint();
        if (bound.has_value()) {
            test_port = bound->port();
        }
        tmp.close();
    }

    reactor ioc;
    http_server server(test_port, ioc, 1);
    server.router().get("/stop", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket connection;
    connection.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", test_port);
    ASSERT_TRUE(endpoint.has_value());
    connection.connect(endpoint.value(), milliseconds{3000});
    const string request_text = "GET /stop HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n";
    connection.send_all(memory_view<const char>(request_text.data(), request_text.size()));
    char buffer[4096] = {};
    ASSERT_GT(connection.receive(memory_view<char>(buffer, sizeof(buffer))), 0);

    EXPECT_GT(server.active_socket_count(), 0U);
    const auto started = steady_clock::now();
    server.stop();
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started);
    EXPECT_LT(elapsed.count(), 5000);
    EXPECT_FALSE(server.is_running());
    connection.close();
}

TEST(HttpServerHttp3Test, ClientAuthenticationIsolatesTcpAndRotatesTrust) {
    path certificate;
    path private_key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, private_key));
    auto trust = make_shared<x509_store>();
    ASSERT_TRUE(trust->load_file(certificate));

    reactor server_ioc;
    http_server server(ports(0u), server_ioc, 1);
    atomic<int> calls{0};
    server.router().get("/private", [&](http_request&, http_response& response) {
        ++calls;
        response.status = http_status::ok;
        response.body = "authenticated";
    });
    http_server::http3_server_config config;
    config.certificate_pem = test::read_text_file(certificate);
    config.private_key_pem = test::read_text_file(private_key);
    config.verify_client = true;
    config.client_trust_store = trust;
    config.accept_timeout = milliseconds(500);
    config.max_connections = 1;

    ASSERT_TRUE(server.start());
    EXPECT_FALSE(server.enable_http3(config));
    server.stop();
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(server.is_running());
    EXPECT_FALSE(server.server()->is_running());
    EXPECT_EQ(calls.load(), 0);

    reactor client_ioc;
    http_client::config options;
    options.preferred = http_client::protocol_preference::http3;
    options.fallback_to_http1 = false;
    options.http3_trust_store = trust;
    options.http3_certificate_pem = config.certificate_pem;
    options.http3_private_key_pem = config.private_key_pem;
    options.connect_timeout = milliseconds(1500);
    options.receive_timeout = milliseconds(1500);
    config.port = server.http3_port();
    const auto url = "https://localhost:" + to_string(config.port) + "/private";
    http_client client(client_ioc, options);
    ASSERT_EQ(client.get(url).body, "authenticated");
    EXPECT_EQ(calls.load(), 1);

    auto invalid = config;
    invalid.private_key_pem = "not a key";
    EXPECT_FALSE(server.enable_http3(invalid));
    EXPECT_EQ(client.get(url).body, "authenticated");
    EXPECT_EQ(calls.load(), 2);

    config.client_trust_store = make_shared<x509_store>();
    ASSERT_TRUE(server.enable_http3(config));
    EXPECT_TRUE(server.http3_running());
    EXPECT_FALSE(server.server()->is_running());
    EXPECT_NE(client.get(url).status, http_status::ok);
    client.close();
    http_client new_client(client_ioc, options);
    EXPECT_NE(new_client.get(url).status, http_status::ok);
    EXPECT_EQ(calls.load(), 2);

    ASSERT_TRUE(server.disable_http3());
    EXPECT_FALSE(server.start());
    EXPECT_FALSE(server.server()->is_running());
    config.client_trust_store = trust;
    config.allow_tcp_with_client_auth = true;
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(server.http3_running());
    EXPECT_TRUE(server.server()->is_running());
}

TEST(HttpServerHttp3Test, StreamProducerSendsIncrementallyWithoutContentLength) {
    path certificate;
    path private_key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, private_key));
    reactor server_ioc;
    atomic<bool> first_seen{false};
    atomic<bool> producer_completed{false};
    atomic<int> producers{0};
    http_server server(ports(0u), server_ioc, 1);
    const auto route = [&](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_header("Content-Length", "1");
        response.trailers["X-Complete"] = "yes";
        response.trailers["Content-Length"] = "1";
        response.stream_body = [&](http_response::body_writer write) {
            ++producers;
            if (!write("first")) {
                return;
            }
            const auto deadline = steady_clock::now() + milliseconds(1500);
            while (!first_seen.load() && steady_clock::now() < deadline) {
                this_thread::sleep_for_ms(2);
            }
            if (first_seen.load()) {
                producer_completed = write(string(192 * 1024, 'x').view());
            }
        };
    };
    server.router().get("/stream", route);
    server.router().head("/stream", route);
    http_server::http3_server_config config;
    config.certificate_pem = test::read_text_file(certificate);
    config.private_key_pem = test::read_text_file(private_key);
    config.accept_timeout = milliseconds(500);
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config options;
    options.preferred = http_client::protocol_preference::http3;
    options.fallback_to_http1 = false;
    options.verify_ssl = false;
    options.receive_timeout = milliseconds(3000);
    http_client client(client_ioc, options);
    http_client_request request;
    request.method = http_method::GET();
    request.host = "127.0.0.1";
    request.port = ports(server.http3_port());
    request.scheme = "https";
    request.path = "/stream";
    size_t consumed = 0;
    http_stream_observer observer;
    observer.on_headers = [](const http_client_response& response) {
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_FALSE(response.headers.contains("content-length"));
    };
    observer.on_data = [&](string_view chunk) {
        if (!first_seen.load()) {
            EXPECT_EQ(chunk, "first");
            first_seen = true;
        }
        consumed += chunk.size();
        return true;
    };
    const auto response = client.request_stream(request, observer);
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(consumed, 5u + 192u * 1024u);
    EXPECT_TRUE(producer_completed.load());
    EXPECT_TRUE(response.trailers.contains("x-complete"));
    EXPECT_FALSE(response.trailers.contains("content-length"));

    request.method = http_method::HEAD();
    const auto head = client.request_stream(request, observer);
    EXPECT_EQ(head.status, http_status::ok);
    EXPECT_EQ(consumed, 5u + 192u * 1024u);
    EXPECT_EQ(producers.load(), 1);
    EXPECT_TRUE(head.trailers.empty());
}
