#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_request_head;

namespace {
    void raw_send(tcp_socket& sock, const string_view data) {
        sock.send_all(memory_view<const char>(data.data(), data.size()));
    }

    class loopback_http_server {
    public:
        loopback_http_server() {
            acceptor_.open(ip_address::loopback());
            const auto bound = acceptor_.local_endpoint();
            if (bound.has_value()) {
                port_ = bound->port();
            }
        }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        NEFORCE_NODISCARD string base_url() const { return "http://127.0.0.1:" + to_string(port_.value()) + "/"; }

        NEFORCE_NODISCARD tcp_socket accept() { return acceptor_.accept(); }

        void close() { acceptor_.close(); }

    private:
        tcp_acceptor acceptor_;
        ports port_{0u};
    };

    http_client_request make_get_request(const loopback_http_server& server, const string& path) {
        http_client_request req;
        req.method = http_method::GET();
        req.host = "127.0.0.1";
        req.port = server.port();
        req.scheme = "http";
        req.path = path;
        return req;
    }
} // namespace


class HttpClientConfigUnit : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
    reactor ctx_;
};

TEST_F(HttpClientConfigUnit, TimeoutSetterUpdatesAllTimeouts) {
    http_client client(ctx_);
    client.set_timeout(milliseconds(1234));
    const auto& cfg = client.get_config();
    EXPECT_EQ(cfg.connect_timeout, milliseconds(1234));
    EXPECT_EQ(cfg.send_timeout, milliseconds(1234));
    EXPECT_EQ(cfg.receive_timeout, milliseconds(1234));
}

TEST_F(HttpClientConfigUnit, RedirectSettersUpdateConfig) {
    http_client client(ctx_);
    client.set_max_redirects(3u);
    client.set_follow_redirects(false);
    const auto& cfg = client.get_config();
    EXPECT_EQ(cfg.max_redirects, 3u);
    EXPECT_FALSE(cfg.follow_redirects);
}

TEST_F(HttpClientConfigUnit, ProxySetAndClear) {
    http_client client(ctx_);
    client.set_proxy("proxy.local", ports(8080u));
    EXPECT_EQ(client.get_config().proxy_host, "proxy.local");
    EXPECT_EQ(client.get_config().proxy_port, ports(8080u));

    client.clear_proxy();
    EXPECT_TRUE(client.get_config().proxy_host.empty());
    EXPECT_EQ(client.get_config().proxy_port, ports::undef);
}

TEST_F(HttpClientConfigUnit, ProxyAuthSetAndClear) {
    http_client client(ctx_);
    client.set_proxy_auth("user", "pass");
    EXPECT_EQ(client.get_config().proxy_username, "user");
    EXPECT_EQ(client.get_config().proxy_password, "pass");

    client.clear_proxy_auth();
    EXPECT_TRUE(client.get_config().proxy_username.empty());
    EXPECT_TRUE(client.get_config().proxy_password.empty());
}

TEST_F(HttpClientConfigUnit, VerifySslSetterUpdatesConfig) {
    http_client client(ctx_);
    client.set_verify_ssl(false);
    EXPECT_FALSE(client.get_config().verify_ssl);
    client.set_verify_ssl(true);
    EXPECT_TRUE(client.get_config().verify_ssl);
}

TEST_F(HttpClientConfigUnit, SetSslContextPropagatesToClient) {
    http_client client(ctx_);
    EXPECT_FALSE(client.get_client().has_ssl_context());
    client.set_ssl_context(ssl_context(ssl_method::tls_client));
    EXPECT_TRUE(client.get_client().has_ssl_context());
}

TEST_F(HttpClientConfigUnit, ClientTypeIsSslClient) { EXPECT_TRUE((is_same_v<http_client::client_type, ssl_client>) ); }

TEST_F(HttpClientConfigUnit, CookieJarRoundTrip) {
    http_client client(ctx_);
    EXPECT_TRUE(client.get_cookies().empty());

    auto cookie = http_cookie::parse("sid=abc123");
    client.set_cookie(cookie, "example.com");

    auto jar = client.get_cookies();
    EXPECT_EQ(jar.size(), 1u);
    EXPECT_EQ(jar.begin()->second.value, "abc123");

    client.clear_cookies();
    EXPECT_TRUE(client.get_cookies().empty());
}

