#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <helper/valgrind.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_request_head;

namespace {
    void reset_close_socket(tcp_socket& socket) {
        struct linger option{1, 0};
#ifdef NEFORCE_PLATFORM_WINDOWS
        static_cast<void>(::setsockopt(static_cast<SOCKET>(socket.native_handle()), SOL_SOCKET, SO_LINGER,
                                       reinterpret_cast<const char*>(&option), sizeof(option)));
#else
        static_cast<void>(::setsockopt(static_cast<int>(socket.native_handle()), SOL_SOCKET, SO_LINGER,
                                       reinterpret_cast<const char*>(&option), sizeof(option)));
#endif
        socket.close();
    }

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

        NEFORCE_NODISCARD optional<tcp_socket> accept_nonblock() { return acceptor_.accept_nonblock(); }

        void set_nonblocking(const bool enable) { acceptor_.set_nonblocking(enable); }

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

    string read_full_request(tcp_socket& sock) {
        string request = read_request_head(sock);
        const size_t head_end = request.find("\r\n\r\n");
        if (head_end == string::npos) {
            return request;
        }
        size_t content_length = 0;
        const size_t length_pos = request.find("Content-Length: ");
        if (length_pos != string::npos) {
            for (size_t i = length_pos + 16; i < request.size(); ++i) {
                const char chr = request[i];
                if (chr < '0' || chr > '9') {
                    break;
                }
                content_length = content_length * 10 + static_cast<size_t>(chr - '0');
            }
        }
        while (request.size() < head_end + 4 + content_length) {
            char buffer[512];
            const ssize_t received = sock.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            request.append(buffer, static_cast<size_t>(received));
        }
        return request;
    }

    http_client_response get_with_raw_response(reactor& ctx, const string& raw_response,
                                               string* request_head = nullptr) {
        loopback_http_server server;
        thread server_thread([&server, &raw_response, request_head] {
            try {
                tcp_socket sock = server.accept();
                const string request = read_request_head(sock);
                if (request_head != nullptr) {
                    *request_head = request;
                }
                raw_send(sock, raw_response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx);
        auto response = client.get(server.base_url());
        server_thread.join();
        return response;
    }

    void raw_exchange(reactor& ctx, const string& raw_response, const http_client::config& cfg, string& data,
                      bool& keep_alive) {
        loopback_http_server server;
        thread server_thread([&server, &raw_response] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, raw_response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx, cfg);
        const auto raw = client.request_raw(make_get_request(server, "/raw"));
        server_thread.join();
        data = raw.data;
        keep_alive = raw.keep_alive;
    }

    bool init_tls_server(ssl_socket& secure, const path& certificate, const path& key) {
        ssl_context server_context(ssl_method::tls_server);
        if (!server_context.load_certificate(certificate, key)) {
            return false;
        }
        secure.init_server_ssl(server_context, milliseconds(3000));
        return true;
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

TEST_F(HttpClientRetryIoTest, RetriesIdempotentRequestWhenIdleKeepAliveWasClosedByPeer) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    thread server_thread([&] {
        try {
            {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
                sock.close();
            }
            {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nfresh");
                sock.close();
            }
        } catch (const exception&) {
        }
    });

    http_client client(ctx_);
    const http_client_response first = client.get(server.base_url());
    const http_client_response second = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ("ok", first.body);
    EXPECT_EQ("fresh", second.body);
}

TEST_F(HttpClientStreamIoTest, RejectsConcurrentRequestWhileAnotherIsInFlight) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    atomic<bool> request_seen{false};
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            request_seen.store(true);
            this_thread::sleep_for_ms(250);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });

    auto client = make_shared<http_client>(ctx_);
    http_client_response first;
    exception_ptr worker_error;
    thread worker([&] {
        try {
            first = client->get(server.base_url());
        } catch (...) {
            worker_error = current_exception();
        }
    });
    for (int i = 0; i < 1000 && !request_seen.load(); ++i) {
        this_thread::sleep_for_ms(1);
    }
    EXPECT_THROW((client->get(server.base_url())), value_exception);
    worker.join();
    server_thread.join();

    EXPECT_EQ(worker_error, nullptr);
    EXPECT_EQ("ok", first.body);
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

TEST_F(HttpClientConfigUnit, PreferenceSetterAndGetterRoundTrip) {
    http_client client(ctx_);
    EXPECT_EQ(http_client::protocol_preference::http1_1, client.preference());
    client.set_preference(http_client::protocol_preference::http3);
    EXPECT_EQ(http_client::protocol_preference::http3, client.preference());
    EXPECT_EQ(http_client::protocol_preference::http3, client.get_config().preferred);
}

TEST_F(HttpClientConfigUnit, SslContextConstructorsExposeCustomClient) {
    http_client from_context(ctx_, ssl_context(ssl_method::tls_client));
    EXPECT_TRUE(from_context.get_client().has_ssl_context());

    http_client::config cfg;
    cfg.connect_timeout = milliseconds(77);
    http_client from_context_and_config(ctx_, ssl_context(ssl_method::tls_client), cfg);
    EXPECT_TRUE(from_context_and_config.get_client().has_ssl_context());
    EXPECT_EQ(milliseconds(77), from_context_and_config.get_config().connect_timeout);
}

TEST_F(HttpClientConfigUnit, SetConfigClosesConnectionAndUpdatesTimeouts) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            this_thread::sleep_for_ms(200);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    EXPECT_TRUE(client.is_connected());

    http_client::config cfg;
    cfg.connect_timeout = milliseconds(432);
    cfg.send_timeout = milliseconds(543);
    cfg.receive_timeout = milliseconds(654);
    client.set_config(cfg);
    EXPECT_FALSE(client.is_connected());
    EXPECT_EQ(milliseconds(432), client.get_client().connect_timeout());
    EXPECT_EQ(milliseconds(543), client.get_client().send_timeout());
    EXPECT_EQ(milliseconds(654), client.get_client().recv_timeout());

    server_thread.join();
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientConfigUnit, DefaultHeadersCanBeOverriddenAndRemoved) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 3; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_default_header("User-Agent", "custom-agent");
    client.set_default_header("X-Extra", "present");
    static_cast<void>(client.get(server.base_url()));

    auto override_request = make_get_request(server, "/override");
    override_request.headers["User-Agent"] = "request-agent";
    static_cast<void>(client.request(override_request));

    client.remove_default_header("User-Agent");
    client.remove_default_header("X-Extra");
    static_cast<void>(client.get(server.base_url()));

    server_thread.join();
    ASSERT_EQ(3u, heads.size());
    EXPECT_NE(heads[0].find("User-Agent: custom-agent\r\n"), string::npos);
    EXPECT_NE(heads[0].find("X-Extra: present\r\n"), string::npos);
    EXPECT_NE(heads[1].find("User-Agent: request-agent\r\n"), string::npos);
    EXPECT_EQ(heads[1].find("custom-agent"), string::npos);
    EXPECT_EQ(heads[2].find("User-Agent:"), string::npos);
    EXPECT_EQ(heads[2].find("X-Extra:"), string::npos);
}

TEST_F(HttpClientConfigUnit, SetProxyDisconnectsActiveConnection) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            this_thread::sleep_for_ms(100);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    EXPECT_TRUE(client.is_connected());
    client.set_proxy("127.0.0.1", ports(1u));
    EXPECT_FALSE(client.is_connected());
    server_thread.join();
    EXPECT_EQ("ok", response.body);
}

class HttpClientRequestDispatchTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpClientRequestDispatchTest, RequestHelpersSelectMethodAndTarget) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 4; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto get_response = client.get(server.base_url() + "get?x=1");
    const auto delete_response = client.del(server.base_url() + "del?x=2");
    const auto options_response = client.options(server.base_url() + "opt?x=3");
    const auto head_response = client.head(server.base_url() + "head?x=4");
    server_thread.join();

    ASSERT_EQ(4u, heads.size());
    EXPECT_NE(heads[0].find("GET /get?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[1].find("DELETE /del?x=2 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[2].find("OPTIONS /opt?x=3 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[3].find("HEAD /head?x=4 HTTP/1.1\r\n"), string::npos);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(get_response.status));
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(delete_response.status));
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(options_response.status));
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(head_response.status));
    EXPECT_TRUE(head_response.body.empty());
}

