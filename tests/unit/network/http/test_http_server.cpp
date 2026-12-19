#include <NeForce/network/http/http_server.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    ports reserve_loopback_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback());
        const auto bound = probe.local_endpoint();
        const ports port = bound.has_value() ? bound->port() : ports(0u);
        probe.close();
        return port;
    }

    string raw_http_exchange(const ports port, const string_view request) {
        tcp_socket socket;
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value()) {
            return {};
        }
        if (!socket.connect(endpoint.value(), milliseconds{3000})) {
            return {};
        }
        socket.set_receive_timeout(milliseconds{10000});
        socket.send_all(memory_view<const char>(request.data(), request.size()));
        string response;
        char buffer[4096];
        for (;;) {
            try {
                const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (received <= 0) {
                    break;
                }
                response.append(buffer, static_cast<size_t>(received));
            } catch (...) {
                break;
            }
        }
        socket.close();
        return response;
    }

    string response_cookie(const string& response, const string& name) {
        const string marker = "Set-Cookie: " + name + "=";
        const size_t pos = response.find(marker);
        if (pos == string::npos) {
            return {};
        }
        const size_t begin = pos + marker.size();
        size_t end = response.find(';', begin);
        const size_t crlf = response.find("\r\n", begin);
        if (end == string::npos || (crlf != string::npos && crlf < end)) {
            end = crlf;
        }
        if (end == string::npos) {
            return {};
        }
        return string(response.view(begin, end - begin));
    }

    size_t count_occurrences(const string& text, const string_view needle) {
        size_t count = 0;
        size_t pos = 0;
        while ((pos = text.find(needle, pos)) != string::npos) {
            ++count;
            pos += needle.size();
        }
        return count;
    }
} // namespace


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
    const auto url = "https://localhost:" + to_string(config.port.value()) + "/private";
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

class HttpServerCoreTest : public ::testing::Test {
protected:
    void TearDown() override {}
};