TEST_F(HttpClientConfigUnit, SetConfigReplacesWholeConfig) {
    http_client client(ctx_);
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(999);
    cfg.max_redirects = 9u;
    client.set_config(cfg);
    const auto& got = client.get_config();
    EXPECT_EQ(got.connect_timeout, milliseconds(999));
    EXPECT_EQ(got.max_redirects, 9u);
}

class HttpClientStreamIoTest : public ::testing::Test {
protected:
    reactor ctx_;
};

class HttpClientRetryIoTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpClientStreamIoTest, DefaultConfigEnablesKeepAliveAndRetryPolicy) {
    const http_client::config cfg;
    EXPECT_TRUE(cfg.keep_alive);
    EXPECT_EQ(cfg.keep_alive_idle_timeout, milliseconds(60000));
    EXPECT_EQ(cfg.stream_idle_timeout, milliseconds(300000));
    EXPECT_EQ(cfg.retry.max_attempts, 1u);
}

TEST_F(HttpClientStreamIoTest, StrictMultiplexedPreferenceDoesNotSilentlyStreamOverHttp1) {
    http_client_request request;
    request.scheme = "https";
    request.host = "127.0.0.1";
    request.port = ports(1u);
    http_stream_observer observer;
    bool delivered = false;
    observer.on_data = [&delivered](string_view) {
        delivered = true;
        return true;
    };

    reactor ctx;
    for (const auto preferred:
         {http_client::protocol_preference::http3, http_client::protocol_preference::auto_select}) {
        http_client::config config;
        config.preferred = preferred;
        config.fallback_to_http1 = false;
        config.connect_timeout = milliseconds(100);
        http_client client(ctx, config);
        const auto response = client.request_stream(request, observer);
        EXPECT_EQ(response.status, http_status::internal_server_error);
        EXPECT_EQ(response.status_message, "HTTP/3 connection failed");
        EXPECT_FALSE(client.is_connected());
    }
    EXPECT_FALSE(delivered);
}

TEST_F(HttpClientStreamIoTest, ContentLengthZeroCompletesWithoutWaitingForClose) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    thread server_thread([&server] {
        tcp_socket sock = server.accept();
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        this_thread::sleep_for_ms(1500);
        sock.close();
    });
    const auto start = steady_clock::now();
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/empty"), observer);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_LT(elapsed.count(), 1000);
}

TEST_F(HttpClientStreamIoTest, HostHeaderIncludesNumericNonDefaultPort) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    string request_head;
    thread server_thread([&server, &request_head] {
        tcp_socket sock = server.accept();
        request_head = read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        sock.close();
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url() + "host");
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(request_head.find("Host: 127.0.0.1:" + to_string(server.port().value()) + "\r\n"), string::npos);
}