TEST_F(HttpClientRequestDispatchTest, BodyHelpersSendPayloadAndContentType) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 5; ++i) {
                heads.push_back(read_full_request(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    const flat_unordered_map<string, string> no_headers;
    flat_unordered_map<string, string> form;
    form["name"] = "hello world";
    http_client client(ctx_);
    static_cast<void>(client.post(server.base_url() + "post?x=1", "a=1", "text/plain"));
    static_cast<void>(client.post_json(server.base_url() + "json", "{\"k\":1}", no_headers));
    static_cast<void>(client.post_form(server.base_url() + "form", form, no_headers));
    static_cast<void>(client.put(server.base_url() + "put?x=2", "payload", "application/octet-stream"));
    static_cast<void>(client.patch(server.base_url() + "patch", "fix", "text/plain"));
    server_thread.join();

    ASSERT_EQ(5u, heads.size());
    EXPECT_NE(heads[0].find("POST /post?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[0].find("Content-Type: text/plain\r\n"), string::npos);
    EXPECT_NE(heads[0].find("Content-Length: 3\r\n"), string::npos);
    EXPECT_TRUE(heads[0].ends_with("\r\n\r\na=1"));
    EXPECT_NE(heads[1].find("POST /json HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[1].find("Content-Type: application/json\r\n"), string::npos);
    EXPECT_TRUE(heads[1].ends_with("\r\n\r\n{\"k\":1}"));
    EXPECT_NE(heads[2].find("POST /form HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[2].find("Content-Type: application/x-www-form-urlencoded\r\n"), string::npos);
    EXPECT_TRUE(heads[2].ends_with("\r\n\r\nname=hello+world"));
    EXPECT_NE(heads[3].find("PUT /put?x=2 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[3].find("Content-Type: application/octet-stream\r\n"), string::npos);
    EXPECT_TRUE(heads[3].ends_with("\r\n\r\npayload"));
    EXPECT_NE(heads[4].find("PATCH /patch HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[4].find("Content-Type: text/plain\r\n"), string::npos);
    EXPECT_TRUE(heads[4].ends_with("\r\n\r\nfix"));
}

TEST_F(HttpClientRequestDispatchTest, RejectsInvalidMethodTokenAndRequestTarget) {
    loopback_http_server server;
    http_client client(ctx_);

    auto method_request = make_get_request(server, "/");
    method_request.method = http_method(string("BAD METHOD"));
    EXPECT_THROW(client.request(method_request), http_exception);

    const auto relative_request = make_get_request(server, "relative");
    EXPECT_THROW(client.request(relative_request), http_exception);

    const auto space_request = make_get_request(server, "/bad path");
    EXPECT_THROW(client.request(space_request), http_exception);
}

TEST_F(HttpClientRequestDispatchTest, RejectsInvalidHostThroughProxy) {
    loopback_http_server proxy;
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    for (const auto& host: {string(""), string("bad host"), string("bad/host")}) {
        http_client_request request;
        request.host = host;
        request.port = ports(80);
        request.scheme = "http";
        request.path = "/";
        EXPECT_THROW(client.request(request), http_exception);
    }
}

TEST_F(HttpClientRequestDispatchTest, RejectsInvalidHeaders) {
    loopback_http_server server;
    {
        http_client client(ctx_);
        auto bad_name = make_get_request(server, "/");
        bad_name.headers["Bad Name"] = "value";
        EXPECT_THROW(client.request(bad_name), http_exception);

        auto bad_value = make_get_request(server, "/");
        bad_value.headers["X-Test"] = "bad\r\nvalue";
        EXPECT_THROW(client.request(bad_value), http_exception);
    }
    {
        http_client client(ctx_);
        client.set_default_header("Bad Name", "value");
        EXPECT_THROW(client.request(make_get_request(server, "/")), http_exception);
    }
    {
        http_client client(ctx_);
        client.set_default_header("X-Test", "bad\r\nvalue");
        EXPECT_THROW(client.request(make_get_request(server, "/")), http_exception);
    }
}

TEST_F(HttpClientRequestDispatchTest, SendsDefaultFormContentTypeForBodyWithoutHeader) {
    loopback_http_server server;
    string head;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            head = read_full_request(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(server, "/form");
    request.method = http_method::POST();
    request.body = "raw-body";
    static_cast<void>(client.request(request));
    server_thread.join();

    EXPECT_NE(head.find("Content-Type: application/x-www-form-urlencoded\r\n"), string::npos);
    EXPECT_NE(head.find("Content-Length: 8\r\n"), string::npos);
    EXPECT_TRUE(head.ends_with("\r\n\r\nraw-body"));
}

TEST_F(HttpClientRequestDispatchTest, SendsZeroContentLengthForEmptyBody) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 3; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(server, "/empty");
    request.method = http_method::POST();
    static_cast<void>(client.request(request));
    request.method = http_method::PUT();
    static_cast<void>(client.request(request));
    request.method = http_method::PATCH();
    static_cast<void>(client.request(request));
    server_thread.join();

    ASSERT_EQ(3u, heads.size());
    for (const auto& head: heads) {
        EXPECT_NE(head.find("Content-Length: 0\r\n"), string::npos);
        EXPECT_TRUE(head.ends_with("\r\n\r\n"));
    }
}

TEST_F(HttpClientRequestDispatchTest, KeepsConnectionAliveByConfig) {
    loopback_http_server server;
    string head;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.keep_alive = false;
    http_client client(ctx_, cfg);
    static_cast<void>(client.get(server.base_url()));
    server_thread.join();

    EXPECT_NE(head.find("Connection: close\r\n"), string::npos);
    EXPECT_EQ(head.find("Connection: keep-alive"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, FiltersReservedRequestHeaders) {
    loopback_http_server server;
    vector<string> heads;
    const vector<string> reserved = {"Host", "Cookie", "Connection", "Content-Length", "Transfer-Encoding"};
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 5; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    for (const auto& name: reserved) {
        auto request = make_get_request(server, "/reserved");
        request.headers[name] = "spoof";
        request.headers["X-Custom"] = "kept";
        static_cast<void>(client.request(request));
    }
    server_thread.join();

    ASSERT_EQ(5u, heads.size());
    const string host_header = "Host: 127.0.0.1:" + to_string(server.port().value()) + "\r\n";
    for (const auto& head: heads) {
        EXPECT_EQ(head.find("spoof"), string::npos);
        EXPECT_NE(head.find("X-Custom: kept\r\n"), string::npos);
        EXPECT_NE(head.find(host_header), string::npos);
        EXPECT_NE(head.find("Connection: keep-alive\r\n"), string::npos);
        EXPECT_EQ(head.find("Content-Length:"), string::npos);
        EXPECT_EQ(head.find("Transfer-Encoding:"), string::npos);
        EXPECT_EQ(head.find("Cookie:"), string::npos);
    }
}

TEST_F(HttpClientRequestDispatchTest, BracketsIpv6HostInProxyTarget) {
    loopback_http_server proxy;
    string head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "::1";
    request.port = ports(8080);
    request.scheme = "http";
    request.path = "/v6";
    const auto response = client.request(request);
    proxy_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(head.find("GET http://[::1]:8080/v6 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(head.find("Host: [::1]:8080\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, ProxyRequestWithoutCredentialsOmitsAuthorization) {
    loopback_http_server proxy;
    string head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80);
    request.scheme = "http";
    request.path = "/resource";
    const auto response = client.request(request);
    proxy_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(head.find("GET http://origin.example/resource HTTP/1.1\r\n"), string::npos);
    EXPECT_EQ(head.find("Proxy-Authorization:"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, ExplicitProxyAuthorizationHeaderIsPreserved) {
    loopback_http_server proxy;
    string head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port(), "user", "pass");
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80);
    request.scheme = "http";
    request.path = "/resource";
    request.headers["Proxy-Authorization"] = "Bearer custom";
    const auto response = client.request(request);
    proxy_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(head.find("Proxy-Authorization: Bearer custom\r\n"), string::npos);
    EXPECT_EQ(head.find("Basic "), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, PersistentProxyAuthorizationHeaderIsPreserved) {
    loopback_http_server proxy;
    string head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port(), "user", "pass");
    client.set_default_header("Proxy-Authorization", "Bearer persistent");
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80);
    request.scheme = "http";
    request.path = "/resource";
    const auto response = client.request(request);
    proxy_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(head.find("Proxy-Authorization: Bearer persistent\r\n"), string::npos);
    EXPECT_EQ(head.find("Basic "), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, ProxyConnectRequiresSuccessfulStatus) {
    const vector<string> responses = {
            "GARBAGE\r\n\r\n",
            "HTTP/1.1 abc Bad\r\n\r\n",
            "HTTP/1.1 101 Switching Protocols\r\n\r\n",
            "HTTP/1.1 200 OK\r\n",
    };
    for (const auto& raw_response: responses) {
        loopback_http_server proxy;
        string connect_head;
        thread proxy_thread([&] {
            try {
                tcp_socket sock = proxy.accept();
                connect_head = read_request_head(sock);
                raw_send(sock, raw_response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client::config cfg;
        cfg.connect_timeout = milliseconds(500);
        cfg.receive_timeout = milliseconds(500);
        cfg.verify_ssl = false;
        http_client client(ctx_, cfg);
        client.set_proxy("127.0.0.1", proxy.port());
        const auto response = client.get("https://origin.example/secure");
        proxy_thread.join();

        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Connection failed", response.status_message);
        EXPECT_NE(connect_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
        EXPECT_EQ(connect_head.find("Proxy-Authorization:"), string::npos);
    }
}

TEST_F(HttpClientRequestDispatchTest, ProxyConnectTunnelIsReusedForSameOrigin) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server proxy;
    string connect_head;
    vector<string> heads;
    thread proxy_thread([&] {
        try {
            tcp_socket plain = proxy.accept();
            connect_head = read_request_head(plain);
            raw_send(plain, "HTTP/1.1 200 Connection Established\r\n\r\n");
            ssl_socket secure(move(plain));
            ssl_context server_context(ssl_method::tls_server);
            if (!server_context.load_certificate(certificate, key)) {
                return;
            }
            secure.init_server_ssl(server_context, milliseconds(3000));
            for (int i = 0; i < 2; ++i) {
                heads.push_back(read_request_head(secure));
                raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port(), "user", "pass");
    const auto first = client.get("https://origin.example/first");
    const auto second = client.get("https://origin.example/second");
    proxy_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(first.status));
    EXPECT_EQ("ok", first.body);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(second.status));
    EXPECT_EQ("ok", second.body);
    ASSERT_EQ(2u, heads.size());
    EXPECT_NE(connect_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(connect_head.find("Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"), string::npos);
    EXPECT_TRUE(heads[0].starts_with("GET /first HTTP/1.1\r\n"));
    EXPECT_TRUE(heads[1].starts_with("GET /second HTTP/1.1\r\n"));
    EXPECT_NE(heads[0].find("Host: origin.example\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, DirectHttpsRequestReusesVerifiedConnection) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket plain = server.accept();
            ssl_socket secure(move(plain));
            ssl_context server_context(ssl_method::tls_server);
            if (!server_context.load_certificate(certificate, key)) {
                return;
            }
            secure.init_server_ssl(server_context, milliseconds(3000));
            for (int i = 0; i < 2; ++i) {
                string request = read_request_head(secure);
                if (request.empty()) {
                    break;
                }
                heads.push_back(move(request));
                raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    const string base = "https://127.0.0.1:" + to_string(server.port().value()) + "/";
    const auto first = client.get(base + "first");
    const auto second = client.get(base + "second");
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(first.status));
    EXPECT_EQ("ok", first.body);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(second.status));
    EXPECT_EQ("ok", second.body);
    ASSERT_EQ(2u, heads.size());
    EXPECT_TRUE(heads[0].starts_with("GET /first HTTP/1.1\r\n"));
    EXPECT_TRUE(heads[1].starts_with("GET /second HTTP/1.1\r\n"));
}

class HttpClientRedirectCookieTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpClientRedirectCookieTest, SameOriginRedirectFollowsQueryAndStripsFragment) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /final?x=1#frag\r\nContent-Length: 0\r\n\r\n");
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url() + "start");
    server_thread.join();

    ASSERT_EQ(2u, heads.size());
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_EQ(1, response.redirect_count);
    EXPECT_TRUE(heads[1].starts_with("GET /final?x=1 HTTP/1.1\r\n"));
    EXPECT_TRUE(response.effective_url.ends_with("/final?x=1"));
}

TEST_F(HttpClientRedirectCookieTest, RedirectFollowingCanBeDisabled) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /next\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.follow_redirects = false;
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url() + "start");
    server_thread.join();

    ASSERT_EQ(1u, heads.size());
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(0, response.redirect_count);
}

TEST_F(HttpClientRedirectCookieTest, RedirectsStopAtMaxRedirects) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /one\r\nContent-Length: 0\r\n\r\n");
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /two\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_redirects = 1;
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url() + "start");
    server_thread.join();

    ASSERT_EQ(2u, heads.size());
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(1, response.redirect_count);
    EXPECT_TRUE(heads[1].starts_with("GET /one HTTP/1.1\r\n"));
}

TEST_F(HttpClientRedirectCookieTest, RedirectWithoutLocationIsNotFollowed) {
    const vector<string> responses = {
            "HTTP/1.1 302 Found\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 302 Found\r\nLocation: #frag\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 302 Found\r\nLocation: http://[\r\nContent-Length: 0\r\n\r\n",
    };
    for (const auto& raw_response: responses) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
        EXPECT_EQ(0, response.redirect_count);
    }
}

TEST_F(HttpClientRedirectCookieTest, PostRedirectsBecomeGetFor301And302And303) {
    const uint16_t codes[] = {301u, 302u, 303u};
    for (const uint16_t code: codes) {
        loopback_http_server server;
        string first_request;
        string second_request;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                first_request = read_full_request(sock);
                const string response = "HTTP/1.1 " + to_string(static_cast<int>(code)) +
                                        " Redirect\r\nLocation: /next\r\nContent-Length: 0\r\n\r\n";
                raw_send(sock, response.view());
                second_request = read_full_request(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        auto request = make_get_request(server, "/submit");
        request.method = http_method::POST();
        request.body = "data=1";
        const auto response = client.request(request);
        server_thread.join();

        EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
        EXPECT_TRUE(first_request.starts_with("POST /submit HTTP/1.1\r\n"));
        EXPECT_TRUE(first_request.ends_with("\r\n\r\ndata=1"));
        EXPECT_TRUE(second_request.starts_with("GET /next HTTP/1.1\r\n"));
        EXPECT_EQ(second_request.find("data=1"), string::npos);
        EXPECT_EQ(second_request.find("Content-Length:"), string::npos);
    }
}

TEST_F(HttpClientRedirectCookieTest, SeeOtherPreservesHeadMethod) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 303 See Other\r\nLocation: /next\r\nContent-Length: 0\r\n\r\n");
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(server, "/submit");
    request.method = http_method::HEAD();
    const auto response = client.request(request);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    ASSERT_EQ(2u, heads.size());
    EXPECT_TRUE(heads[0].starts_with("HEAD /submit HTTP/1.1\r\n"));
    EXPECT_TRUE(heads[1].starts_with("HEAD /next HTTP/1.1\r\n"));
}

TEST_F(HttpClientRedirectCookieTest, TemporaryRedirectPreservesMethodAndBody) {
    loopback_http_server server;
    string second_request;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(read_full_request(sock));
            raw_send(sock, "HTTP/1.1 307 Temporary Redirect\r\nLocation: /next\r\nContent-Length: 0\r\n\r\n");
            second_request = read_full_request(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(server, "/submit");
    request.method = http_method::POST();
    request.body = "data=1";
    const auto response = client.request(request);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_TRUE(second_request.starts_with("POST /next HTTP/1.1\r\n"));
    EXPECT_NE(second_request.find("Content-Length: 6\r\n"), string::npos);
    EXPECT_TRUE(second_request.ends_with("\r\n\r\ndata=1"));
}

TEST_F(HttpClientRedirectCookieTest, CrossOriginRedirectStripsCredentials) {
    loopback_http_server origin;
    loopback_http_server target;
    string origin_head;
    string target_head;
    thread origin_thread([&] {
        try {
            tcp_socket sock = origin.accept();
            origin_head = read_request_head(sock);
            const string response =
                    "HTTP/1.1 302 Found\r\nLocation: " + target.base_url() + "next\r\nContent-Length: 0\r\n\r\n";
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    thread target_thread([&] {
        try {
            tcp_socket sock = target.accept();
            target_head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nfinal");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(origin, "/start");
    request.headers["Authorization"] = "Bearer secret";
    request.headers["Proxy-Authorization"] = "Basic prox";
    request.headers["Cookie"] = "sid=1";
    const auto response = client.request(request);
    origin_thread.join();
    target_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("final", response.body);
    EXPECT_EQ(1, response.redirect_count);
    EXPECT_NE(origin_head.find("Authorization: Bearer secret\r\n"), string::npos);
    EXPECT_NE(origin_head.find("Proxy-Authorization: Basic prox\r\n"), string::npos);
    EXPECT_EQ(target_head.find("\r\nAuthorization:"), string::npos);
    EXPECT_EQ(target_head.find("\r\nProxy-Authorization:"), string::npos);
    EXPECT_EQ(target_head.find("\r\nCookie:"), string::npos);
}

TEST_F(HttpClientRedirectCookieTest, CustomSslContextDisablesCrossOriginRedirect) {
    loopback_http_server origin;
    loopback_http_server target;
    thread origin_thread([&] {
        try {
            tcp_socket sock = origin.accept();
            read_request_head(sock);
            const string response =
                    "HTTP/1.1 302 Found\r\nLocation: " + target.base_url() + "next\r\nContent-Length: 0\r\n\r\n";
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_, ssl_context(ssl_method::tls_client));
    const auto response = client.get(origin.base_url() + "start");
    origin_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(0, response.redirect_count);
}

TEST_F(HttpClientRedirectCookieTest, ResponseCookieIsStoredReplayedAndExpired) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nSet-Cookie: sid=one\r\nContent-Length: 0\r\n\r\n");
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nSet-Cookie: sid=zero; Max-Age=0\r\nContent-Length: 0\r\n\r\n");
            heads.push_back(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    static_cast<void>(client.get(server.base_url() + "dir/page"));
    const auto stored = client.get_cookies();
    ASSERT_EQ(1u, stored.size());
    EXPECT_EQ("one", stored.begin()->second.value);
    EXPECT_EQ("/dir", stored.begin()->second.path);

    static_cast<void>(client.get(server.base_url() + "dir/check"));
    EXPECT_TRUE(client.get_cookies().empty());
    static_cast<void>(client.get(server.base_url() + "other"));
    server_thread.join();

    ASSERT_EQ(3u, heads.size());
    EXPECT_NE(heads[1].find("Cookie: sid=one\r\n"), string::npos);
    EXPECT_EQ(heads[2].find("Cookie:"), string::npos);
}

TEST_F(HttpClientRedirectCookieTest, CookieJarFiltersByDomainPathSecureAndExpiry) {
    loopback_http_server proxy;
    vector<string> heads;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            for (int i = 0; i < 5; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto api = http_cookie::parse("api=1; Path=/api", "example.com", "/");
    client.set_cookie(api, "example.com");
    const auto other = http_cookie::parse("other=5; Path=/api", "example.com", "/");
    client.set_cookie(other, "example.com");
    const auto root = http_cookie::parse("root=6; Path=/", "example.com", "/");
    client.set_cookie(root, "example.com");
    const auto domain = http_cookie::parse("dom=2; Domain=.example.com; Path=/", "example.com", "/");
    client.set_cookie(domain, ".example.com");
    const auto secure = http_cookie::parse("sec=3; Path=/; Secure", "example.com", "/");
    client.set_cookie(secure, "example.com");
    auto expired = http_cookie::parse("old=4; Path=/", "example.com", "/");
    expired.set_expires_from_now(seconds(0));
    client.set_cookie(expired, "example.com");

    const auto send = [&](const string& host, const string& path) {
        http_client_request request;
        request.host = host;
        request.port = ports(80);
        request.scheme = "http";
        request.path = path;
        static_cast<void>(client.request(request));
    };
    send("example.com", "/api/item");
    send("example.com", "/apix");
    send("example.com", "/api");
    send("sub.example.com", "/dir");
    send("badexample.com", "/dir");
    proxy_thread.join();

    ASSERT_EQ(5u, heads.size());
    EXPECT_NE(heads[0].find("Cookie: "), string::npos);
    EXPECT_NE(heads[0].find("api=1"), string::npos);
    EXPECT_NE(heads[0].find("other=5"), string::npos);
    EXPECT_NE(heads[0].find("root=6"), string::npos);
    EXPECT_NE(heads[0].find("; "), string::npos);
    EXPECT_EQ(heads[0].find("sec=3"), string::npos);
    EXPECT_EQ(heads[0].find("old=4"), string::npos);
    EXPECT_EQ(heads[0].find("dom=2"), string::npos);
    EXPECT_NE(heads[1].find("root=6"), string::npos);
    EXPECT_EQ(heads[1].find("api=1"), string::npos);
    EXPECT_EQ(heads[1].find("other=5"), string::npos);
    EXPECT_NE(heads[2].find("api=1"), string::npos);
    EXPECT_NE(heads[2].find("other=5"), string::npos);
    EXPECT_NE(heads[2].find("root=6"), string::npos);
    EXPECT_NE(heads[3].find("dom=2"), string::npos);
    EXPECT_EQ(heads[3].find("api=1"), string::npos);
    EXPECT_EQ(heads[3].find("root=6"), string::npos);
    EXPECT_EQ(heads[3].find("sec=3"), string::npos);
    EXPECT_EQ(heads[4].find("Cookie:"), string::npos);
}

class HttpClientResponseParsingTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(HttpClientResponseParsingTest, RejectsMalformedStatusAndHeaders) {
    vector<string> malformed = {
            "HTTP/1.1 200 OK\r\n",
            "HTTP/1.1\r\nContent-Length: 0\r\n\r\n",
            "NOTHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 2x0 Bad\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nBadHeader\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nBad Name: value\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n",
            "HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: \r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 12x\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nok",
            "HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999999999\r\n\r\n",
    };
    string control_value = "HTTP/1.1 200 OK\r\nX-Test: a";
    control_value.push_back(char(1));
    control_value += "b\r\nContent-Length: 0\r\n\r\n";
    malformed.push_back(control_value);

    for (const auto& raw_response: malformed) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
}

TEST_F(HttpClientResponseParsingTest, AcceptsEqualDuplicateContentLength) {
    const auto response =
            get_with_raw_response(ctx_, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nok");
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientResponseParsingTest, RequestSkipsInformationalResponses) {
    const auto response = get_with_raw_response(
            ctx_, "HTTP/1.1 103 Early Hints\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientResponseParsingTest, ChunkedResponsesDecodeExtensionsAndTrailers) {
    const auto extension = get_with_raw_response(
            ctx_, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;ext=1\r\nhello\r\n0\r\n\r\n");
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(extension.status));
    EXPECT_EQ("hello", extension.body);

    const auto trailers =
            get_with_raw_response(ctx_, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n"
                                        "X-Trailer: yes\r\nX-Second: two\r\n\r\n");
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(trailers.status));
    EXPECT_EQ("ok", trailers.body);
    ASSERT_TRUE(trailers.trailers.contains("x-trailer"));
    EXPECT_EQ("yes", trailers.trailers.at("x-trailer").front());
    ASSERT_TRUE(trailers.trailers.contains("x-second"));
    EXPECT_EQ("two", trailers.trailers.at("x-second").front());
}

TEST_F(HttpClientResponseParsingTest, MalformedChunkedResponsesFail) {
    vector<string> malformed = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\nhello\r\n0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFFFF\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhelloXX0\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nContent-Length: 5\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nBadTrailer\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\nEXTRA",
    };
    string control_value = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nX-Trailer: a";
    control_value.push_back(char(1));
    control_value += "b\r\n\r\n";
    malformed.push_back(control_value);

    for (const auto& raw_response: malformed) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
}

TEST_F(HttpClientResponseParsingTest, ChunkedBodyLargerThanCompactionThresholdDecodes) {
    const string chunk = string(1024, 'a');
    string raw_response = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    for (int i = 0; i < 20; ++i) {
        raw_response += "400\r\n";
        raw_response += chunk;
        raw_response += "\r\n";
    }
    raw_response += "0\r\n\r\n";
    const auto response = get_with_raw_response(ctx_, raw_response);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(chunk.repeat(20), response.body);
}

TEST_F(HttpClientResponseParsingTest, NotModifiedResponseHasNoBody) {
    const auto response = get_with_raw_response(ctx_, "HTTP/1.1 304 Not Modified\r\nContent-Length: 0\r\n\r\n");
    EXPECT_EQ(static_cast<uint16_t>(http_status::not_modified), static_cast<uint16_t>(response.status));
    EXPECT_TRUE(response.body.empty());
}

TEST_F(HttpClientResponseParsingTest, SwitchingProtocolsResponseClosesConnection) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 101 Switching Protocols\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::switching_protocols), static_cast<uint16_t>(response.status));
    EXPECT_TRUE(response.body.empty());
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, UnframedBodyReadsUntilClose) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\nbody");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("body", response.body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, Http10KeepAliveResponseAllowsReuse) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 2; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.0 200 OK\r\nConnection: keep-alive\r\nContent-Length: 2\r\n\r\nok");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto first = client.get(server.base_url());
    const auto second = client.get(server.base_url());
    server_thread.join();

    ASSERT_EQ(2u, heads.size());
    EXPECT_EQ("ok", first.body);
    EXPECT_EQ("ok", second.body);
}

TEST_F(HttpClientResponseParsingTest, Http10ResponseWithoutKeepAliveDisconnects) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ("ok", response.body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, ConnectionCloseDisconnectsAfterResponse) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ("ok", response.body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, ProgressCallbackReportsBodyProgress) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n");
            this_thread::sleep_for_ms(50);
            raw_send(sock, "data");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    size_t calls = 0;
    size_t last_received = 0;
    size_t last_total = 0;
    client.set_progress_callback([&](const size_t received, const size_t total) {
        ++calls;
        last_received = received;
        last_total = total;
    });
    const auto response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ("data", response.body);
    EXPECT_GE(calls, 1u);
    EXPECT_EQ(4u, last_received);
    EXPECT_EQ(4u, last_total);
}

TEST_F(HttpClientResponseParsingTest, ResponseExceedingMaxSizeFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n");
            this_thread::sleep_for_ms(50);
            const string body = string(100, 'x');
            raw_send(sock, body.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(80u);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, RawResponseExceedingMaxSizeReturnsEmpty) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            const string response = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n" + string(100, 'x');
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(80u);
    http_client client(ctx_, cfg);
    const auto raw = client.request_raw(make_get_request(server, "/raw"));
    server_thread.join();

    EXPECT_TRUE(raw.data.empty());
    EXPECT_FALSE(raw.keep_alive);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, RawResponseUnframedReadsUntilClose) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\nraw-body");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto raw = client.request_raw(make_get_request(server, "/raw"));
    server_thread.join();

    EXPECT_TRUE(raw.data.ends_with("raw-body"));
    EXPECT_FALSE(raw.keep_alive);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, RawResponseRejectsInvalidFraming) {
    const vector<string> responses = {
            "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nokEXTRA",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZ\r\n",
            "HTTP/1.1 200 OK\r\nBadHeader\r\n\r\n",
    };
    for (const auto& raw_response: responses) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, raw_response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        const auto raw = client.request_raw(make_get_request(server, "/raw"));
        server_thread.join();
        EXPECT_TRUE(raw.data.empty());
        EXPECT_FALSE(raw.keep_alive);
    }
}

TEST_F(HttpClientResponseParsingTest, RawStringOverloadReadsHeadResponse) {
    loopback_http_server server;
    string received;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            received = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const string request = "HEAD /raw HTTP/1.1\r\nHost: 127.0.0.1:" + to_string(server.port().value()) + "\r\n\r\n";
    const auto raw = client.request_raw(string("http"), "127.0.0.1", server.port(), request.view(), true);
    server_thread.join();

    EXPECT_TRUE(received.starts_with("HEAD /raw HTTP/1.1\r\n"));
    EXPECT_EQ("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n", raw.data);
    EXPECT_TRUE(raw.keep_alive);
}

TEST_F(HttpClientResponseParsingTest, RequestFastReturnsResponse) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.request_fast(make_get_request(server, "/fast"));
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, RequestFastReceiveFailure) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "NOTHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.request_fast(make_get_request(server, "/fast"));
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientRequestDispatchTest, FailedConnectionsReportErrors) {
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(100);
    cfg.receive_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = ports(1u);
    request.scheme = "http";
    request.path = "/";

    const auto response = client.request(request);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);

    const auto fast = client.request_fast(request);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(fast.status));
    EXPECT_EQ("Connection failed", fast.status_message);

    const auto raw = client.request_raw(request);
    EXPECT_TRUE(raw.data.empty());

    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto streamed = client.request_stream(request, observer);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(streamed.status));
    EXPECT_EQ("Connection failed", streamed.status_message);
    EXPECT_EQ(http_stream_completion::failed, streamed.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamHttp3PreferenceFallsBackForPlainHttp) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http3;
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/h3-fallback"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientStreamIoTest, StreamHttp2StrictFailureReportsError) {
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http2;
    cfg.fallback_to_http1 = false;
    cfg.connect_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = ports(1u);
    request.scheme = "http";
    request.path = "/";
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(request, observer);

    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("HTTP/2 connection failed", response.status_message);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamedUploadRequiresHttpsHttp3) {
    http_client client(ctx_);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = ports(1u);
    request.scheme = "http";
    request.path = "/";
    request.stream_body = [](http_client_request::body_writer) {};
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };

    EXPECT_THROW(client.request(request), value_exception);
    EXPECT_THROW(client.request_stream(request, observer), value_exception);
}

TEST_F(HttpClientStreamIoTest, StreamExcessContentLengthMarksFailure) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nokEXTRA");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/excess"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_EQ("ok", body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, ChunkedStreamReportsTrailers) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n"
                           "X-Trailer: yes\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/trailers"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("ok", body);
    ASSERT_TRUE(response.trailers.contains("x-trailer"));
    EXPECT_EQ("yes", response.trailers.at("x-trailer").front());
}

TEST_F(HttpClientStreamIoTest, StreamResponseExceedingMaxSizeFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n");
            this_thread::sleep_for_ms(50);
            const string body = string(100, 'x');
            raw_send(sock, body.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(64u);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/too-big"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, MalformedStreamHeadFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "NOTHTTP/1.1 200 OK\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/bad-head"), observer);
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamingCallbackReentryThrows) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\ndata");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    bool request_threw = false;
    bool stream_threw = false;
    bool close_threw = false;
    http_stream_observer observer;
    observer.on_data = [&](const string_view) {
        const auto caught = [](auto&& action) {
            try {
                action();
            } catch (const value_exception&) {
                return true;
            } catch (...) {
                return false;
            }
            return false;
        };
        request_threw = caught([&] { static_cast<void>(client.request(make_get_request(server, "/nested"))); });
        stream_threw = caught([&] {
            http_stream_observer nested;
            nested.on_data = [](const string_view) { return true; };
            static_cast<void>(client.request_stream(make_get_request(server, "/nested"), nested));
        });
        close_threw = caught([&] { client.close(); });
        return false;
    };
    const auto response = client.request_stream(make_get_request(server, "/reenter"), observer);
    server_thread.join();

    EXPECT_TRUE(request_threw);
    EXPECT_TRUE(stream_threw);
    EXPECT_TRUE(close_threw);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientStreamIoTest, AsyncRequestCompletesAndPropagatesFailure) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto future = client.request_async(make_get_request(server, "/async"));
    ASSERT_EQ(1u, ctx_.run_one(5000));
    const auto response = future.get();
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);

    http_client_request bad = make_get_request(server, "/bad");
    bad.version = "HTTP/9";
    auto failed = client.request_async(bad);
    ASSERT_EQ(1u, ctx_.run_one(5000));
    EXPECT_THROW(static_cast<void>(failed.get()), http_exception);
}

TEST_F(HttpClientStreamIoTest, AsyncStreamRequestCompletesAndPropagatesFailure) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    auto future = client.request_stream_async(make_get_request(server, "/async-stream"), observer);
    ASSERT_EQ(1u, ctx_.run_one(5000));
    const auto response = future.get();
    server_thread.join();

    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", body);

    http_stream_observer missing;
    auto failed = client.request_stream_async(make_get_request(server, "/bad-stream"), missing);
    ASSERT_EQ(1u, ctx_.run_one(5000));
    EXPECT_THROW(static_cast<void>(failed.get()), value_exception);
}

TEST_F(HttpClientStreamIoTest, Http2StrictPreferenceReportsConnectionFailure) {
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http2;
    cfg.fallback_to_http1 = false;
    cfg.connect_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = ports(1u);
    request.scheme = "http";
    request.path = "/";
    const auto response = client.request(request);

    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("HTTP/2 connection failed", response.status_message);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, PlainHttpFallsBackForHttp3AndAutoSelectPreferences) {
    for (const auto preferred:
         {http_client::protocol_preference::http3, http_client::protocol_preference::auto_select}) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client::config cfg;
        cfg.preferred = preferred;
        cfg.connect_timeout = milliseconds(500);
        http_client client(ctx_, cfg);
        const auto response = client.get(server.base_url());
        server_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
        EXPECT_EQ("ok", response.body);
    }
}

TEST_F(HttpClientRetryIoTest, RetriesTransportFailure) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    sock.close();
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                    sock.close();
                }
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    cfg.receive_timeout = milliseconds(300);
    cfg.connect_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientRetryIoTest, TransportRetryCanBeDisabled) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 3;
    cfg.retry.retry_on_transport_error = false;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server.set_nonblocking(true);
    this_thread::sleep_for_ms(100);
    for (;;) {
        auto pending = server.accept_nonblock();
        if (!pending) {
            break;
        }
        ++accepts;
        pending->close();
    }
    server_thread.join();

    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
}

TEST_F(HttpClientRetryIoTest, StatusRetryCanBeDisabled) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 3;
    cfg.retry.retry_on_status_code = false;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server.set_nonblocking(true);
    this_thread::sleep_for_ms(100);
    for (;;) {
        auto pending = server.accept_nonblock();
        if (!pending) {
            break;
        }
        ++accepts;
        pending->close();
    }
    server_thread.join();

    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, ZeroMaxAttemptsRunsOnce) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 0;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server.set_nonblocking(true);
    this_thread::sleep_for_ms(100);
    for (;;) {
        auto pending = server.accept_nonblock();
        if (!pending) {
            break;
        }
        ++accepts;
        pending->close();
    }
    server_thread.join();

    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, InvalidRetryAfterUsesBackoff) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nRetry-After: not-a-number\r\n"
                                   "Content-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientRetryIoTest, RetryAfterIsCappedByMaxBackoff) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nRetry-After: 2\r\n"
                                   "Content-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(20);
    http_client client(ctx_, cfg);
    const auto started = steady_clock::now();
    const auto response = client.get(server.base_url());
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - started);
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_LT(elapsed.count(), 1000);
}