TEST_F(HttpServerCoreTest, PlainServerRoutesSessionsMetricsAndPipelining) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.status_message = "OK";
        response.body = "hello";
    });
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body + "|" + request.parameter("q") + "|" + string(request.header("X-Test"));
    });
    server.router().get("/login", [](http_request& request, http_response& response) {
        request.session->set("user", "alice");
        response.status = http_status::ok;
        response.body = "logged";
    });
    server.router().get("/whoami", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = string(request.session->get("user"));
    });
    server.router().head("/headonly", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "abcdef";
    });
    EXPECT_FALSE(server.enable_metrics_endpoint(""));
    EXPECT_FALSE(server.enable_metrics_endpoint("metrics"));
    EXPECT_TRUE(server.enable_metrics_endpoint("/metrics"));
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        const string response =
                raw_http_exchange(port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.contains("Content-Length: 5\r\n"));
        EXPECT_TRUE(response.ends_with("\r\n\r\nhello"));
    }
    {
        const string response =
                raw_http_exchange(port, "GET /missing HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 404"));
    }
    {
        const string response =
                raw_http_exchange(port, "POST /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 405"));
        EXPECT_TRUE(response.contains("Allow:"));
        EXPECT_TRUE(response.contains("GET"));
    }
    {
        const string response = raw_http_exchange(
                port, "POST /echo?q=abc HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Test: value\r\nContent-Length: 7\r\n"
                      "Connection: close\r\n\r\npayload");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\npayload|abc|value"));
    }
    {
        const string response = raw_http_exchange(port, "POST /echo?q=abc HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                        "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                                                        "5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\nhello world|abc|"));
    }
    {
        const string response =
                raw_http_exchange(port, "POST /echo?q=cc HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: 100-continue\r\n"
                                        "Content-Length: 7\r\nConnection: close\r\n\r\npayload");
        EXPECT_TRUE(response.contains("HTTP/1.1 100 Continue"));
        EXPECT_TRUE(response.contains("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\npayload|cc|"));
    }
    {
        const string response =
                raw_http_exchange(port, "GET /metrics HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.contains("text/plain; version=0.0.4"));
        EXPECT_TRUE(response.contains("http_server_active_connections"));
    }
    {
        const string response =
                raw_http_exchange(port, "HEAD /headonly HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.contains("Content-Length: 6\r\n"));
        EXPECT_TRUE(response.ends_with("\r\n\r\n"));
        EXPECT_FALSE(response.contains("abcdef"));
    }
    {
        const string first =
                raw_http_exchange(port, "GET /login HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(first.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(first.ends_with("\r\n\r\nlogged"));
        const string sid = response_cookie(first, "JSESSIONID");
        ASSERT_FALSE(sid.empty());
        const string cookie_request = "GET /whoami HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: JSESSIONID=" + sid +
                                      "\r\nConnection: close\r\n\r\n";
        const string second = raw_http_exchange(port, cookie_request.view());
        EXPECT_TRUE(second.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(second.ends_with("\r\n\r\nalice"));
    }
    {
        const string response =
                raw_http_exchange(port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                                        "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_EQ(count_occurrences(response, "HTTP/1.1 200"), 2u);
        EXPECT_EQ(count_occurrences(response, "hello"), 2u);
    }
    {
        EXPECT_TRUE(raw_http_exchange(port, "GET /hello HTTP/9.9\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
                            .starts_with("HTTP/1.1 505"));
        EXPECT_TRUE(raw_http_exchange(port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 1\r\n"
                                            "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n\r\n")
                            .starts_with("HTTP/1.1 400"));
        EXPECT_TRUE(raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: something\r\n"
                                            "Content-Length: 1\r\nConnection: close\r\n\r\nx")
                            .starts_with("HTTP/1.1 417"));
        EXPECT_TRUE(raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: abc\r\n"
                                            "Connection: close\r\n\r\n")
                            .starts_with("HTTP/1.1 400"));
        EXPECT_TRUE(raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                            "Transfer-Encoding: gzip\r\nConnection: close\r\n\r\n0\r\n\r\n")
                            .starts_with("HTTP/1.1 501"));
        EXPECT_TRUE(raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                            "Transfer-Encoding: chunked, chunked\r\nConnection: close\r\n\r\n0\r\n\r\n")
                            .starts_with("HTTP/1.1 400"));
        EXPECT_TRUE(raw_http_exchange(port, "POST /echo HTTP/1.0\r\nHost: 127.0.0.1\r\n"
                                            "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n\r\n")
                            .starts_with("HTTP/1.1 400"));
    }
    server.stop();
    EXPECT_FALSE(server.is_running());
}

TEST_F(HttpServerCoreTest, PlainServerEnforcesHeaderAndBodyLimits) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_body_size = byte_size{4};
    server.max_header_count = 3;
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        const string response = raw_http_exchange(
                port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 7\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 413"));
    }
    {
        const string response = raw_http_exchange(
                port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nX-A: 1\r\nX-B: 2\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 431"));
    }
    {
        const string response =
                raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    }
    server.stop();

    const ports small_header_port = reserve_loopback_port();
    ASSERT_NE(small_header_port.value(), 0u);
    reactor small_ioc;
    http_server small_header_server(small_header_port, small_ioc, 1);
    small_header_server.max_server_header_size = byte_size{64};
    small_header_server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    });
    if (!small_header_server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string oversized = raw_http_exchange(
            small_header_port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Long: "
                               "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(oversized.starts_with("HTTP/1.1 431"));
    small_header_server.stop();
}

TEST_F(HttpServerCoreTest, PreBodyHandlerRejectsBeforeReadingBody) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<bool> called{false};
    atomic<bool> body_empty{false};
    atomic<bool> routed{false};
    server.set_pre_body_handler([&](http_request& request, http_response& response) {
        called = true;
        body_empty = request.body.empty();
        response.status = http_status::unauthorized;
        response.status_message = "Unauthorized";
        response.body = "denied";
        return false;
    });
    server.router().post("/upload", [&](http_request&, http_response& response) {
        routed = true;
        response.status = http_status::ok;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 100\r\n"
                                    "Expect: 100-continue\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 401"));
    EXPECT_FALSE(response.contains("100 Continue"));
    EXPECT_TRUE(called);
    EXPECT_TRUE(body_empty);
    EXPECT_FALSE(routed);
    server.stop();
}

TEST_F(HttpServerCoreTest, PreBodyHandlerAllowsRequestBodyRead) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<bool> called{false};
    server.set_pre_body_handler([&](http_request& request, http_response&) {
        called = true;
        return request.header("X-Auth") == "allow";
    });
    server.router().post("/upload", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 5\r\nX-Auth: allow\r\n"
                                    "Connection: close\r\n\r\nhello");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(response.ends_with("\r\n\r\nhello"));
    EXPECT_TRUE(called);
    server.stop();
}


TEST_F(HttpServerCoreTest, PreBodyHandlerRejectsWhenAsyncHttp1Configured) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    atomic<bool> called{false};
    server.set_pre_body_handler([&](http_request&, http_response& response) {
        called = true;
        response.status = http_status::unauthorized;
        response.status_message = "Unauthorized";
        return false;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 100\r\n"
                                    "Expect: 100-continue\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 401"));
    EXPECT_FALSE(response.contains("100 Continue"));
    EXPECT_TRUE(called);
    server.stop();
}