TEST_F(HttpClientStreamIoTest, ProxyBasicAuthHeaderIsSentToHttpProxy) {
    loopback_http_server proxy;
    ASSERT_NE(0u, proxy.port().value());
    string request_head;
    thread proxy_thread([&proxy, &request_head] {
        tcp_socket sock = proxy.accept();
        request_head = read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        sock.close();
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port(), "user", "pass");
    http_client_request req;
    req.method = http_method::GET();
    req.host = "origin.example";
    req.port = ports(80);
    req.scheme = "http";
    req.path = "/resource";
    const auto response = client.request(req);
    proxy_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(request_head.find("GET http://origin.example/resource HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(request_head.find("Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"), string::npos);
}

TEST_F(HttpClientStreamIoTest, ProxyBasicAuthHeaderIsSentOnConnectTunnel) {
    loopback_http_server proxy;
    ASSERT_NE(0u, proxy.port().value());
    string request_head;
    thread proxy_thread([&proxy, &request_head] {
        tcp_socket sock = proxy.accept();
        request_head = read_request_head(sock);
        raw_send(sock, "HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm=\"test\"\r\n"
                       "Content-Length: 0\r\n\r\n");
        sock.close();
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port(), "user", "pass");
    static_cast<void>(client.get("https://origin.example/secure"));
    proxy_thread.join();
    EXPECT_NE(request_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(request_head.find("Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"), string::npos);
}

TEST_F(HttpClientStreamIoTest, SkipsInformationalResponses) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    thread server_thread([&server] {
        tcp_socket sock = server.accept();
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 103 Early Hints\r\nLink: </a>; rel=preload\r\n\r\n");
        raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        sock.close();
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&body](const string_view data) {
        body.append(data.data(), data.size());
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/hints"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(body, "ok");
}

TEST_F(HttpClientStreamIoTest, RejectsChunkWithoutCrlfAfterData) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    thread server_thread([&server] {
        tcp_socket sock = server.accept();
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhelloXX0\r\n\r\n");
        sock.close();
    });
    http_client client(ctx_);
    http_stream_observer observer;
    string body;
    observer.on_data = [&body](const string_view data) {
        body.append(data.data(), data.size());
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/bad-chunk"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_TRUE(body.empty());
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, RawChunkedTransferEncodingIsCaseInsensitive) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    thread server_thread([&server] {
        tcp_socket sock = server.accept();
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n");
        sock.close();
    });
    http_client client(ctx_);
    http_client_request req = make_get_request(server, "/raw-chunked");
    const auto raw = client.request_raw(req);
    server_thread.join();
    EXPECT_TRUE(raw.data.contains("ok"));
    EXPECT_TRUE(raw.data.ends_with("0\r\n\r\n"));
}

TEST_F(HttpClientStreamIoTest, RawReturnsFinalResponseAfterEarlyHints) {
    loopback_http_server server;
    thread server_thread([&] {
        auto socket = server.accept();
        read_request_head(socket);
        raw_send(socket, "HTTP/1.1 103 Early Hints\r\n\r\nHTTP/1.1 204 No Content\r\n\r\n");
    });
    http_client client(ctx_);
    auto response = client.request_raw(make_get_request(server, "/raw"));
    server_thread.join();
    EXPECT_EQ("HTTP/1.1 204 No Content\r\n\r\n", response.data);
}

TEST_F(HttpClientStreamIoTest, PreservesResponseHeadWhenFixedLengthBodyIsTruncated) {
    loopback_http_server server;
    thread server_thread([&] {
        auto socket = server.accept();
        read_request_head(socket);
        raw_send(socket, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nok");
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](string_view data) {
        body.append(data);
        return true;
    };
    auto response = client.request_stream(make_get_request(server, "/truncated"), observer);
    server_thread.join();
    EXPECT_EQ(http_status::ok, response.status);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_EQ("ok", body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, ReportsIdleTimeoutInsteadOfCloseDelimitedSuccess) {
    loopback_http_server server;
    thread server_thread([&] {
        auto socket = server.accept();
        read_request_head(socket);
        raw_send(socket, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nok");
        this_thread::sleep_for_ms(400);
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(80);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](string_view) { return true; };
    auto response = client.request_stream(make_get_request(server, "/idle"), observer);
    server_thread.join();
    EXPECT_EQ(http_status::ok, response.status);
    EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, ResponseReadersAgreeOnConflictingFraming) {
    loopback_http_server server;
    thread server_thread([&] {
        for (int i = 0; i < 3; ++i) {
            auto socket = server.accept();
            read_request_head(socket);
            raw_send(socket, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n0\r\n\r\n");
        }
    });
    http_client client(ctx_);
    const auto request = make_get_request(server, "/framing");
    const auto buffered = client.request_fast(request);
    const auto raw = client.request_raw(request);
    bool notified = false;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response&) { notified = true; };
    observer.on_data = [](string_view) { return true; };
    const auto streamed = client.request_stream(request, observer);
    server_thread.join();
    EXPECT_FALSE(buffered.is_success());
    EXPECT_TRUE(raw.data.empty());
    EXPECT_EQ(http_stream_completion::failed, streamed.stream_completion);
    EXPECT_FALSE(notified);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StructuredRequestPathsRejectInvalidHttpVersion) {
    loopback_http_server server;
    http_client client(ctx_);
    auto request = make_get_request(server, "/");
    request.version = "HTTP/7";
    EXPECT_THROW(client.request(request), http_exception);
    EXPECT_THROW(client.request_fast(request), http_exception);
    EXPECT_THROW(ignore = client.request_raw(request), http_exception);
}

TEST_F(HttpClientStreamIoTest, PersistentCredentialsDoNotFollowCrossOriginRedirect) {
    loopback_http_server server;
    loopback_http_server other;
    other.close();
    thread server_thread([&] {
        auto socket = server.accept();
        read_request_head(socket);
        const string response = "HTTP/1.1 302 Found\r\nLocation: " + other.base_url() +
                                "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        raw_send(socket, response.view());
    });
    http_client::config config;
    config.connect_timeout = milliseconds(100);
    http_client client(ctx_, config);
    client.set_default_header("Authorization", "Bearer test");
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(302u, static_cast<uint16_t>(response.status));
    EXPECT_EQ(0, response.redirect_count);
}

TEST_F(HttpClientStreamIoTest, StreamFollowsRedirect) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());
    thread server_thread([&server] {
        tcp_socket sock = server.accept();
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /final\r\nContent-Length: 0\r\n\r\n");
        read_request_head(sock);
        raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
        sock.close();
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&body](const string_view data) {
        body.append(data.data(), data.size());
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/start"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(body, "ok");
}

TEST_F(HttpClientStreamIoTest, ChunkedStreamDeliversBodyIncrementally) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\n\r\n");
            raw_send(sock, "5\r\nalpha\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "4\r\nbeta\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    vector<string> chunks;
    string assembled;
    string content_type;
    size_t header_calls = 0;

    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        ++header_calls;
        content_type = response.content_type();
    };
    observer.on_data = [&](const string_view data) {
        chunks.emplace_back(data);
        assembled += data;
        return true;
    };

    const http_client_response response = client.request_stream(make_get_request(server, "/events"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(1u, header_calls);
    EXPECT_EQ("text/event-stream", content_type);
    EXPECT_EQ("alphabeta", assembled);
#ifdef NEFORCE_PLATFORM_FREEBSD
    // TCP may coalesce the two small writes before the loopback reader runs.
    EXPECT_GE(chunks.size(), 1u);
#else
    EXPECT_GE(chunks.size(), 2u);
#endif
    EXPECT_TRUE(response.body.empty());
}

TEST_F(HttpClientStreamIoTest, ContentLengthStreamStopsAtDeclaredLength) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\n");
            raw_send(sock, "abc");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "defghi");
            this_thread::sleep_for_ms(30);
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    string assembled;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        assembled += data;
        return true;
    };

    const http_client_response response = client.request_stream(make_get_request(server, "/data"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("abcdefghi", assembled);
}

TEST_F(HttpClientStreamIoTest, UnframedStreamEndsWhenPeerCloses) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n");
            raw_send(sock, "xyz");
            this_thread::sleep_for_ms(30);
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    string assembled;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        assembled += data;
        return true;
    };

    const http_client_response response = client.request_stream(make_get_request(server, "/text"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("xyz", assembled);
}

TEST_F(HttpClientStreamIoTest, ChunkBoundariesSplitAcrossReadsAreReassembled) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    // Writing one byte at a time forces the decoder to resume mid-size-line and mid-payload.
    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
            const string_view wire = "b\r\nhello world\r\n3\r\nabc\r\n0\r\n\r\n";
            for (const char c: wire) {
                raw_send(sock, string_view(&c, 1));
            }
            this_thread::sleep_for_ms(30);
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    string assembled;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        assembled += data;
        return true;
    };

    const http_client_response response = client.request_stream(make_get_request(server, "/slow"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("hello worldabc", assembled);
}

TEST_F(HttpClientStreamIoTest, AbortFromAnotherThreadUnblocksTheStream) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
            raw_send(sock, "5\r\nalpha\r\n");
            this_thread::sleep_for_ms(800);
            raw_send(sock, "0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    string assembled;
    atomic<bool> got_data{false};
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        assembled += data;
        got_data.store(true, memory_order_release);
        return true;
    };

    http_stream_handle handle;
    thread aborter([&handle, &got_data] {
        for (int attempt = 0; attempt < 500 && !got_data.load(memory_order_acquire); ++attempt) {
            this_thread::sleep_for_ms(1);
        }
        handle.abort();
    });

    const auto begin = steady_clock::now();
    const http_client_response response = client.request_stream(make_get_request(server, "/slow"), observer, &handle);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - begin);

    aborter.join();
    server_thread.join();

    EXPECT_TRUE(handle.is_aborted());
    EXPECT_LT(elapsed.count(), 600);
    EXPECT_EQ("alpha", assembled);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_FALSE(response.body.empty() && assembled.empty());
}

TEST_F(HttpClientStreamIoTest, ReturningFalseFromCallbackStopsTheStream) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&server] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
            raw_send(sock, "5\r\nalpha\r\n");
            this_thread::sleep_for_ms(50);
            raw_send(sock, "4\r\nbeta\r\n");
            this_thread::sleep_for_ms(50);
            raw_send(sock, "0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    size_t calls = 0;
    string assembled;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        ++calls;
        assembled += data;
        return false;
    };

    http_stream_handle handle;
    const auto begin = steady_clock::now();
    client.request_stream(make_get_request(server, "/stop"), observer, &handle);
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - begin);

    server_thread.join();

    EXPECT_EQ(1u, calls);
#ifdef NEFORCE_PLATFORM_FREEBSD
    // Nagle/delayed-ACK can coalesce the two writes before the first read returns.
    EXPECT_TRUE(assembled == "alpha" || assembled == "alphabeta");
#else
    EXPECT_EQ("alpha", assembled);
#endif
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_LT(elapsed.count(), 600);
}

TEST_F(HttpClientStreamIoTest, StreamWithoutDataCallbackThrows) {
    http_client client(ctx_);
    http_stream_observer observer;

    http_client_request req;
    req.host = "127.0.0.1";
    req.port = ports(1u);
    req.scheme = "http";
    req.path = "/";

    EXPECT_THROW(client.request_stream(req, observer), value_exception);
}

TEST_F(HttpClientRetryIoTest, RetryableStatusIsRetriedWhenPolicyAllows) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock,
                             "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client::config cfg;
    cfg.retry.max_attempts = 3;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    http_client client(ctx_, cfg);

    const http_client_response response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientRetryIoTest, RetryDisabledByDefaultReturnsTheFailure) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    const http_client_response response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, StatusRetryDoesNotReplayPost) {
    loopback_http_server server;
    thread server_thread([&] {
        auto socket = server.accept();
        read_request_head(socket);
        raw_send(socket, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        server.close();
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(100);
    http_client client(ctx_, cfg);
    auto request = make_get_request(server, "/write");
    request.method = http_method::POST();
    const auto response = client.request(request);
    server_thread.join();
    EXPECT_EQ(http_status::service_unavailable, response.status);
}

TEST_F(HttpClientRetryIoTest, RetryAfterHeaderIsHonoured) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 429 Too Many Requests\r\nRetry-After: 0\r\nContent-Length: 0\r\n"
                                   "Connection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello");
                }
                sock.close();
            }
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    http_client client(ctx_, cfg);

    const http_client_response response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("hello", response.body);
}

TEST_F(HttpClientRetryIoTest, ClientErrorStatusIsNotRetried) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client::config cfg;
    cfg.retry.max_attempts = 3;
    cfg.retry.initial_backoff = milliseconds(10);
    http_client client(ctx_, cfg);

    const http_client_response response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::bad_request), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, KeepAliveReusesTheConnectionForConsecutiveRequests) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t requests_on_one_connection = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 2; ++i) {
                const string request = read_request_head(sock);
                if (request.empty()) {
                    break;
                }
                ++requests_on_one_connection;
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            }
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    const http_client_response first = client.get(server.base_url());
    const http_client_response second = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ("ok", first.body);
    EXPECT_EQ("ok", second.body);
    EXPECT_EQ(2u, requests_on_one_connection);
}

TEST_F(HttpClientRetryIoTest, NoContentResponseKeepsConnectionUsable) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t requests_on_one_connection = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 2; ++i) {
                const string request = read_request_head(sock);
                if (request.empty()) {
                    break;
                }
                ++requests_on_one_connection;
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 204 No Content\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nfinal");
                }
            }
            sock.close();
        } catch (const exception&) {
            // Failures after the client aborts or disconnects early are expected here.
        }
    });

    http_client client(ctx_);
    const http_client_response first = client.get(server.base_url());
    const http_client_response second = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::no_content), static_cast<uint16_t>(first.status));
    EXPECT_TRUE(first.body.empty());
    EXPECT_EQ("final", second.body);
    EXPECT_EQ(2u, requests_on_one_connection);
}