TEST_F(HttpClientRetryIoTest, BackoffIsCappedWhenMultiplying) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 4; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 4;
    cfg.retry.initial_backoff = milliseconds(1);
    cfg.retry.max_backoff = milliseconds(2);
    cfg.retry.backoff_multiplier = 2;
    cfg.retry.honor_retry_after = false;
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();

    EXPECT_EQ(4u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, StreamRetriesAfterRetryableStatus) {
    loopback_http_server server;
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
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/stream-retry"), observer);
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientConfigUnit, ConstClientAccessorAndVerifySslIdempotent) {
    http_client client(ctx_);
    const http_client& const_client = client;
    EXPECT_FALSE(const_client.get_client().has_ssl_context());
    client.set_verify_ssl(true);
    EXPECT_TRUE(client.get_config().verify_ssl);
}

TEST_F(HttpClientConfigUnit, StreamHandleAbortWithoutAttachedSocket) {
    http_stream_handle handle;
    EXPECT_FALSE(handle.is_aborted());
    handle.abort();
    EXPECT_TRUE(handle.is_aborted());
    handle.reset();
    EXPECT_FALSE(handle.is_aborted());
}

TEST_F(HttpClientStreamIoTest, ChunkSizeLineAndPayloadInSeparateReads) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
            this_thread::sleep_for_ms(70);
            raw_send(sock, "5\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "hello\r\n0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/split-chunk"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("hello", body);
}

TEST_F(HttpClientStreamIoTest, StreamSkipsInterimResponseArrivingLater) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 103 Early Hints\r\nLink: </a>; rel=preload\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    size_t header_calls = 0;
    string body;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response&) { ++header_calls; };
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/hints-later"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ(1u, header_calls);
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientStreamIoTest, StreamMalformedSecondInterimHeadFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 103 Early Hints\r\n\r\n");
            this_thread::sleep_for_ms(20);
            raw_send(sock, "BAD\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/bad-interim"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_TRUE(response.body.empty());
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamInterimResponseThenCloseFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 103 Early Hints\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/interim-close"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_TRUE(response.body.empty());
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamRedirectBodyIsSuppressed) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /final\r\nContent-Length: 13\r\n\r\nredirect-body");
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    size_t header_calls = 0;
    string body;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response&) { ++header_calls; };
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/redirect-body"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(1, response.redirect_count);
    EXPECT_EQ(1u, header_calls);
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientStreamIoTest, StreamNoBodyResponseWithTrailingBytesFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 204 No Content\r\n\r\nEXTRA");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    bool delivered = false;
    http_stream_observer observer;
    observer.on_data = [&](const string_view) {
        delivered = true;
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/no-body-extra"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::no_content), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(delivered);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamAbortsFromDataCallbackAcrossFramings) {
    const vector<string> responses = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nalpha\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc",
            "HTTP/1.1 200 OK\r\n\r\nabc",
    };
    for (const auto& raw_response: responses) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, raw_response.view());
                this_thread::sleep_for_ms(70);
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        http_stream_handle handle;
        string body;
        bool aborted_in_callback = false;
        http_stream_observer observer;
        observer.on_data = [&](const string_view data) {
            body.append(data);
            handle.abort();
            aborted_in_callback = true;
            return true;
        };
        const auto response = client.request_stream(make_get_request(server, "/abort-callback"), observer, &handle);
        server_thread.join();
        EXPECT_TRUE(handle.is_aborted());
        EXPECT_TRUE(aborted_in_callback);
        EXPECT_EQ(http_stream_completion::cancelled, response.stream_completion);
        EXPECT_FALSE(body.empty());
    }
}

TEST_F(HttpClientStreamIoTest, StreamAbortWhileWaitingAcrossFramings) {
    const vector<string> responses = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nalpha\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nabc",
            "HTTP/1.1 200 OK\r\n\r\nabc",
    };
    for (const auto& raw_response: responses) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, raw_response.view());
                this_thread::sleep_for_ms(110);
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        string body;
        atomic<bool> got_data{false};
        http_stream_observer observer;
        observer.on_data = [&](const string_view data) {
            body.append(data);
            got_data.store(true, memory_order_release);
            return true;
        };
        http_stream_handle handle;
        thread aborter([&] {
            for (int attempt = 0; attempt < 500 && !got_data.load(memory_order_acquire); ++attempt) {
                this_thread::sleep_for_ms(1);
            }
            this_thread::sleep_for_ms(10);
            handle.abort();
        });
        const auto response = client.request_stream(make_get_request(server, "/abort-waiting"), observer, &handle);
        aborter.join();
        server_thread.join();
        EXPECT_TRUE(handle.is_aborted());
        EXPECT_FALSE(body.empty());
        EXPECT_EQ(http_stream_completion::cancelled, response.stream_completion);
    }
}

TEST_F(HttpClientStreamIoTest, StreamAbortWhileWaitingForResponseHeaders) {
    loopback_http_server server;
    atomic<bool> request_seen{false};
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            request_seen.store(true, memory_order_release);
            this_thread::sleep_for_ms(140);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    http_stream_handle handle;
    thread aborter([&] {
        for (int attempt = 0; attempt < 500 && !request_seen.load(memory_order_acquire); ++attempt) {
            this_thread::sleep_for_ms(1);
        }
        this_thread::sleep_for_ms(10);
        handle.abort();
    });
    const auto response = client.request_stream(make_get_request(server, "/abort-headers"), observer, &handle);
    aborter.join();
    server_thread.join();
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Aborted", response.status_message);
    EXPECT_EQ(http_stream_completion::cancelled, response.stream_completion);
}

TEST_F(HttpClientStreamIoTest, StreamTruncatedChunkedBodyFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nab");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/truncated-chunk"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_TRUE(response.body.empty());
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamChunkedIdleTimeoutReportsTimedOut) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nalpha\r\n");
            this_thread::sleep_for_ms(140);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(50);
    cfg.receive_timeout = milliseconds(200);
    cfg.connect_timeout = milliseconds(500);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/chunk-timeout"), observer);
    server_thread.join();
    EXPECT_EQ("alpha", body);
    EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamZeroIdleTimeoutUsesReceiveTimeout) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc");
            this_thread::sleep_for_ms(140);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(0);
    cfg.receive_timeout = milliseconds(50);
    cfg.connect_timeout = milliseconds(500);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/zero-idle-timeout"), observer);
    server_thread.join();
    EXPECT_EQ("abc", body);
    EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamHttpsReceivesChunkedBody) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket plain = server.accept();
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            read_request_head(secure);
            raw_send(secure, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n");
            this_thread::sleep_for_ms(40);
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    auto request = make_get_request(server, "/tls-stream");
    request.scheme = "https";
    const auto response = client.request_stream(request, observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("ok", body);
    EXPECT_TRUE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamHttpsIdleTimeoutReportsTimedOut) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server server;
    atomic<bool> release{false};
    thread server_thread([&] {
        try {
            tcp_socket plain = server.accept();
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            read_request_head(secure);
            raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc");
            for (int i = 0; i < 1000 && !release.load(); ++i) {
                this_thread::sleep_for_ms(2);
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.stream_idle_timeout = milliseconds(1000);
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(1000);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    auto request = make_get_request(server, "/tls-timeout");
    request.scheme = "https";
    const auto response = client.request_stream(request, observer);
    release.store(true);
    server_thread.join();
    EXPECT_EQ("abc", body);
    EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamHttp10ResponseWithoutKeepAliveDisconnects) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/http10-stream"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("ok", body);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamKeepAliveReusesConnection) {
    loopback_http_server server;
    size_t requests = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 2; ++i) {
                const string request = read_request_head(sock);
                if (request.empty()) {
                    break;
                }
                ++requests;
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto first = client.request_stream(make_get_request(server, "/keep-one"), observer);
    const auto second = client.request_stream(make_get_request(server, "/keep-two"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(first.status));
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(second.status));
    EXPECT_EQ("okok", body);
    EXPECT_EQ(2u, requests);
}

TEST_F(HttpClientStreamIoTest, StreamRedirectWithoutLocationReturnsResponse) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 302 Found\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/no-location"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ(0, response.redirect_count);
}

TEST_F(HttpClientStreamIoTest, StreamHttp2ConnectionFailureFallsBackToHttp1) {
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http2;
    cfg.connect_timeout = milliseconds(100);
    cfg.receive_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = ports(1u);
    request.scheme = "http";
    request.path = "/";
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(request, observer);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamHttp3IdentityPreventsFallback) {
    loopback_http_server server;
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http3;
    cfg.http3_certificate_pem = "certificate";
    cfg.connect_timeout = milliseconds(100);
    cfg.receive_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/h3-identity"), observer);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("HTTP/3 connection failed", response.status_message);
    EXPECT_EQ(3u, response.http_version_major);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientStreamIoTest, StreamedUploadRejectsInvalidVersionAndBody) {
    struct upload_case {
        string scheme;
        http_client::protocol_preference preferred;
        string body;
    };
    const vector<upload_case> cases = {
            {"https", http_client::protocol_preference::http1_1, ""},
            {"https", http_client::protocol_preference::http3, "payload"},
    };
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    for (const auto& item: cases) {
        http_client::config cfg;
        cfg.preferred = item.preferred;
        cfg.connect_timeout = milliseconds(100);
        http_client client(ctx_, cfg);
        http_client_request request;
        request.host = "127.0.0.1";
        request.port = ports(1u);
        request.scheme = item.scheme;
        request.path = "/";
        request.body = item.body;
        request.stream_body = [](http_client_request::body_writer) {};
        EXPECT_THROW(client.request(request), value_exception);
        EXPECT_THROW(client.request_stream(request, observer), value_exception);
    }
}

TEST_F(HttpClientStreamIoTest, StreamedUploadHttp3FailureIsNotRetried) {
    loopback_http_server server;
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http3;
    cfg.connect_timeout = milliseconds(100);
    cfg.receive_timeout = milliseconds(100);
    cfg.retry.max_attempts = 3;
    cfg.retry.initial_backoff = milliseconds(100);
    http_client client(ctx_, cfg);
    http_client_request request;
    request.host = "127.0.0.1";
    request.port = server.port();
    request.scheme = "https";
    request.path = "/upload";
    request.stream_body = [](http_client_request::body_writer) {};
    const auto buffered = client.request(request);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(buffered.status));
    EXPECT_EQ("HTTP/3 connection failed", buffered.status_message);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto streamed = client.request_stream(request, observer);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(streamed.status));
    EXPECT_EQ("HTTP/3 connection failed", streamed.status_message);
    EXPECT_EQ(http_stream_completion::failed, streamed.stream_completion);
}

TEST_F(HttpClientStreamIoTest, StreamRetriesTransportFailure) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    sock.close();
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                    sock.close();
                }
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/stream-retry-transport"), observer);
    server_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientStreamIoTest, StreamRetriesRetryableStatusOnKeepAliveConnection) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/stream-retry-keepalive"), observer);
    server_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", body);
}

TEST_F(HttpClientStreamIoTest, StreamZeroMaxAttemptsRunsOnce) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 0;
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/stream-zero-attempts"), observer);
    server_thread.join();
    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientStreamIoTest, AbortDuringProxyConnectReturnsCancelled) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server proxy;
    atomic<bool> connect_seen{false};
    thread proxy_thread([&] {
        try {
            tcp_socket plain = proxy.accept();
            read_request_head(plain);
            connect_seen.store(true, memory_order_release);
            this_thread::sleep_for_ms(250);
            raw_send(plain, "HTTP/1.1 200 Connection Established\r\n\r\n");
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            this_thread::sleep_for_ms(60);
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(443u);
    request.scheme = "https";
    request.path = "/aborted";
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    http_stream_handle handle;
    thread aborter([&] {
        for (int attempt = 0; attempt < 500 && !connect_seen.load(memory_order_acquire); ++attempt) {
            this_thread::sleep_for_ms(1);
        }
        this_thread::sleep_for_ms(20);
        handle.abort();
    });
    const auto response = client.request_stream(request, observer, &handle);
    aborter.join();
    proxy_thread.join();
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Aborted", response.status_message);
    EXPECT_EQ(http_stream_completion::cancelled, response.stream_completion);
}

TEST_F(HttpClientRetryIoTest, StalledConnectionSendFailureIsReportedByAllRequestApis) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 5; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                this_thread::sleep_for_ms(20);
                reset_close_socket(sock);
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(500);
    cfg.send_timeout = milliseconds(60);
    cfg.receive_timeout = milliseconds(300);
    const string body(1024 * 1024, 'x');
    {
        http_client client(ctx_, cfg);
        ASSERT_TRUE(client.get_client().connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.get_client().socket().set_send_buffer_size(4096));
        this_thread::sleep_for_ms(100);
        auto request = make_get_request(server, "/send-request");
        request.method = http_method::POST();
        request.body = body;
        const auto response = client.request(request);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Send failed", response.status_message);
    }
    {
        http_client client(ctx_, cfg);
        ASSERT_TRUE(client.get_client().connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.get_client().socket().set_send_buffer_size(4096));
        this_thread::sleep_for_ms(100);
        auto request = make_get_request(server, "/send-stream");
        request.method = http_method::POST();
        request.body = body;
        http_stream_observer observer;
        observer.on_data = [](const string_view) { return true; };
        const auto response = client.request_stream(request, observer);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Send failed", response.status_message);
        EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    }
    {
        http_client client(ctx_, cfg);
        ASSERT_TRUE(client.get_client().connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.get_client().socket().set_send_buffer_size(4096));
        this_thread::sleep_for_ms(100);
        auto request = make_get_request(server, "/send-fast");
        request.method = http_method::POST();
        request.body = body;
        const auto response = client.request_fast(request);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Send failed", response.status_message);
        EXPECT_FALSE(client.is_connected());
    }
    {
        http_client client(ctx_, cfg);
        ASSERT_TRUE(client.get_client().connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.get_client().socket().set_send_buffer_size(4096));
        this_thread::sleep_for_ms(100);
        auto request = make_get_request(server, "/send-raw");
        request.method = http_method::POST();
        request.body = body;
        const auto raw = client.request_raw(request);
        EXPECT_TRUE(raw.data.empty());
        EXPECT_FALSE(raw.keep_alive);
        EXPECT_FALSE(client.is_connected());
    }
    {
        http_client client(ctx_, cfg);
        ASSERT_TRUE(client.get_client().connect("127.0.0.1", server.port()));
        ASSERT_TRUE(client.get_client().socket().set_send_buffer_size(4096));
        this_thread::sleep_for_ms(100);
        const string raw_request =
                "POST /send-raw-string HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " + to_string(body.size()) +
                "\r\n\r\n" + body;
        const auto raw = client.request_raw(string("http"), "127.0.0.1", server.port(), raw_request.view(), false);
        EXPECT_TRUE(raw.data.empty());
        EXPECT_FALSE(raw.keep_alive);
        EXPECT_FALSE(client.is_connected());
    }
    server_thread.join();
    EXPECT_EQ(5u, accepts);
}

TEST_F(HttpClientRetryIoTest, RetryMethodsCanBeReplayed) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 10; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i % 2 == 0) {
                    raw_send(sock,
                             "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(5);
    cfg.retry.max_backoff = milliseconds(10);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const vector<http_method> methods = {
            http_method::HEAD(),    http_method::PUT(),   http_method::DELETE(),
            http_method::OPTIONS(), http_method::TRACE(),
    };
    for (const auto& method: methods) {
        http_client_request request = make_get_request(server, "/retry-method");
        request.method = method;
        const auto response = client.request(request);
        EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    }
    server_thread.join();
    EXPECT_EQ(10u, accepts);
}

TEST_F(HttpClientRetryIoTest, RetryBackoffZeroMaxBackoffAndMultiplier) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 3; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 3;
    cfg.retry.initial_backoff = milliseconds(1);
    cfg.retry.max_backoff = milliseconds(0);
    cfg.retry.backoff_multiplier = 0;
    cfg.retry.honor_retry_after = false;
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(3u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientRetryIoTest, RetryOnUnprocessedFailureHonorsTransportRetryPolicy) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server proxy;
    string connect_head;
    size_t accepts = 0;
    thread proxy_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket plain = proxy.accept();
                ++accepts;
                connect_head = read_request_head(plain);
                if (i == 0) {
                    plain.close();
                    continue;
                }
                raw_send(plain, "HTTP/1.1 200 Connection Established\r\n\r\n");
                ssl_socket secure(move(plain));
                if (!init_tls_server(secure, certificate, key)) {
                    return;
                }
                read_request_head(secure);
                raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
                this_thread::sleep_for_ms(30);
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = neforce::test::slow_timeout(milliseconds(1000));
    cfg.send_timeout = neforce::test::slow_timeout(milliseconds(1000));
    cfg.receive_timeout = neforce::test::slow_timeout(milliseconds(1000));
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(20);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/retry-unprocessed");
    proxy_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_NE(connect_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
}

TEST_F(HttpClientRetryIoTest, RetryOnUnprocessedFailureCanBeDisabled) {
    loopback_http_server proxy;
    size_t accepts = 0;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            ++accepts;
            read_request_head(sock);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    cfg.retry.max_attempts = 2;
    cfg.retry.retry_on_transport_error = false;
    cfg.retry.initial_backoff = milliseconds(10);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/retry-unprocessed-disabled");
    proxy_thread.join();
    proxy.set_nonblocking(true);
    this_thread::sleep_for_ms(50);
    for (;;) {
        auto pending = proxy.accept_nonblock();
        if (!pending) {
            break;
        }
        ++accepts;
        pending->close();
    }
    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
}

TEST_F(HttpClientRetryIoTest, KeepAliveRetryDisconnectsConnectedClient) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(50);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientRetryIoTest, KeepAliveIdleTimeoutForcesReconnect) {
    loopback_http_server server;
    size_t accepts = 0;
    thread server_thread([&] {
        try {
            for (int i = 0; i < 2; ++i) {
                tcp_socket sock = server.accept();
                ++accepts;
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
                sock.close();
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.keep_alive_idle_timeout = milliseconds(30);
    cfg.connect_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto first = client.get(server.base_url());
    this_thread::sleep_for_ms(60);
    const auto second = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ("ok", first.body);
    EXPECT_EQ("ok", second.body);
}

TEST_F(HttpClientRetryIoTest, DifferentOriginDisconnectsBeforeReconnect) {
    loopback_http_server first;
    loopback_http_server second;
    thread first_thread([&] {
        try {
            tcp_socket sock = first.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    thread second_thread([&] {
        try {
            tcp_socket sock = second.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto first_response = client.get(first.base_url());
    const auto second_response = client.get(second.base_url());
    first_thread.join();
    second_thread.join();
    EXPECT_EQ("ok", first_response.body);
    EXPECT_EQ("ok", second_response.body);
}

TEST_F(HttpClientRequestDispatchTest, AcceptsHttp10RequestVersion) {
    loopback_http_server server;
    string head;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    auto request = make_get_request(server, "/legacy");
    request.version = "HTTP/1.0";
    const auto response = client.request(request);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_TRUE(head.starts_with("GET /legacy HTTP/1.0\r\n"));
}

TEST_F(HttpClientRequestDispatchTest, RejectsInvalidHostAndPathFieldValues) {
    loopback_http_server proxy;
    {
        http_client client(ctx_);
        client.set_proxy("127.0.0.1", proxy.port());
        http_client_request request;
        request.host = "bad";
        request.host.push_back(char(1));
        request.host += "host";
        request.port = ports(80u);
        request.scheme = "http";
        request.path = "/";
        EXPECT_THROW(client.request(request), http_exception);
    }
    loopback_http_server server;
    {
        http_client client(ctx_);
        auto request = make_get_request(server, "/bad");
        request.path.push_back(char(1));
        request.path += "path";
        EXPECT_THROW(client.request(request), http_exception);
    }
}

TEST_F(HttpClientRequestDispatchTest, KeepsAlreadyBracketedIpv6HostHeader) {
    loopback_http_server proxy;
    string head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "[::1]";
    request.port = ports(8080u);
    request.scheme = "http";
    request.path = "/v6";
    const auto response = client.request(request);
    proxy_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_NE(head.find("GET http://[::1]:8080/v6 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(head.find("Host: [::1]:8080\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, PersistentReservedHeadersAreOmitted) {
    loopback_http_server server;
    string head;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_default_header("Host", "evil");
    client.set_default_header("Cookie", "c=1");
    client.set_default_header("Connection", "close");
    client.set_default_header("Content-Length", "99");
    client.set_default_header("Transfer-Encoding", "chunked");
    client.set_default_header("X-Extra", "persist");
    auto request = make_get_request(server, "/reserved-defaults");
    request.headers["X-Extra"] = "request";
    const auto response = client.request(request);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(head.find("evil"), string::npos);
    EXPECT_EQ(head.find("Cookie:"), string::npos);
    EXPECT_NE(head.find("Connection: keep-alive\r\n"), string::npos);
    EXPECT_EQ(head.find("Content-Length:"), string::npos);
    EXPECT_EQ(head.find("Transfer-Encoding:"), string::npos);
    EXPECT_NE(head.find("X-Extra: request\r\n"), string::npos);
    EXPECT_EQ(head.find("persist"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, MethodHelpersWithQueryTargets) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 7; ++i) {
                heads.push_back(read_full_request(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const string target = server.base_url() + "?x=1";
    static_cast<void>(client.get(target));
    static_cast<void>(client.post(target));
    static_cast<void>(client.put(target));
    static_cast<void>(client.del(target));
    static_cast<void>(client.head(target));
    static_cast<void>(client.options(target));
    static_cast<void>(client.patch(target));
    server_thread.join();
    ASSERT_EQ(7u, heads.size());
    EXPECT_NE(heads[0].find("GET /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[1].find("POST /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[2].find("PUT /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[3].find("DELETE /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[4].find("HEAD /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[5].find("OPTIONS /?x=1 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[6].find("PATCH /?x=1 HTTP/1.1\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, MethodHelpersWithoutQueryTargets) {
    loopback_http_server server;
    vector<string> heads;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 7; ++i) {
                heads.push_back(read_full_request(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const string target = server.base_url();
    static_cast<void>(client.get(target));
    static_cast<void>(client.post(target));
    static_cast<void>(client.put(target));
    static_cast<void>(client.del(target));
    static_cast<void>(client.head(target));
    static_cast<void>(client.options(target));
    static_cast<void>(client.patch(target));
    server_thread.join();
    ASSERT_EQ(7u, heads.size());
    EXPECT_NE(heads[0].find("GET / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[1].find("POST / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[2].find("PUT / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[3].find("DELETE / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[4].find("HEAD / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[5].find("OPTIONS / HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[6].find("PATCH / HTTP/1.1\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, ProxyAuthorizationWithPartialCredentials) {
    const vector<string> usernames = {"", "user"};
    const vector<string> passwords = {"pass", ""};
    const vector<string> expected = {"OnBhc3M=", "dXNlcjo="};
    for (size_t i = 0; i < usernames.size(); ++i) {
        loopback_http_server proxy;
        string head;
        thread proxy_thread([&] {
            try {
                tcp_socket sock = proxy.accept();
                head = read_request_head(sock);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        client.set_proxy("127.0.0.1", proxy.port(), usernames[i], passwords[i]);
        http_client_request request;
        request.host = "origin.example";
        request.port = ports(80u);
        request.scheme = "http";
        request.path = "/resource";
        const auto response = client.request(request);
        proxy_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
        EXPECT_NE(head.find("Proxy-Authorization: Basic " + expected[i] + "\r\n"), string::npos);
    }
}

TEST_F(HttpClientRequestDispatchTest, ProxyConnectEdgeCases) {
    struct connect_case {
        string response;
        string host;
        string expected;
    };
    const vector<connect_case> cases = {
            {"HTTP/1.1 20\r\n\r\n", "origin.example", "CONNECT origin.example:443 HTTP/1.1\r\n"},
            {string(17000, 'x'), "origin.example", "CONNECT origin.example:443 HTTP/1.1\r\n"},
            {"HTTP/1.1 407 Proxy Authentication Required\r\nContent-Length: 0\r\n\r\n", "::1",
             "CONNECT [::1]:443 HTTP/1.1\r\n"},
    };
    for (const auto& item: cases) {
        loopback_http_server proxy;
        string connect_head;
        thread proxy_thread([&] {
            try {
                tcp_socket sock = proxy.accept();
                connect_head = read_request_head(sock);
                raw_send(sock, item.response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client::config cfg;
        cfg.verify_ssl = false;
        cfg.connect_timeout = milliseconds(500);
        cfg.receive_timeout = milliseconds(500);
        http_client client(ctx_, cfg);
        client.set_proxy("127.0.0.1", proxy.port());
        http_client_request request;
        request.host = item.host;
        request.port = ports(443u);
        request.scheme = "https";
        request.path = "/secure";
        const auto response = client.request(request);
        proxy_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Connection failed", response.status_message);
        EXPECT_NE(connect_head.find(item.expected), string::npos);
    }
}

TEST_F(HttpClientRequestDispatchTest, ProxyConnectTunnelWithVerificationFailsWhenPeerClosesTls) {
    loopback_http_server proxy;
    string connect_head;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            connect_head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 Connection Established\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/secure");
    proxy_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
    EXPECT_NE(connect_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
}

TEST_F(HttpClientRequestDispatchTest, ProxyClearDisconnectsActiveProxyConnection) {
    loopback_http_server proxy;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            this_thread::sleep_for_ms(60);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80u);
    request.scheme = "http";
    request.path = "/resource";
    const auto response = client.request(request);
    EXPECT_EQ("ok", response.body);
    EXPECT_TRUE(client.is_connected());
    client.clear_proxy();
    EXPECT_FALSE(client.is_connected());
    EXPECT_TRUE(client.get_config().proxy_host.empty());
    EXPECT_EQ(ports::undef, client.get_config().proxy_port);
    proxy_thread.join();
}

TEST_F(HttpClientRequestDispatchTest, DirectHttpsThenPlainHttpClearsSslContext) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server tls_server;
    thread tls_thread([&] {
        try {
            tcp_socket plain = tls_server.accept();
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            read_request_head(secure);
            raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\ntls");
            this_thread::sleep_for_ms(30);
        } catch (const exception&) {
        }
    });
    loopback_http_server plain_server;
    thread plain_thread([&] {
        try {
            tcp_socket sock = plain_server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    const string tls_base = "https://127.0.0.1:" + to_string(tls_server.port().value()) + "/";
    const auto tls_response = client.get(tls_base + "tls");
    const auto plain_response = client.get(plain_server.base_url());
    tls_thread.join();
    plain_thread.join();
    EXPECT_EQ("tls", tls_response.body);
    EXPECT_EQ("ok", plain_response.body);
    EXPECT_FALSE(client.get_client().has_ssl_context());
}

TEST_F(HttpClientRequestDispatchTest, DirectHttpsUsesCustomSslContext) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket plain = server.accept();
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            read_request_head(secure);
            raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            this_thread::sleep_for_ms(30);
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, ssl_context(ssl_method::tls_client), cfg);
    client.get_client().clear_ssl_context();
    EXPECT_FALSE(client.get_client().has_ssl_context());
    const string base = "https://127.0.0.1:" + to_string(server.port().value()) + "/";
    const auto response = client.get(base + "custom");
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientRequestDispatchTest, DirectHttpsReappliesVerifyModeWhenClientDiffers) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            this_thread::sleep_for_ms(20);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    http_client client(ctx_, ssl_context(ssl_method::tls_client), cfg);
    client.get_client().set_verify_peer(false);
    const string base = "https://127.0.0.1:" + to_string(server.port().value()) + "/";
    const auto response = client.get(base);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
}

TEST_F(HttpClientRequestDispatchTest, ProxyPlainHttpClearsPreexistingSslContext) {
    loopback_http_server proxy;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.get_client().set_ssl_context(ssl_context(ssl_method::tls_client));
    EXPECT_TRUE(client.get_client().has_ssl_context());
    client.set_proxy("127.0.0.1", proxy.port());
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80u);
    request.scheme = "http";
    request.path = "/plain";
    const auto response = client.request(request);
    proxy_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_FALSE(client.get_client().has_ssl_context());
}

TEST_F(HttpClientRequestDispatchTest, UnreachableProxyReportsConnectionFailure) {
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(100);
    cfg.send_timeout = milliseconds(100);
    cfg.receive_timeout = milliseconds(100);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", ports(1u));
    const auto https_response = client.get("https://origin.example/secure");
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(https_response.status));
    EXPECT_EQ("Connection failed", https_response.status_message);
    http_client_request request;
    request.host = "origin.example";
    request.port = ports(80u);
    request.scheme = "http";
    request.path = "/plain";
    const auto http_response = client.request(request);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(http_response.status));
    EXPECT_EQ("Connection failed", http_response.status_message);
}

TEST_F(HttpClientRequestDispatchTest, ProxyTunnelSwitchesOriginAndReturnsToPlainHttp) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server proxy;
    vector<string> heads;
    vector<string> inner_heads;
    thread proxy_thread([&] {
        try {
            for (int i = 0; i < 3; ++i) {
                tcp_socket plain = proxy.accept();
                heads.push_back(read_request_head(plain));
                if (i < 2) {
                    raw_send(plain, "HTTP/1.1 200 Connection Established\r\n\r\n");
                    ssl_socket secure(move(plain));
                    if (!init_tls_server(secure, certificate, key)) {
                        return;
                    }
                    inner_heads.push_back(read_request_head(secure));
                    string response = "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n";
                    response.push_back(i == 0 ? 'a' : 'b');
                    raw_send(secure, response.view());
                    this_thread::sleep_for_ms(20);
                } else {
                    raw_send(plain, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nc");
                    plain.close();
                }
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto first = client.get("https://origin-a.example/a");
    const auto second = client.get("https://origin-b.example/b");
    const auto third = client.get("http://origin-c.example/c");
    proxy_thread.join();
    EXPECT_EQ("a", first.body);
    EXPECT_EQ("b", second.body);
    EXPECT_EQ("c", third.body);
    ASSERT_EQ(3u, heads.size());
    ASSERT_EQ(2u, inner_heads.size());
    EXPECT_NE(heads[0].find("CONNECT origin-a.example:443 HTTP/1.1\r\n"), string::npos);
    EXPECT_NE(heads[1].find("CONNECT origin-b.example:443 HTTP/1.1\r\n"), string::npos);
    EXPECT_TRUE(heads[2].starts_with("GET http://origin-c.example/c HTTP/1.1\r\n"));
    EXPECT_TRUE(inner_heads[0].starts_with("GET /a HTTP/1.1\r\n"));
    EXPECT_TRUE(inner_heads[1].starts_with("GET /b HTTP/1.1\r\n"));
}

TEST_F(HttpClientRequestDispatchTest, ProxyTunnelUsesCustomSslContext) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    loopback_http_server proxy;
    string connect_head;
    string inner_head;
    thread proxy_thread([&] {
        try {
            tcp_socket plain = proxy.accept();
            connect_head = read_request_head(plain);
            raw_send(plain, "HTTP/1.1 200 Connection Established\r\n\r\n");
            ssl_socket secure(move(plain));
            if (!init_tls_server(secure, certificate, key)) {
                return;
            }
            inner_head = read_request_head(secure);
            raw_send(secure, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            this_thread::sleep_for_ms(30);
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(2000);
    cfg.send_timeout = milliseconds(2000);
    cfg.receive_timeout = milliseconds(2000);
    http_client client(ctx_, ssl_context(ssl_method::tls_client), cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/custom");
    proxy_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_NE(connect_head.find("CONNECT origin.example:443 HTTP/1.1\r\n"), string::npos);
    EXPECT_TRUE(inner_head.starts_with("GET /custom HTTP/1.1\r\n"));
}

TEST_F(HttpClientRequestDispatchTest, Http3IdentityForcesFailureWithoutFallback) {
    for (int variant = 0; variant < 2; ++variant) {
        loopback_http_server server;
        http_client::config cfg;
        cfg.preferred = http_client::protocol_preference::http3;
        if (variant == 0) {
            cfg.http3_certificate_pem = "certificate";
        } else {
            cfg.http3_private_key_pem = "key";
        }
        cfg.connect_timeout = milliseconds(100);
        cfg.receive_timeout = milliseconds(100);
        http_client client(ctx_, cfg);
        const auto response = client.get(server.base_url());
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("HTTP/3 connection failed", response.status_message);
    }
}

TEST_F(HttpClientRequestDispatchTest, Http2PreferenceWithCustomSslContextFallsBackToHttp1) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.preferred = http_client::protocol_preference::http2;
    cfg.connect_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    http_client client(ctx_, ssl_context(ssl_method::tls_client), cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
    EXPECT_FALSE(client.get_client().has_ssl_context());
}

TEST_F(HttpClientRequestDispatchTest, TracingDisabledOmitsTraceparent) {
    loopback_http_server server;
    string head;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            head = read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.enable_tracing = false;
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(head.find("traceparent"), string::npos);
}

TEST_F(HttpClientRedirectCookieTest, Http3IdentityBlocksCrossOriginRedirect) {
    for (int variant = 0; variant < 2; ++variant) {
        loopback_http_server origin;
        loopback_http_server target;
        thread origin_thread([&] {
            try {
                tcp_socket sock = origin.accept();
                read_request_head(sock);
                const string response = "HTTP/1.1 302 Found\r\nLocation: " + target.base_url() +
                                        "next\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                raw_send(sock, response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client::config cfg;
        if (variant == 0) {
            cfg.http3_certificate_pem = "certificate";
        } else {
            cfg.http3_private_key_pem = "key";
        }
        cfg.connect_timeout = milliseconds(300);
        cfg.receive_timeout = milliseconds(300);
        http_client client(ctx_, cfg);
        const auto response = client.get(origin.base_url());
        origin_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
        EXPECT_EQ(0, response.redirect_count);
    }
}

TEST_F(HttpClientRedirectCookieTest, PersistentCredentialsBlockCrossOriginRedirect) {
    const vector<string> names = {"Authorization", "Proxy-Authorization", "Cookie"};
    for (const auto& name: names) {
        loopback_http_server origin;
        loopback_http_server target;
        thread origin_thread([&] {
            try {
                tcp_socket sock = origin.accept();
                read_request_head(sock);
                const string response = "HTTP/1.1 302 Found\r\nLocation: " + target.base_url() +
                                        "next\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                raw_send(sock, response.view());
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        client.set_default_header(name, "secret");
        const auto response = client.get(origin.base_url());
        origin_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
        EXPECT_EQ(0, response.redirect_count);
    }
}

TEST_F(HttpClientRedirectCookieTest, ResponseCookiePathDefaultsAndIsNormalized) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nSet-Cookie: empty=1; Path=\r\n"
                           "Set-Cookie: rel=2; Path=relative\r\n"
                           "Set-Cookie: dom=3; Domain=example.com\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    static_cast<void>(client.get(server.base_url() + "dir/page"));
    server_thread.join();
    const auto jar = client.get_cookies();
    ASSERT_EQ(3u, jar.size());
    bool saw_empty = false;
    bool saw_rel = false;
    bool saw_dom = false;
    for (const auto& entry: jar) {
        const auto& cookie = entry.second;
        if (cookie.name.cookie_name() == "empty") {
            saw_empty = true;
            EXPECT_EQ("/dir", cookie.path);
            EXPECT_EQ("127.0.0.1", cookie.domain);
            EXPECT_TRUE(cookie.host_only);
        } else if (cookie.name.cookie_name() == "rel") {
            saw_rel = true;
            EXPECT_EQ("/", cookie.path);
            EXPECT_EQ("127.0.0.1", cookie.domain);
            EXPECT_TRUE(cookie.host_only);
        } else if (cookie.name.cookie_name() == "dom") {
            saw_dom = true;
            EXPECT_EQ("/dir", cookie.path);
            EXPECT_EQ("example.com", cookie.domain);
            EXPECT_FALSE(cookie.host_only);
        }
    }
    EXPECT_TRUE(saw_empty);
    EXPECT_TRUE(saw_rel);
    EXPECT_TRUE(saw_dom);
}

TEST_F(HttpClientRedirectCookieTest, CookieDomainWithoutLeadingDotAndPathMismatch) {
    loopback_http_server proxy;
    vector<string> heads;
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            for (int i = 0; i < 2; ++i) {
                heads.push_back(read_request_head(sock));
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    client.set_proxy("127.0.0.1", proxy.port());
    auto domain_cookie = http_cookie::parse("dom=2; Domain=example.com; Path=/api", "example.com", "/");
    client.set_cookie(domain_cookie, "example.com");
    auto host_cookie = http_cookie::parse("host=3; Path=/api", "example.com", "/");
    client.set_cookie(host_cookie, "example.com");
    const auto send = [&](const string& host, const string& path) {
        http_client_request request;
        request.host = host;
        request.port = ports(80u);
        request.scheme = "http";
        request.path = path;
        static_cast<void>(client.request(request));
    };
    send("example.com", "/other");
    send("sub.example.com", "/api/item");
    proxy_thread.join();
    ASSERT_EQ(2u, heads.size());
    EXPECT_EQ(heads[0].find("Cookie:"), string::npos);
    EXPECT_NE(heads[1].find("Cookie: dom=2\r\n"), string::npos);
    EXPECT_EQ(heads[1].find("host=3"), string::npos);
}

TEST_F(HttpClientResponseParsingTest, StatusLineReasonHandling) {
    string invalid_reason = "HTTP/1.1 200 O";
    invalid_reason.push_back(char(1));
    invalid_reason += "K\r\nContent-Length: 0\r\n\r\n";
    const vector<string> malformed = {
            "HTTP/1.1 20 Bad\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 600 Bad\r\nContent-Length: 0\r\n\r\n",
            "HTTP/1.1 200X\r\nContent-Length: 0\r\n\r\n",
            invalid_reason,
    };
    for (const auto& raw_response: malformed) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
    const auto accepted = get_with_raw_response(ctx_, "HTTP/1.1 200\r\nContent-Length: 0\r\n\r\n");
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(accepted.status));
    EXPECT_TRUE(accepted.status_message.empty());
}

TEST_F(HttpClientResponseParsingTest, ContentLengthMismatchResponsesFail) {
    const vector<string> mismatched = {
            "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nok",
            "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nokEXTRA",
    };
    for (const auto& raw_response: mismatched) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
}

TEST_F(HttpClientResponseParsingTest, RejectsTrailingBytesOnBodylessResponse) {
    const vector<string> responses = {
            "HTTP/1.1 204 No Content\r\n\r\nEXTRA",
            "HTTP/1.1 304 Not Modified\r\nContent-Length: 0\r\n\r\nEXTRA",
    };
    for (const auto& raw_response: responses) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
}

TEST_F(HttpClientResponseParsingTest, ChunkedBodySplitAcrossReadsDecodes) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "5\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "hello\r\n0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("hello", response.body);
}

TEST_F(HttpClientResponseParsingTest, ChunkedBodyAtMaxSizeLimitFails) {
    const string head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    const string partial = "5\r\nabc";
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, head.view());
            this_thread::sleep_for_ms(30);
            raw_send(sock, partial.view());
            this_thread::sleep_for_ms(30);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(head.size() + partial.size()));
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
}

TEST_F(HttpClientResponseParsingTest, UnframedBodyAccumulatesAcrossReads) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\nabc");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "def");
            this_thread::sleep_for_ms(10);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("abcdef", response.body);
}

TEST_F(HttpClientResponseParsingTest, TruncatedChunkedBodyFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nab");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
}

TEST_F(HttpClientResponseParsingTest, ThrowingProgressCallbackReportsError) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "data");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    size_t errors = 0;
    string error_text;
    client.set_progress_callback([](const size_t, const size_t) { throw http_exception("progress failed"); });
    client.set_error_callback([&](const exception& error) {
        ++errors;
        error_text = error.what();
    });
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_EQ(1u, errors);
    EXPECT_NE(error_text.find("progress failed"), string::npos);
}

TEST_F(HttpClientResponseParsingTest, UnframedBodyExceedingMaxSizeFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, string(100, 'x').view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(80u);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_FALSE(client.is_connected());
}

TEST_F(HttpClientResponseParsingTest, ChunkedTrailerValidationAndDuplicates) {
    const vector<string> invalid = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nTransfer-Encoding: chunked\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nConnection: close\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nHost: example.com\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\nBad Name: value\r\n\r\n",
    };
    for (const auto& raw_response: invalid) {
        const auto response = get_with_raw_response(ctx_, raw_response);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
        EXPECT_EQ("Receive/Parse failed", response.status_message);
    }
    const auto duplicated =
            get_with_raw_response(ctx_, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n"
                                        "X-Trailer: one\r\nX-Trailer: two\r\n\r\n");
    EXPECT_EQ("ok", duplicated.body);
    ASSERT_TRUE(duplicated.trailers.contains("x-trailer"));
    ASSERT_EQ(2u, duplicated.trailers.at("x-trailer").size());
    EXPECT_EQ("one", duplicated.trailers.at("x-trailer")[0]);
    EXPECT_EQ("two", duplicated.trailers.at("x-trailer")[1]);
}

TEST_F(HttpClientResponseParsingTest, KeepAliveHeaderTokenHandling) {
    struct keep_alive_case {
        string response;
        bool connected;
    };
    const vector<keep_alive_case> cases = {
            {"HTTP/1.1 200 OK\r\nConnection: keep-alive\r\nContent-Length: 2\r\n\r\nok", true},
            {"HTTP/1.1 200 OK\r\nConnection: upgrade\r\nContent-Length: 2\r\n\r\nok", true},
            {"HTTP/1.0 200 OK\r\nConnection: upgrade\r\nContent-Length: 2\r\n\r\nok", false},
    };
    for (const auto& item: cases) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, item.response.view());
                this_thread::sleep_for_ms(30);
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_);
        const auto response = client.get(server.base_url());
        server_thread.join();
        EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
        EXPECT_EQ("ok", response.body);
        EXPECT_EQ(item.connected, client.is_connected());
    }
}

TEST_F(HttpClientResponseParsingTest, RawResponseHandlesSwitchingProtocols) {
    string data;
    bool keep_alive = true;
    const string raw_response = "HTTP/1.1 101 Switching Protocols\r\n\r\n";
    raw_exchange(ctx_, raw_response, http_client::config{}, data, keep_alive);
    EXPECT_EQ(raw_response, data);
    EXPECT_FALSE(keep_alive);
}

TEST_F(HttpClientResponseParsingTest, RawResponseRejectsInvalidFramingVariants) {
    const vector<string> responses = {
            "HTTP/1.1 204 No Content\r\n\r\nEXTRA",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nab",
            "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc",
    };
    for (const auto& raw_response: responses) {
        string data = "sentinel";
        bool keep_alive = true;
        raw_exchange(ctx_, raw_response, http_client::config{}, data, keep_alive);
        EXPECT_TRUE(data.empty());
        EXPECT_FALSE(keep_alive);
    }
}

TEST_F(HttpClientResponseParsingTest, RawResponseRejectsDeclaredLengthBeyondLimit) {
    http_client::config cfg;
    cfg.max_response_size = byte_size(80u);
    string data = "sentinel";
    bool keep_alive = true;
    raw_exchange(ctx_, "HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n", cfg, data, keep_alive);
    EXPECT_TRUE(data.empty());
    EXPECT_FALSE(keep_alive);
}

TEST_F(HttpClientResponseParsingTest, RawResponseUnframedBodyBeyondLimitFails) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, string(100, 'x').view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(80u);
    http_client client(ctx_, cfg);
    const auto raw = client.request_raw(make_get_request(server, "/raw-limit"));
    server_thread.join();
    EXPECT_TRUE(raw.data.empty());
    EXPECT_FALSE(raw.keep_alive);
    EXPECT_FALSE(client.is_connected());
}

class HttpClientDownloadTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_http_download_test");
        if (!test_dir_.exists()) {
            filesystem::create_directories(test_dir_);
        }
    }

    void TearDown() override {
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
    }

    reactor ctx_;
    path test_dir_;
};

TEST_F(HttpClientDownloadTest, DownloadFileWritesBinaryAndTextBodies) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            for (int i = 0; i < 2; ++i) {
                const string request = read_request_head(sock);
                if (request.empty()) {
                    break;
                }
                if (i == 0) {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\nbinary-data");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\ntext-data");
                }
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const path binary_output = test_dir_ / path("binary.bin");
    const path text_output = test_dir_ / path("text.txt");
    EXPECT_TRUE(client.download_file(server.base_url() + "binary", binary_output, true));
    EXPECT_TRUE(client.download_file(server.base_url() + "text", text_output, false));
    server_thread.join();
    EXPECT_EQ("binary-data", test::read_text_file(binary_output));
    EXPECT_EQ("text-data", test::read_text_file(text_output));
}

TEST_F(HttpClientDownloadTest, DownloadFileReturnsFalseForHttpError) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const path output = test_dir_ / path("missing.bin");
    EXPECT_FALSE(client.download_file(server.base_url() + "missing", output, true));
    server_thread.join();
    EXPECT_FALSE(output.exists());
}

TEST_F(HttpClientDownloadTest, DownloadFileReturnsFalseWhenOutputPathUnavailable) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const path output = test_dir_ / path("missing_dir") / path("file.bin");
    EXPECT_FALSE(client.download_file(server.base_url() + "file", output, true));
    server_thread.join();
    EXPECT_FALSE(output.exists());
}

TEST_F(HttpClientDownloadTest, DownloadFileReportsErrorForMalformedUrl) {
    http_client client(ctx_);
    size_t errors = 0;
    client.set_error_callback([&](const exception&) { ++errors; });
    const path output = test_dir_ / path("bad.bin");
    EXPECT_FALSE(client.download_file("not-a-url", output, true));
    EXPECT_EQ(1u, errors);
    EXPECT_FALSE(output.exists());
}

TEST_F(HttpClientResponseParsingTest, Accepts5xxStatusAtBoundary) {
    const auto response = get_with_raw_response(ctx_, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n");
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Service Unavailable", response.status_message);
    EXPECT_TRUE(response.body.empty());
}

TEST_F(HttpClientResponseParsingTest, ZeroBufferSizeReadDoesNotReportError) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            this_thread::sleep_for_ms(20);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.buffer_size = byte_size(0);
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    size_t errors = 0;
    client.set_error_callback([&](const exception&) { ++errors; });
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_EQ(0u, errors);
}

TEST_F(HttpClientResponseParsingTest, ResponseHeaderExactlyAtMaxSizeSucceeds) {
    string response = "HTTP/1.1 204 No Content\r\nX-Pad: ";
    response += string(1024, 'a');
    response += "\r\n\r\n";
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto result = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::no_content), static_cast<uint16_t>(result.status));
    EXPECT_TRUE(result.body.empty());
}

TEST_F(HttpClientResponseParsingTest, SkipsContinueInterimResponse) {
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 100 Continue\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    const auto response = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ("ok", response.body);
}

TEST_F(HttpClientResponseParsingTest, ContentLengthBodyExactlyFillsMaxSizeSucceeds) {
    const string response = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody";
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto result = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(result.status));
    EXPECT_EQ("body", result.body);
}

TEST_F(HttpClientResponseParsingTest, ChunkedBodyAtMaxSizeWaitsForClientDisconnect) {
    const string head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    const string partial = "5\r\nabc";
    const string response = head + partial;
    loopback_http_server server;
    atomic<bool> closed_early{false};
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, response.view());
            sock.set_nonblocking(true);
            char buffer[16];
            bool peer_closed = false;
            for (int i = 0; i < 1000; ++i) {
                const auto received = sock.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
                if (received.has_value() && *received == 0) {
                    peer_closed = true;
                    break;
                }
                this_thread::sleep_for_ms(1);
            }
            closed_early.store(peer_closed, memory_order_release);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(500);
    cfg.send_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(5000);
    http_client client(ctx_, cfg);
    const auto result = client.get(server.base_url());
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(result.status));
    EXPECT_EQ("Receive/Parse failed", result.status_message);
    EXPECT_TRUE(closed_early.load(memory_order_acquire));
}

TEST_F(HttpClientResponseParsingTest, RawResponseExactlyAtMaxSizeSucceeds) {
    const string response = "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody";
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    string data;
    bool keep_alive = false;
    raw_exchange(ctx_, response, cfg, data, keep_alive);
    EXPECT_EQ(response, data);
    EXPECT_TRUE(keep_alive);
}

TEST(HttpClientRequestTest, ChunkSizeAtSizeMaxBoundaryEmitsData) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFFF\r\nabc");
            this_thread::sleep_for_ms(40);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/max-chunk"), observer);
    server_thread.join();
    EXPECT_EQ("abc", body);
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
}

TEST(HttpClientRequestTest, StreamMalformedChunkCrlfReportsFailure) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\naXX");
            this_thread::sleep_for_ms(120);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(60);
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(200);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/bad-crlf"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_TRUE(body.empty());
}

TEST(HttpClientRequestTest, StreamZeroBufferIdleTimeoutReportsTimedOut) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            sock.set_nonblocking(true);
            char buffer[16];
            for (int i = 0; i < 2000; ++i) {
                const auto received = sock.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
                if (received.has_value() && *received == 0) {
                    break;
                }
                this_thread::sleep_for_ms(1);
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.buffer_size = byte_size(0);
    cfg.stream_idle_timeout = milliseconds(80);
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/zero-buffer"), observer);
    client.close();
    server_thread.join();
    EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
}

TEST(HttpClientRequestTest, ProxyConnectAcceptsHeaderExactlyAtLimit) {
    reactor ctx_;
    loopback_http_server proxy;
    atomic<bool> tls_started{false};
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            read_request_head(sock);
            string head = "HTTP/1.1 200 OK\r\nX-Pad: ";
            head += string(16384 - head.size(), 'a');
            raw_send(sock, head.view());
            this_thread::sleep_for_ms(100);
            raw_send(sock, "\r\n\r\n");
            char buffer[64];
            const ssize_t received = sock.receive(memory_view<char>(buffer, sizeof(buffer)));
            tls_started.store(received > 0, memory_order_release);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(500);
    cfg.send_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/secure");
    proxy_thread.join();
    EXPECT_TRUE(tls_started.load(memory_order_acquire));
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
}

TEST(HttpClientRequestTest, ProxyConnectRejectsBoundary300Status) {
    reactor ctx_;
    loopback_http_server proxy;
    atomic<bool> tls_started{false};
    thread proxy_thread([&] {
        try {
            tcp_socket sock = proxy.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 300 Multiple Choices\r\n\r\n");
            char buffer[64];
            const ssize_t received = sock.receive(memory_view<char>(buffer, sizeof(buffer)));
            tls_started.store(received > 0, memory_order_release);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.verify_ssl = false;
    cfg.connect_timeout = milliseconds(500);
    cfg.send_timeout = milliseconds(500);
    cfg.receive_timeout = milliseconds(500);
    http_client client(ctx_, cfg);
    client.set_proxy("127.0.0.1", proxy.port());
    const auto response = client.get("https://origin.example/secure");
    proxy_thread.join();
    EXPECT_FALSE(tls_started.load(memory_order_acquire));
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Connection failed", response.status_message);
}

TEST(HttpClientRequestTest, RetryBackoffBoundaryUsesInitialDelayOnce) {
    reactor ctx_;
    loopback_http_server server;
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
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(1);
    cfg.retry.max_backoff = milliseconds(2000);
    cfg.retry.backoff_multiplier = 1001;
    cfg.retry.honor_retry_after = false;
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    const auto begin = steady_clock::now();
    const auto response = client.get(server.base_url());
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - begin);
    server_thread.join();
    EXPECT_EQ(2u, accepts);
    EXPECT_EQ("ok", response.body);
    EXPECT_LT(elapsed.count(), 500);
}

TEST(HttpClientRequestTest, StreamResponseExactlyAtMaxSizeCompletes) {
    reactor ctx_;
    string response = "HTTP/1.1 204 No Content\r\nX-Pad: ";
    response += string(1024, 'a');
    response += "\r\n\r\n";
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, response.view());
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    bool delivered = false;
    http_stream_observer observer;
    observer.on_data = [&](const string_view) {
        delivered = true;
        return true;
    };
    const auto result = client.request_stream(make_get_request(server, "/exact-max"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::no_content), static_cast<uint16_t>(result.status));
    EXPECT_EQ(http_stream_completion::complete, result.stream_completion);
    EXPECT_FALSE(delivered);
}

TEST(HttpClientRequestTest, StreamPeerCloseBeforeHeadersReportsFailed) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(1500);
    cfg.connect_timeout = milliseconds(1500);
    cfg.send_timeout = milliseconds(1500);
    cfg.receive_timeout = milliseconds(1500);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/peer-close"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    EXPECT_EQ("Receive/Parse failed", response.status_message);
    EXPECT_FALSE(client.is_connected());
}

TEST(HttpClientRequestTest, StreamResponseHeaderAtMaxSizeReportsReceiveFailure) {
    reactor ctx_;
    const string response(32, 'a');
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, response.view());
            this_thread::sleep_for_ms(20);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_response_size = byte_size(static_cast<uint64_t>(response.size()));
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto result = client.request_stream(make_get_request(server, "/header-limit"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(result.status));
    EXPECT_EQ("Receive/Parse failed", result.status_message);
}

TEST(HttpClientRequestTest, StreamSkipsContinueInterimResponse) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 100 Continue\r\n\r\n");
            this_thread::sleep_for_ms(30);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/continue"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("ok", body);
}

TEST(HttpClientRequestTest, StreamUnframedCloseDelimitedResponseCompletes) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\n\r\nbody");
            this_thread::sleep_for_ms(20);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client client(ctx_);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/unframed"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("body", body);
}

TEST(HttpClientRequestTest, StreamInterimThenCloseReportsFailed) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 103 Early Hints\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(80);
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/interim-close"), observer);
    server_thread.join();
    EXPECT_EQ(http_stream_completion::failed, response.stream_completion);
}

TEST(HttpClientRequestTest, StreamRedirectAtZeroMaxRedirectsKeepsObserver) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /redirected\r\nContent-Length: 4\r\n\r\nbody");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_redirects = 0;
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    size_t header_calls = 0;
    string body;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response&) { ++header_calls; };
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/zero-redirects"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(0, response.redirect_count);
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ(1u, header_calls);
    EXPECT_EQ("body", body);
}

TEST(HttpClientRequestTest, StreamZeroMaxRedirectsDoesNotFollowWhenObserverIsSilent) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 302 Found\r\nLocation: /redirected\r\nContent-Length: 0\r\n\r\n");
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.max_redirects = 0;
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/silent-redirect"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::found), static_cast<uint16_t>(response.status));
    EXPECT_EQ(0, response.redirect_count);
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
}

TEST(HttpClientRequestTest, StreamExactMaxSizeIncompleteResponsesTimeOut) {
    reactor ctx_;
    const vector<string> responses = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nab",
            "HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nabc",
            "HTTP/1.1 200 OK\r\n\r\nabc",
    };
    for (const auto& raw_response: responses) {
        loopback_http_server server;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, raw_response.view());
                sock.set_nonblocking(true);
                char buffer[16];
                for (int i = 0; i < 2000; ++i) {
                    const auto received = sock.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
                    if (received.has_value() && *received == 0) {
                        break;
                    }
                    this_thread::sleep_for_ms(1);
                }
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client::config cfg;
        cfg.max_response_size = byte_size(static_cast<uint64_t>(raw_response.size()));
        cfg.stream_idle_timeout = milliseconds(60);
        cfg.connect_timeout = milliseconds(300);
        cfg.send_timeout = milliseconds(300);
        cfg.receive_timeout = milliseconds(200);
        http_client client(ctx_, cfg);
        http_stream_observer observer;
        observer.on_data = [](const string_view) { return true; };
        const auto response = client.request_stream(make_get_request(server, "/exact-incomplete"), observer);
        client.close();
        server_thread.join();
        EXPECT_EQ(http_stream_completion::timed_out, response.stream_completion);
    }
}

TEST(HttpClientRequestTest, StreamZeroContentLengthCompletesWithoutExtraRead) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
            sock.set_nonblocking(true);
            char buffer[16];
            for (int i = 0; i < 2000; ++i) {
                const auto received = sock.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
                if (received.has_value() && *received == 0) {
                    break;
                }
                this_thread::sleep_for_ms(1);
            }
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.stream_idle_timeout = milliseconds(1500);
    cfg.connect_timeout = milliseconds(1500);
    cfg.send_timeout = milliseconds(1500);
    cfg.receive_timeout = milliseconds(1500);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/zero-length"), observer);
    client.close();
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
}

TEST(HttpClientRequestTest, StreamContentLengthBodyInHeadCompletes) {
    reactor ctx_;
    loopback_http_server server;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc");
            this_thread::sleep_for_ms(20);
            sock.close();
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    string body;
    http_stream_observer observer;
    observer.on_data = [&](const string_view data) {
        body.append(data);
        return true;
    };
    const auto response = client.request_stream(make_get_request(server, "/body-in-head"), observer);
    server_thread.join();
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
    EXPECT_EQ("abc", body);
}

TEST(HttpClientRequestTest, StreamStopsAfterMaxAttemptsBoundary) {
    reactor ctx_;
    loopback_http_server server;
    size_t accepts = 0;
    atomic<bool> stop_accepting{false};
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            ++accepts;
            read_request_head(sock);
            raw_send(sock, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            sock.close();
            server.set_nonblocking(true);
            while (!stop_accepting.load(memory_order_acquire)) {
                auto pending = server.accept_nonblock();
                if (pending) {
                    ++accepts;
                    read_request_head(*pending);
                    raw_send(*pending,
                             "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    pending->close();
                }
                this_thread::sleep_for_ms(1);
            }
        } catch (const exception&) {
        }
    });
    http_client::config cfg;
    cfg.retry.max_attempts = 1;
    cfg.retry.initial_backoff = milliseconds(10);
    cfg.retry.max_backoff = milliseconds(10);
    cfg.connect_timeout = milliseconds(300);
    cfg.send_timeout = milliseconds(300);
    cfg.receive_timeout = milliseconds(300);
    http_client client(ctx_, cfg);
    http_stream_observer observer;
    observer.on_data = [](const string_view) { return true; };
    const auto response = client.request_stream(make_get_request(server, "/max-attempts"), observer);
    stop_accepting.store(true, memory_order_release);
    server_thread.join();
    EXPECT_EQ(1u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
    EXPECT_EQ(http_stream_completion::complete, response.stream_completion);
}

TEST_F(HttpClientRetryIoTest, RetryAfterHttpDateIsHonoured) {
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
                    const string retry_at = http_format_date(datetime::now().to_UTC() + int64_t{1});
                    const string unavailable = "HTTP/1.1 503 Service Unavailable\r\nRetry-After: " + retry_at +
                                               "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                    raw_send(sock, unavailable.view());
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });

    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(1);
    cfg.retry.max_backoff = milliseconds(2000);
    http_client client(ctx_, cfg);
    const auto begin = steady_clock::now();
    const auto response = client.get(server.base_url());
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - begin);
    server_thread.join();

    EXPECT_EQ(2u, accepts);
    EXPECT_EQ(static_cast<uint16_t>(http_status::ok), static_cast<uint16_t>(response.status));
    EXPECT_GE(elapsed.count(), 700);
}

TEST_F(HttpClientRetryIoTest, RedirectChainSharesRetryBudget) {
    loopback_http_server server;
    ASSERT_NE(0u, server.port().value());

    size_t requests = 0;
    atomic<bool> stop{false};
    server.set_nonblocking(true);
    thread server_thread([&] {
        try {
            while (!stop.load()) {
                auto pending = server.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for_ms(2);
                    continue;
                }
                tcp_socket sock = move(*pending);
                const string request = read_request_head(sock);
                if (request.empty()) {
                    sock.close();
                    continue;
                }
                const size_t index = requests++;
                if (index == 0) {
                    raw_send(sock,
                             "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else if (index == 1) {
                    raw_send(
                            sock,
                            "HTTP/1.1 302 Found\r\nLocation: /final\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else if (index == 2) {
                    raw_send(sock,
                             "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
                }
                sock.close();
            }
        } catch (const exception&) {
        }
    });

    http_client::config cfg;
    cfg.retry.max_attempts = 2;
    cfg.retry.initial_backoff = milliseconds(1);
    cfg.retry.max_backoff = milliseconds(5);
    http_client client(ctx_, cfg);
    const auto response = client.get(server.base_url());
    stop.store(true, memory_order_release);
    server_thread.join();

    EXPECT_EQ(3u, requests);
    EXPECT_EQ(static_cast<uint16_t>(http_status::service_unavailable), static_cast<uint16_t>(response.status));
}

TEST_F(HttpClientStreamIoTest, ExposesStructuredErrorClassification) {
    http_client::config cfg;
    cfg.connect_timeout = milliseconds(200);
    cfg.receive_timeout = milliseconds(100);
    cfg.send_timeout = milliseconds(200);

    {
        http_client client(ctx_, cfg);
        const auto response = client.get("http://127.0.0.1:1/");
        EXPECT_EQ(http_client_error::connect, response.error);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    }

    {
        loopback_http_server server;
        thread server_thread([&server] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                this_thread::sleep_for_ms(300);
                raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok");
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_, cfg);
        const auto response = client.get(server.base_url());
        server_thread.join();
        EXPECT_EQ(http_client_error::timeout, response.error);
        EXPECT_EQ(static_cast<uint16_t>(http_status::internal_server_error), static_cast<uint16_t>(response.status));
    }

    {
        loopback_http_server server;
        thread server_thread([&server] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                raw_send(sock, "HTTP/1.1 xyz\r\n\r\n");
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_, cfg);
        const auto response = client.get(server.base_url());
        server_thread.join();
        EXPECT_EQ(http_client_error::protocol, response.error);
    }

    {
        loopback_http_server server;
        thread server_thread([&server] {
            try {
                tcp_socket sock = server.accept();
                read_request_head(sock);
                sock.close();
            } catch (const exception&) {
            }
        });
        http_client client(ctx_, cfg);
        const auto response = client.get(server.base_url());
        server_thread.join();
        EXPECT_EQ(http_client_error::receive, response.error);
    }
}
