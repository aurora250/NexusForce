#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_metrics.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <helper/utils.hpp>
#include <helper/valgrind.hpp>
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
        if (!socket.connect(endpoint.value(), neforce::test::slow_timeout(milliseconds{3000}))) {
            return {};
        }
        socket.set_receive_timeout(neforce::test::slow_timeout(milliseconds{10000}));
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

    string raw_http_read_until(const ports port, const string_view request, const string_view marker,
                               const milliseconds timeout = milliseconds{3000}) {
        tcp_socket socket;
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value()) {
            return {};
        }
        if (!socket.connect(endpoint.value(), milliseconds{3000})) {
            return {};
        }
        socket.set_receive_timeout(timeout);
        socket.send_all(memory_view<const char>(request.data(), request.size()));
        string response;
        char buffer[4096];
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline && response.find(marker) == string::npos) {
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

    string raw_http_exchange_parts(const ports port, const string_view first, const string_view second) {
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
        socket.send_all(memory_view<const char>(first.data(), first.size()));
        this_thread::sleep_for_ms(30);
        socket.send_all(memory_view<const char>(second.data(), second.size()));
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

    string raw_http_upgrade_read(const ports port, const string_view request, tcp_socket& socket,
                                 const milliseconds timeout = milliseconds{3000}) {
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value()) {
            return {};
        }
        if (!socket.connect(endpoint.value(), milliseconds{3000})) {
            return {};
        }
        socket.set_receive_timeout(timeout);
        socket.send_all(memory_view<const char>(request.data(), request.size()));
        string response;
        char buffer[4096];
        const auto deadline = steady_clock::now() + timeout;
        while (steady_clock::now() < deadline) {
            try {
                const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                if (received <= 0) {
                    break;
                }
                response.append(buffer, static_cast<size_t>(received));
            } catch (...) {
                break;
            }
            const size_t header_end = response.find("\r\n\r\n");
            if (header_end != string::npos && response.size() >= header_end + 12) {
                break;
            }
        }
        return response;
    }

    struct h2c_test_client {
        tcp_socket socket;
        byte_vector pending;
        string response_header;

        bool upgrade(const ports port, const string_view request, const milliseconds timeout = milliseconds{3000}) {
            socket.open(ip_family::inet4);
            const auto endpoint = ip_address::parse("127.0.0.1", port);
            if (!endpoint.has_value()) {
                return false;
            }
            if (!socket.connect(endpoint.value(), milliseconds{3000})) {
                return false;
            }
            socket.set_receive_timeout(timeout);
            socket.send_all(memory_view<const char>(request.data(), request.size()));
            string raw;
            char buffer[4096];
            const auto deadline = steady_clock::now() + timeout;
            while (raw.find("\r\n\r\n") == string::npos && steady_clock::now() < deadline) {
                try {
                    const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                    if (received <= 0) {
                        break;
                    }
                    raw.append(buffer, static_cast<size_t>(received));
                } catch (...) {
                    break;
                }
            }
            const size_t header_end = raw.find("\r\n\r\n");
            if (header_end == string::npos) {
                return false;
            }
            response_header = raw.substr(0, header_end + 4);
            for (size_t i = header_end + 4; i < raw.size(); ++i) {
                pending.push_back(static_cast<byte_t>(raw[i]));
            }
            return response_header.starts_with("HTTP/1.1 101");
        }

        bool upgrade(const ports port, const string& request, const milliseconds timeout = milliseconds{3000}) {
            return upgrade(port, request.view(), timeout);
        }

        size_t frame_count() const {
            size_t offset = 0;
            size_t count = 0;
            while (pending.size() - offset >= 9) {
                const size_t length = (static_cast<size_t>(pending[offset]) << 16) |
                                      (static_cast<size_t>(pending[offset + 1]) << 8) |
                                      static_cast<size_t>(pending[offset + 2]);
                if (pending.size() - offset < 9 + length) {
                    break;
                }
                offset += 9 + length;
                ++count;
            }
            return count;
        }

        vector<neforce::test::decoded_frame> take_frames() {
            vector<neforce::test::decoded_frame> frames;
            size_t offset = 0;
            while (pending.size() - offset >= 9) {
                const size_t length = (static_cast<size_t>(pending[offset]) << 16) |
                                      (static_cast<size_t>(pending[offset + 1]) << 8) |
                                      static_cast<size_t>(pending[offset + 2]);
                if (pending.size() - offset < 9 + length) {
                    break;
                }
                neforce::test::decoded_frame frame;
                frame.type = static_cast<http2_frame_type>(pending[offset + 3]);
                frame.flags = static_cast<http2_flag>(pending[offset + 4]);
                frame.stream_id = (static_cast<uint32_t>(pending[offset + 5] & 0x7F) << 24) |
                                  (static_cast<uint32_t>(pending[offset + 6]) << 16) |
                                  (static_cast<uint32_t>(pending[offset + 7]) << 8) |
                                  static_cast<uint32_t>(pending[offset + 8]);
                frame.payload.assign(pending.begin() + static_cast<ptrdiff_t>(offset + 9),
                                     pending.begin() + static_cast<ptrdiff_t>(offset + 9 + length));
                frames.push_back(move(frame));
                offset += 9 + length;
            }
            if (offset > 0) {
                pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(offset));
            }
            return frames;
        }

        void send(const byte_vector& bytes) {
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        void send(const string_view bytes) { socket.send_all(memory_view<const char>(bytes.data(), bytes.size())); }

        vector<neforce::test::decoded_frame> read_frames(const size_t count,
                                                         const milliseconds timeout = milliseconds{3000}) {
            socket.set_receive_timeout(timeout);
            const auto deadline = steady_clock::now() + timeout;
            while (frame_count() < count && steady_clock::now() < deadline) {
                char buffer[4096];
                try {
                    const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                    if (received <= 0) {
                        break;
                    }
                    pending.reserve(pending.size() + static_cast<size_t>(received));
                    for (ssize_t i = 0; i < received; ++i) {
                        pending.push_back(static_cast<byte_t>(buffer[i]));
                    }
                } catch (...) {
                    break;
                }
            }
            return take_frames();
        }
    };

    string h2c_upgrade_request(const string_view method, const string_view path, const string_view body = {}) {
        string request(method);
        request += " ";
        request += path;
        request += " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade, HTTP2-Settings\r\nUpgrade: h2c\r\n"
                   "HTTP2-Settings: AAMAAABkAAQAAP__\r\n";
        if (!body.empty()) {
            request += "Content-Length: ";
            request += to_string(body.size());
            request += "\r\n";
        }
        request += "\r\n";
        request += body;
        return request;
    }

    const neforce::test::decoded_frame* h2c_find_frame(const vector<neforce::test::decoded_frame>& frames,
                                                       const http2_frame_type type, const uint32_t stream_id) {
        for (const auto& frame: frames) {
            if (frame.type == type && frame.stream_id == stream_id) {
                return &frame;
            }
        }
        return nullptr;
    }

    string h2c_header_value(const neforce::test::decoded_frame& frame, const string_view name) {
        hpack_decoder decoder;
        const auto fields = decoder.decode(frame.payload.data(), frame.payload.size());
        for (const auto& field: fields) {
            if (field.name.view() == name) {
                return field.value;
            }
        }
        return {};
    }

    string h2c_data_payload(const vector<neforce::test::decoded_frame>& frames, const uint32_t stream_id) {
        string result;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data && frame.stream_id == stream_id && !frame.payload.empty()) {
                result.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
            }
        }
        return result;
    }

    uint32_t h2c_goaway_code(const neforce::test::decoded_frame& frame) {
        if (frame.payload.size() < 8) {
            return 0xFFFFFFFFu;
        }
        return (static_cast<uint32_t>(frame.payload[4]) << 24) | (static_cast<uint32_t>(frame.payload[5]) << 16) |
               (static_cast<uint32_t>(frame.payload[6]) << 8) | static_cast<uint32_t>(frame.payload[7]);
    }

    bool wait_for_active_connections(http_server& server, const size_t expected, const int iterations = 400) {
        for (int i = 0; i < iterations && server.active_connections() != expected; ++i) {
            this_thread::sleep_for_ms(5);
        }
        return server.active_connections() == expected;
    }

    struct tcp_echo_server {
        tcp_acceptor acceptor;
        thread worker;
        atomic<bool> stopping{false};
        ports port;

        tcp_echo_server() {
            acceptor.open(ip_address::parse("127.0.0.1", ports{0}).value());
            port = acceptor.local_endpoint().value().port();
            acceptor.set_nonblocking(true);
            worker = thread([this] { run(); });
        }

        ~tcp_echo_server() {
            stopping = true;
            if (worker.joinable()) {
                worker.join();
            }
            acceptor.close();
        }

        void run() {
            while (!stopping.load()) {
                try {
                    auto accepted = acceptor.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for_ms(2);
                        continue;
                    }
                    tcp_socket peer = move(*accepted);
                    static_cast<void>(peer.set_receive_timeout(milliseconds{1000}));
                    char buffer[1024];
                    for (;;) {
                        try {
                            const ssize_t received = peer.receive(memory_view<char>(buffer, sizeof(buffer)));
                            if (received <= 0) {
                                break;
                            }
                            peer.send_all(memory_view<const char>(buffer, static_cast<size_t>(received)));
                        } catch (...) {
                            break;
                        }
                    }
                    peer.close();
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    this_thread::sleep_for_ms(2);
                }
            }
        }
    };

    class test_http_filter final : public http_filter {
    public:
        test_http_filter(atomic<int>* core, atomic<int>* post, const bool reject, const bool set_status) :
        core_(core),
        post_(post),
        reject_(reject),
        set_status_(set_status) {}

        bool pre_filter(http_request&, http_response& response) override {
            if (set_status_) {
                response.status = http_status::forbidden;
                response.status_message = "Forbidden";
            }
            return !reject_;
        }

        void do_filter(http_request&, http_response& response) override {
            core_->fetch_add(1);
            response.set_header("X-Filter", "core");
        }

        void post_filter(http_request&, http_response&) override { post_->fetch_add(1); }

    private:
        atomic<int>* core_;
        atomic<int>* post_;
        bool reject_;
        bool set_status_;
    };

    class throwing_session_store final : public session_store {
    public:
        optional<http_session> load(const string&) override { return none; }
        void save(const http_session&) override { NEFORCE_THROW_EXCEPTION(value_exception("session save failed")); }
        void remove(const string&) override {}
        string regenerate(const string&, http_session&) override { return {}; }
        bool exists(const string&) const override { return false; }
        void cleanup() override {}
        size_t count() const override { return 0; }
    };

    string raw_http_exchange_eof(const ports port, const string_view request,
                                 const milliseconds read_timeout = milliseconds{5000}) {
        tcp_socket socket;
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value()) {
            return {};
        }
        if (!socket.connect(endpoint.value(), milliseconds{3000})) {
            return {};
        }
        socket.set_receive_timeout(read_timeout);
        socket.send_all(memory_view<const char>(request.data(), request.size()));
        static_cast<void>(socket.shutdown_send());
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

    class failing_load_session_store final : public session_store {
    public:
        optional<http_session> load(const string&) override {
            NEFORCE_THROW_EXCEPTION(session_store_exception("redis backend down"));
        }
        void save(const http_session&) override {}
        void remove(const string&) override {}
        string regenerate(const string&, http_session&) override { return {}; }
        bool exists(const string&) const override { return false; }
        void cleanup() override {}
        size_t count() const override { return 0; }
    };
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
        client_context.set_revocation_policy(ssl_revocation_policy::best_effort);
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
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    server.router().get("/stop", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const ports test_port = server.port();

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
    config.accept_timeout = neforce::test::slow_timeout(milliseconds(500));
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
    options.connect_timeout = neforce::test::slow_timeout(milliseconds(1500));
    options.receive_timeout = neforce::test::slow_timeout(milliseconds(1500));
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
    EXPECT_TRUE(server.start());
    EXPECT_TRUE(server.server()->is_running());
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
            const auto deadline = steady_clock::now() + neforce::test::slow_timeout(milliseconds(1500));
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
    config.accept_timeout = neforce::test::slow_timeout(milliseconds(500));
    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config options;
    options.preferred = http_client::protocol_preference::http3;
    options.fallback_to_http1 = false;
    options.verify_ssl = false;
    options.connect_timeout = neforce::test::slow_timeout(milliseconds(5000));
    options.send_timeout = neforce::test::slow_timeout(milliseconds(5000));
    options.receive_timeout = neforce::test::slow_timeout(milliseconds(3000));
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


class HttpSessionManagerCoverageTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpSessionManagerCoverageTest, UnknownLookupWithoutCreateReturnsNull) {
    http_server::session_manager manager;
    EXPECT_FALSE(static_cast<bool>(manager.acquire_session("missing", false)));
    EXPECT_EQ(manager.get_session("missing", false), nullptr);
    EXPECT_FALSE(manager.session_exists("missing"));
    EXPECT_EQ(manager.session_count(), 0u);
}

TEST_F(HttpSessionManagerCoverageTest, InvalidSessionIsReplacedWithFreshId) {
    vector<session_event> events;
    mutex events_mutex;
    http_server::session_manager manager;
    manager.set_event_handler([&](const session_event& event) {
        lock<mutex> lk(events_mutex);
        events.push_back(event);
    });

    const auto original = manager.acquire_session("", true);
    ASSERT_TRUE(original != nullptr);
    const string old_id = original->session_id();
    ASSERT_FALSE(old_id.empty());
    original->invalidate();

    const auto replacement = manager.acquire_session(old_id, true);
    ASSERT_TRUE(replacement != nullptr);
    EXPECT_NE(replacement->session_id(), old_id);
    EXPECT_EQ(manager.session_count(), 1u);
    EXPECT_FALSE(manager.session_exists(old_id));
    EXPECT_TRUE(manager.session_exists(replacement->session_id()));

    bool saw_invalidated = false;
    const auto deadline = steady_clock::now() + milliseconds{2000};
    for (;;) {
        {
            lock<mutex> lk(events_mutex);
            for (const auto& event: events) {
                if (event.type == session_event_type::invalidated) {
                    saw_invalidated = true;
                    EXPECT_EQ(event.session_id, old_id);
                    EXPECT_TRUE(event.reason == "replaced invalid session" || event.reason == "invalidated");
                }
            }
        }
        if (saw_invalidated || steady_clock::now() >= deadline) {
            break;
        }
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(saw_invalidated);
}

TEST_F(HttpSessionManagerCoverageTest, RegenerateSessionRejectsUnregisteredAndEmptyIds) {
    http_server::session_manager manager;

    http_session empty_id;
    EXPECT_TRUE(manager.regenerate_session(empty_id).empty());

    http_session detached;
    detached.id = "detached-id";
    EXPECT_TRUE(manager.regenerate_session(detached).empty());
    EXPECT_EQ(detached.id, "detached-id");
}

TEST_F(HttpSessionManagerCoverageTest, RegenerateSessionRotatesIdAndPreservesData) {
    http_server::session_manager manager;
    const auto created = manager.acquire_session("", true);
    ASSERT_TRUE(created != nullptr);
    http_session* live = created.get();
    live->set("k", "v");
    const string old_id = live->session_id();

    const string new_id = manager.regenerate_session(*live);
    EXPECT_FALSE(new_id.empty());
    EXPECT_NE(new_id, old_id);
    EXPECT_EQ(live->session_id(), new_id);
    EXPECT_EQ(live->get("k"), "v");
    EXPECT_FALSE(manager.session_exists(old_id));
    EXPECT_TRUE(manager.session_exists(new_id));
    EXPECT_EQ(manager.session_count(), 1u);
}

TEST_F(HttpSessionManagerCoverageTest, EventHandlerAccessorReflectsInstalledHandler) {
    http_server::session_manager manager;
    EXPECT_FALSE(static_cast<bool>(manager.event_handler()));
    manager.set_event_handler([](const session_event&) {});
    EXPECT_TRUE(static_cast<bool>(manager.event_handler()));
    manager.set_event_handler(session_event_handler{});
    EXPECT_FALSE(static_cast<bool>(manager.event_handler()));
}

TEST_F(HttpServerCoreTest, SessionApiCreatesRegeneratesAndExposesAccessors) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_request request;
    EXPECT_EQ(server.get_session(request, false), nullptr);

    http_session* session = server.get_session(request, true);
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(request.session.materialized(), session);
    EXPECT_TRUE(request.session.created());
    const string old_id = session->session_id();
    ASSERT_FALSE(old_id.empty());

    const string new_id = server.regenerate_session(request);
    EXPECT_FALSE(new_id.empty());
    EXPECT_NE(new_id, old_id);
    EXPECT_EQ(session->session_id(), new_id);

    http_request unscoped;
    EXPECT_TRUE(server.regenerate_session(unscoped).empty());

    auto store = make_unique<memory_session_store>();
    auto* store_ptr = store.get();
    EXPECT_EQ(server.session_store(), nullptr);
    server.set_session_store(move(store));
    EXPECT_EQ(server.session_store(), store_ptr);
    server.set_session_event_handler([](const session_event&) {});
    EXPECT_TRUE(static_cast<bool>(store_ptr->event_handler()));

    server.set_cookie_name(http_cookie_name{"SID"});
    EXPECT_EQ(server.cookie_name().cookie_name(), "SID");
    EXPECT_FALSE(server.metrics_endpoint_enabled());
    EXPECT_TRUE(server.enable_metrics_endpoint("/prom"));
    EXPECT_TRUE(server.metrics_endpoint_enabled());
    EXPECT_FALSE(server.http3_running());
    EXPECT_FALSE(server.disable_http3());
    EXPECT_FALSE(server.load_certificate(path("missing.crt"), path("missing.key")));
}

TEST_F(HttpServerCoreTest, ForwardLoopStopsAtLimitWithInternalServerError) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/loop", [](http_request&, http_response& response) { response.forward_path = "/loop"; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /loop HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 500"));
    EXPECT_TRUE(response.contains("Too many forwards"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ParsesUrlencodedAndMultipartFormData) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/params", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        string out(request.parameter("q"));
        out += "|";
        const auto a = request.form_data.find(string("a"));
        const auto b = request.form_data.find(string("b"));
        if (a != request.form_data.end()) {
            out += a->second;
        }
        out += "|";
        if (b != request.form_data.end()) {
            out += b->second;
        }
        response.body = out;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string encoded_body = "a=hello+world&b=2";
    string encoded_request = "POST /params?q=1 HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                             "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    encoded_request += to_string(encoded_body.size());
    encoded_request += "\r\nConnection: close\r\n\r\n";
    encoded_request += encoded_body;
    const string encoded_response = raw_http_exchange(port, encoded_request.view());
    EXPECT_TRUE(encoded_response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(encoded_response.ends_with("\r\n\r\n1|hello world|2"));

    const string multipart_body = "--XBOUNDARY\r\n"
                                  "Content-Disposition: form-data; name=\"a\"\r\n"
                                  "\r\n"
                                  "valueA\r\n"
                                  "--XBOUNDARY\r\n"
                                  "Content-Disposition: form-data; name=\"file\"; filename=\"f.txt\"\r\n"
                                  "Content-Type: text/plain\r\n"
                                  "\r\n"
                                  "file-data\r\n"
                                  "--XBOUNDARY--\r\n";
    string multipart_request = "POST /params?q=1 HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                               "Content-Type: multipart/form-data; boundary=XBOUNDARY\r\nContent-Length: ";
    multipart_request += to_string(multipart_body.size());
    multipart_request += "\r\nConnection: close\r\n\r\n";
    multipart_request += multipart_body;
    const string multipart_response = raw_http_exchange(port, multipart_request.view());
    EXPECT_TRUE(multipart_response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(multipart_response.ends_with("\r\n\r\n1|valueA|"));

    const string malformed_response =
            raw_http_exchange(port, "POST /params HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: multipart/form-data\r\n"
                                    "Content-Length: 1\r\nConnection: close\r\n\r\nx");
    EXPECT_TRUE(malformed_response.starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ChunkedTrailersAreExposedToHandlers) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/trailers", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body + "|";
        const auto trailer = request.trailers.find(string("X-Sum"));
        if (trailer != request.trailers.end()) {
            response.body += trailer->second;
        }
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "POST /trailers HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                                                    "3\r\nabc\r\n0\r\nX-Sum: 42\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(response.ends_with("\r\n\r\nabc|42"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ChunkedFramingErrorsAreRejected) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const vector<string> bodies = {string("\r\n"),
                                   string("zz\r\n"),
                                   string("ffffffffffffffff0\r\n"),
                                   string("1\r\naXX"),
                                   string("0\r\nContent-Length: 1\r\n\r\n"),
                                   string("0\r\nBadHeader\r\n\r\n"),
                                   string("0\r\nX-Test: a"
                                          "\x01"
                                          "b\r\n\r\n")};
    for (size_t i = 0; i < bodies.size(); ++i) {
        string request = "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                         "Connection: close\r\n\r\n";
        request += bodies[i];
        const string response = raw_http_exchange(port, request.view());
        EXPECT_TRUE(response.starts_with("HTTP/1.1 400")) << "case " << i;
    }
    server.stop();
}

TEST_F(HttpServerCoreTest, ExpectContinueWithOversizedBodyReturns413Before100) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_body_size = byte_size{4};
    server.router().post("/upload", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Expect: 100-continue\r\nContent-Length: 5\r\n"
                                                    "Connection: close\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 413"));
    EXPECT_EQ(response.find("100 Continue"), string::npos);
    server.stop();
}

TEST_F(HttpServerCoreTest, DuplicateContentLengthAgreementAndConflicts) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string accepted = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Content-Length: 3\r\nContent-Length: 3\r\n"
                                                    "Connection: close\r\n\r\nabc");
    EXPECT_TRUE(accepted.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(accepted.ends_with("\r\n\r\nabc"));

    const string conflict = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Content-Length: 3\r\nContent-Length: 4\r\n"
                                                    "Connection: close\r\n\r\n");
    EXPECT_TRUE(conflict.starts_with("HTTP/1.1 400"));

    const string malformed = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                     "Content-Length: 3\r\nContent-Length: abc\r\n"
                                                     "Connection: close\r\n\r\nabc");
    EXPECT_TRUE(malformed.starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(HttpServerCoreTest, InvalidTargetsAreRejectedWithMatchingStatus) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    string long_target(8193, 'a');
    long_target[0] = '/';
    string long_request = "GET ";
    long_request += long_target;
    long_request += " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    EXPECT_TRUE(raw_http_exchange(port, long_request.view()).starts_with("HTTP/1.1 414"));
    EXPECT_TRUE(raw_http_exchange(port, "GET /a/../b HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
                        .starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(raw_http_exchange(port, "GET /a%ZZ HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
                        .starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(HttpServerCoreTest, KeepAliveLimitStopsProcessingPipelinedRequests) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_keep_alive_requests = 1;
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                                    "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_EQ(count_occurrences(response, "HTTP/1.1 200"), 1u);
    EXPECT_EQ(count_occurrences(response, "hello"), 1u);
    server.stop();
}

TEST_F(HttpServerCoreTest, MaxConnectionsPerIpRejectsExcessConnection) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 2);
    server.max_connections_per_ip = 1;
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket first;
    first.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(first.connect(endpoint.value(), milliseconds{3000}));
    first.set_receive_timeout(milliseconds{2000});
    const string first_request = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    first.send_all(memory_view<const char>(first_request.data(), first_request.size()));
    char buffer[1024] = {};
    const ssize_t first_read = first.receive(memory_view<char>(buffer, sizeof(buffer)));
    ASSERT_GT(first_read, 0);
    EXPECT_TRUE(string(buffer, static_cast<size_t>(first_read)).contains("HTTP/1.1 200"));

    tcp_socket second;
    second.open(ip_family::inet4);
    ASSERT_TRUE(second.connect(endpoint.value(), milliseconds{3000}));
    second.set_receive_timeout(milliseconds{2000});
    const string second_request = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    second.send_all(memory_view<const char>(second_request.data(), second_request.size()));
    bool rejected = false;
    try {
        rejected = second.receive(memory_view<char>(buffer, sizeof(buffer))) <= 0;
    } catch (...) {
        rejected = true;
    }
    EXPECT_TRUE(rejected);
    server.stop();
    first.close();
    second.close();
}

class Http1AsyncCoverageTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http1AsyncCoverageTest, RejectsConnectAndUpgradeWithNotImplemented) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string connect = raw_http_exchange(port, "CONNECT 127.0.0.1:9 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    EXPECT_TRUE(connect.starts_with("HTTP/1.1 501"));
    const string upgrade = raw_http_exchange(
            port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n");
    EXPECT_TRUE(upgrade.starts_with("HTTP/1.1 501"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, MalformedRequestClosesWithBadRequest) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "BAD\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, RawResponseIsSentVerbatimAndCloses) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().get("/raw", [](http_request&, http_response& response) {
        response.raw_response = "HTTP/1.1 204 No Content\r\nX-Raw: 1\r\nConnection: close\r\n\r\n";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "GET /raw HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Connection: close\r\n\r\n");
    EXPECT_EQ(response, "HTTP/1.1 204 No Content\r\nX-Raw: 1\r\nConnection: close\r\n\r\n");
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, Http10KeepAliveAddsConnectionHeader) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_read_until(
            port, "GET /ok HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n", "\r\n\r\nok");
    EXPECT_TRUE(response.starts_with("HTTP/1.0 200 OK\r\n"));
    EXPECT_TRUE(response.contains("Connection: keep-alive\r\n"));
    EXPECT_TRUE(response.contains("Content-Length: 2\r\n"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, StreamingProducerFailureClosesWithoutTerminator) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().get("/stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer write) {
            static_cast<void>(write("partial"));
            NEFORCE_THROW_EXCEPTION(value_exception("producer failed"));
        };
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "GET /stream HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Connection: close\r\n\r\n");
    EXPECT_TRUE(response.contains("Transfer-Encoding: chunked\r\n"));
    EXPECT_TRUE(response.contains("7\r\npartial\r\n"));
    EXPECT_EQ(response.find("0\r\n\r\n"), string::npos);
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, KeepAliveLimitClosesAfterConfiguredRequests) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.max_keep_alive_requests = 1;
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                                    "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_EQ(count_occurrences(response, "HTTP/1.1 200"), 1u);
    EXPECT_EQ(count_occurrences(response, "hello"), 1u);
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, ProcessesChunkedTrailersAndFixedLengthBodies) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body + "|";
        const auto trailer = request.trailers.find(string("X-Sum"));
        if (trailer != request.trailers.end()) {
            response.body += trailer->second;
        }
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string chunked = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                   "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                                                   "3\r\nabc\r\n0\r\nX-Sum: 42\r\n\r\n");
    EXPECT_TRUE(chunked.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(chunked.ends_with("\r\n\r\nabc|42"));

    const string empty_chunked = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                         "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                                                         "0\r\n\r\n");
    EXPECT_TRUE(empty_chunked.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(empty_chunked.ends_with("\r\n\r\n|"));

    const string fixed = raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                 "Content-Length: 5\r\nConnection: close\r\n\r\nhello");
    EXPECT_TRUE(fixed.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(fixed.ends_with("\r\n\r\nhello|"));
    server.stop();
}

class HttpServerUpgradeCoverageTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpServerUpgradeCoverageTest, UnsupportedUpgradeReturnsNotImplemented) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string rejected = raw_http_exchange(
            port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: custom\r\n\r\n");
    EXPECT_TRUE(rejected.starts_with("HTTP/1.1 501"));
    EXPECT_TRUE(rejected.contains("Unsupported upgrade protocol"));

    const string ignored = raw_http_exchange(
            port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nUpgrade: custom\r\n\r\n");
    EXPECT_TRUE(ignored.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(ignored.ends_with("ok"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, DecliningUpgradeHandlerFallsThrough) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<bool> called{false};
    server.set_upgrade_handler("custom", [&](http_request&, tcp_socket*) {
        called = true;
        return false;
    });
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(
            port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade, close\r\nUpgrade: custom\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(response.ends_with("ok"));
    EXPECT_TRUE(called);
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeRequiresValidSettings) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string missing =
            raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n\r\n");
    EXPECT_TRUE(missing.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(missing.contains("Missing HTTP2-Settings"));

    const string invalid =
            raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n"
                                    "HTTP2-Settings: A\r\n\r\n");
    EXPECT_TRUE(invalid.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(invalid.contains("Invalid HTTP2-Settings"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketHandshakeRejectsInvalidRequests) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string wrong_method = raw_http_exchange(
            port, "POST /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n");
    EXPECT_TRUE(wrong_method.starts_with("HTTP/1.1 400"));

    const string wrong_version = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 12\r\n\r\n");
    EXPECT_TRUE(wrong_version.starts_with("HTTP/1.1 426"));
    EXPECT_TRUE(wrong_version.contains("Sec-WebSocket-Version: 13\r\n"));

    const string missing_key = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\n\r\n");
    EXPECT_TRUE(missing_key.starts_with("HTTP/1.1 400"));

    const string invalid_key = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: YWJj\r\n\r\n");
    EXPECT_TRUE(invalid_key.starts_with("HTTP/1.1 400"));

    const string unknown_route = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    EXPECT_TRUE(unknown_route.starts_with("HTTP/1.1 404"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketUpgradeNegotiatesAcceptAndSubprotocol) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> upgrades{0};
    server.websocket().route("/ws", [&](websocket_server::session_ptr) { upgrades.fetch_add(1); });
    server.websocket().set_subprotocol_selector([](const vector<string>& requested) {
        for (const auto& protocol: requested) {
            if (protocol == "chat") {
                return string("chat");
            }
        }
        return string();
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_read_until(
            port,
            "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket\r\n"
            "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Protocol: chat, superchat\r\n\r\n",
            "\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
    EXPECT_TRUE(response.contains("Upgrade: websocket\r\n"));
    EXPECT_TRUE(response.contains("Connection: Upgrade\r\n"));
    EXPECT_TRUE(response.contains("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"));
    EXPECT_TRUE(response.contains("Sec-WebSocket-Protocol: chat\r\n"));
    for (int i = 0; i < 200 && upgrades.load() == 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(upgrades.load(), 1);
    for (int i = 0; i < 200 && server.websocket().session_count() != 0; ++i) {
        server.websocket().sweep_sessions();
        this_thread::sleep_for_ms(5);
    }
    server.websocket().stop();
    server.stop();
}

class HttpServerConnectCoverageTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpServerConnectCoverageTest, RejectsMalformedTargetAndDisallowedPeer) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    for (const auto& target:
         {string("example.com"), string("example.com:0"), string("example.com:65536"), string("example.com:abc")}) {
        string request = "CONNECT ";
        request += target;
        request += " HTTP/1.1\r\nHost: example.com\r\n\r\n";
        const string response = raw_http_exchange(port, request.view());
        EXPECT_TRUE(response.starts_with("HTTP/1.1 400")) << target.data();
    }

    EXPECT_TRUE(raw_http_exchange(port, "CONNECT 127.0.0.1:9 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
                        .starts_with("HTTP/1.1 403"));
    EXPECT_TRUE(raw_http_exchange(port, "CONNECT [::1]:443 HTTP/1.1\r\nHost: example.com\r\n\r\n")
                        .starts_with("HTTP/1.1 403"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, AllowlistIgnoresMalformedEntries) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    server.connect_allowlist = {"", "127.0.0.1:not-a-port", "[::1]:bad", "[:bad", "plain-host"};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(port, "CONNECT 127.0.0.1:9 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 403"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, AllowedUnreachableTargetReturnsBadGateway) {
    const ports closed_target = reserve_loopback_port();
    ASSERT_NE(closed_target.value(), 0u);
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    if (port.value() == closed_target.value()) {
        GTEST_SKIP() << "loopback port reservation reused the same port";
    }
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    server.connect_allowlist = {"127.0.0.1:" + to_string(closed_target.value())};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string target = "127.0.0.1:" + to_string(closed_target.value());
    const string request = "CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n\r\n";
    const string response = raw_http_exchange(port, request.view());
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502"));
    server.stop();
}

TEST(HttpServerHttp3ValidationCoverageTest, EnableHttp3RejectsInvalidConfiguration) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    config.certificate_pem = "cert";
    config.private_key_pem = "key";

    EXPECT_THROW(static_cast<void>(server.enable_http3(http_server::http3_server_config{})), value_exception);
    auto missing_trust = config;
    missing_trust.verify_client = true;
    EXPECT_THROW(static_cast<void>(server.enable_http3(missing_trust)), value_exception);

    auto bad_connections = config;
    bad_connections.max_connections = 0;
    EXPECT_THROW(static_cast<void>(server.enable_http3(bad_connections)), value_exception);
    auto bad_timeout = config;
    bad_timeout.accept_timeout = milliseconds{0};
    EXPECT_THROW(static_cast<void>(server.enable_http3(bad_timeout)), value_exception);
    auto bad_workers = config;
    bad_workers.response_workers = 0;
    EXPECT_THROW(static_cast<void>(server.enable_http3(bad_workers)), value_exception);
    auto bad_pending = config;
    bad_pending.max_pending_requests = 0;
    EXPECT_THROW(static_cast<void>(server.enable_http3(bad_pending)), value_exception);
    auto bad_bytes = config;
    bad_bytes.max_pending_bytes = byte_size{0};
    EXPECT_THROW(static_cast<void>(server.enable_http3(bad_bytes)), value_exception);

    EXPECT_FALSE(server.http3_running());
    EXPECT_FALSE(server.disable_http3());
}

TEST_F(HttpServerCoreTest, ExpectHeaderComparisonAndContinueVariants) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string rejected = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: 100-CONTINUX\r\nContent-Length: 1\r\n"
                  "Connection: close\r\n\r\nx");
    EXPECT_TRUE(rejected.starts_with("HTTP/1.1 417"));

    const string accepted = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: 100-CONTINUE\r\nContent-Length: 1\r\n"
                  "Connection: close\r\n\r\nx");
    EXPECT_TRUE(accepted.contains("HTTP/1.1 100 Continue"));
    EXPECT_TRUE(accepted.ends_with("\r\n\r\nx"));

    const string http10 = raw_http_exchange(
            port, "POST /echo HTTP/1.0\r\nHost: 127.0.0.1\r\nExpect: 100-continue\r\nContent-Length: 1\r\n"
                  "Connection: close\r\n\r\nx");
    EXPECT_FALSE(http10.contains("100 Continue"));
    EXPECT_TRUE(http10.ends_with("\r\n\r\nx"));

    const string bodyless = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: 100-continue\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(bodyless.contains("HTTP/1.1 100 Continue"));
    EXPECT_TRUE(bodyless.contains("HTTP/1.1 200"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ReadsRequestBodiesAcrossMultipleReceives) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string fixed = raw_http_exchange_parts(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 6\r\nConnection: close\r\n\r\nabc", "def");
    EXPECT_TRUE(fixed.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(fixed.ends_with("\r\n\r\nabcdef"));

    const string chunked = raw_http_exchange_parts(
            port,
            "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
            "A;ext=1\r\n0123456789\r\n",
            "0\r\n\r\n");
    EXPECT_TRUE(chunked.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(chunked.ends_with("\r\n\r\n0123456789"));

    const string lower_hex = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                  "a\r\nabcdefghij\r\n0\r\n\r\n");
    EXPECT_TRUE(lower_hex.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(lower_hex.ends_with("\r\n\r\nabcdefghij"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ChunkedBodyExceedingLimitIsRejected) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_body_size = byte_size{4};
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string single = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                  "5\r\nhello\r\n0\r\n\r\n");
    EXPECT_TRUE(single.starts_with("HTTP/1.1 400"));

    const string cumulative = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                  "2\r\nab\r\n3\r\ncde\r\n0\r\n\r\n");
    EXPECT_TRUE(cumulative.starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ChunkedTrailerValidationRejectsReservedAndMalformedFields) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const vector<string> trailers = {"Content-Length: 1", "Transfer-Encoding: x", "Host: x",
                                     "Trailer: x",        "Connection: x",        "TE: trailers",
                                     "Upgrade: x",        "Authorization: x",     "Proxy-Authorization: x",
                                     "Cookie: a=1",       "Set-Cookie: a=1",      ": value",
                                     "Bad Name: v"};
    for (const auto& trailer: trailers) {
        string request = "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                         "Connection: close\r\n\r\n0\r\n";
        request += trailer;
        request += "\r\n\r\n";
        EXPECT_TRUE(raw_http_exchange(port, request.view()).starts_with("HTTP/1.1 400")) << trailer.data();
    }
    server.stop();
}

TEST_F(HttpServerCoreTest, OversizedChunkSizeLineTriggersPayloadTooLarge) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_header_size = byte_size{128};
    server.max_server_body_size = byte_size{1};
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    string body(1300, '0');
    body += "1\r\n";
    string request =
            "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
    request += body;
    EXPECT_TRUE(raw_http_exchange(port, request.view()).starts_with("HTTP/1.1 413"));
    server.stop();
}

TEST_F(HttpServerCoreTest, OversizedHeadersAreRejectedWithAndWithoutTerminator) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_header_size = byte_size{64};
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    string unterminated = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Long: ";
    unterminated += string(200, 'a');
    EXPECT_TRUE(raw_http_exchange(port, unterminated.view()).starts_with("HTTP/1.1 431"));

    string pipelined = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    pipelined += "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Long: ";
    pipelined += string(80, 'a');
    pipelined += "\r\n\r\n";
    EXPECT_TRUE(raw_http_exchange(port, pipelined.view()).starts_with("HTTP/1.1 431"));
    server.stop();
}

TEST_F(HttpServerCoreTest, PipelinedUnsupportedTransferEncodingFailsWith501) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    string request = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    request += "POST /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: gzip\r\nConnection: close\r\n\r\n";
    EXPECT_TRUE(raw_http_exchange(port, request.view()).starts_with("HTTP/1.1 501"));
    server.stop();
}

TEST_F(HttpServerCoreTest, PipelinedChunkedRequestIsBufferedUntilComplete) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const auto exchange = [&](const string& partial, const string& remainder) {
        tcp_socket socket;
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value() || !socket.connect(endpoint.value(), milliseconds{3000})) {
            return string();
        }
        socket.set_receive_timeout(milliseconds{5000});
        string request = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
        request += "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
        request += partial;
        socket.send_all(memory_view<const char>(request.data(), request.size()));
        string response;
        char buffer[4096];
        while (response.find("\r\n\r\nok") == string::npos) {
            const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            response.append(buffer, static_cast<size_t>(received));
        }
        socket.send_all(memory_view<const char>(remainder.data(), remainder.size()));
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
    };

    const string trailer_missing = exchange("2\r\nab\r\n0\r\nX-T: v\r\n", "\r\n");
    EXPECT_TRUE(trailer_missing.contains("HTTP/1.1 200"));
    EXPECT_TRUE(trailer_missing.ends_with("\r\n\r\nab"));

    const string last_chunk_missing = exchange("0\r\n", "\r\n");
    EXPECT_TRUE(last_chunk_missing.contains("HTTP/1.1 200"));

    const string body_incomplete = exchange("2\r\nab", "\r\n0\r\n\r\n");
    EXPECT_TRUE(body_incomplete.contains("HTTP/1.1 200"));
    EXPECT_TRUE(body_incomplete.ends_with("\r\n\r\nab"));
    server.stop();
}

TEST_F(HttpServerCoreTest, PipelinedHeadRequestSerializesHeaderOnly) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    const auto handler = [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    };
    server.router().get("/hello", handler);
    server.router().head("/hello", handler);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const auto exchange = [&](const string& first_method, const string& second_method) {
        string request = first_method + " /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
        request += second_method + " /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
        return raw_http_exchange(port, request.view());
    };

    const string head_then_get = exchange("HEAD", "GET");
    EXPECT_EQ(count_occurrences(head_then_get, "HTTP/1.1 200"), 2u);
    EXPECT_EQ(count_occurrences(head_then_get, "hello"), 1u);

    const string get_then_head = exchange("GET", "HEAD");
    EXPECT_EQ(count_occurrences(get_then_head, "HTTP/1.1 200"), 2u);
    EXPECT_EQ(count_occurrences(get_then_head, "hello"), 1u);
    server.stop();
}

TEST_F(HttpServerCoreTest, ZeroHeaderCountLimitDisablesHeaderCountCheck) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_header_count = 0;
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    string request = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    for (int i = 0; i < 10; ++i) {
        request += "X-Test-" + to_string(i) + ": value\r\n";
    }
    request += "Connection: close\r\n\r\n";
    EXPECT_TRUE(raw_http_exchange(port, request.view()).starts_with("HTTP/1.1 200"));
    server.stop();
}

TEST_F(HttpServerCoreTest, IncompleteBodiesTimeOutWithRequestTimeout) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.body_read_timeout = milliseconds{150};
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string fixed = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 5\r\nConnection: close\r\n\r\nab");
    EXPECT_TRUE(fixed.starts_with("HTTP/1.1 408"));

    const string chunked = raw_http_exchange(
            port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                  "3\r\nab");
    EXPECT_TRUE(chunked.starts_with("HTTP/1.1 408"));
    server.stop();
}

TEST_F(HttpServerCoreTest, RawResponseIsSentVerbatimInSyncMode) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/raw", [](http_request&, http_response& response) {
        response.raw_response = "HTTP/1.1 204 No Content\r\nX-Raw: yes\r\nConnection: close\r\n\r\n";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /raw HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_EQ(response, "HTTP/1.1 204 No Content\r\nX-Raw: yes\r\nConnection: close\r\n\r\n");
    server.stop();
}

TEST_F(HttpServerCoreTest, ChunkedResponseEncodesBodyAndTrailers) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/chunked", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.chunked_encoding = true;
        response.body = "abc";
        response.trailers["X-Sum"] = "7";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /chunked HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(response.contains("Transfer-Encoding: chunked\r\n"));
    EXPECT_TRUE(response.ends_with("\r\n\r\n3\r\nabc\r\n0\r\nX-Sum: 7\r\n\r\n"));
    server.stop();
}

TEST_F(HttpServerCoreTest, StreamingProducerFailuresDropConnectionWithoutTerminator) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/value-stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer write) {
            static_cast<void>(write("part"));
            NEFORCE_THROW_EXCEPTION(value_exception("producer failed"));
        };
    });
    server.router().get("/unknown-stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer write) {
            static_cast<void>(write("part"));
            throw 42;
        };
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string value =
            raw_http_exchange(port, "GET /value-stream HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(value.contains("Transfer-Encoding: chunked\r\n"));
    EXPECT_TRUE(value.contains("4\r\npart\r\n"));
    EXPECT_EQ(value.find("0\r\n\r\n"), string::npos);

    const string unknown =
            raw_http_exchange(port, "GET /unknown-stream HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(unknown.contains("4\r\npart\r\n"));
    EXPECT_EQ(unknown.find("0\r\n\r\n"), string::npos);
    server.stop();
}

TEST_F(HttpServerCoreTest, Http10StreamingResponseClosesConnection) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer write) {
            static_cast<void>(write("part1"));
            static_cast<void>(write("part2"));
        };
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /stream HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.0 200 OK\r\n"));
    EXPECT_TRUE(response.contains("Connection: close\r\n"));
    EXPECT_FALSE(response.contains("Transfer-Encoding"));
    EXPECT_TRUE(response.ends_with("\r\n\r\npart1part2"));
    server.stop();
}

TEST_F(HttpServerCoreTest, CloseAfterSendEndsKeepAliveLoop) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/close", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "bye";
        response.close_after_send = true;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket socket;
    socket.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(socket.connect(endpoint.value(), milliseconds{3000}));
    socket.set_receive_timeout(milliseconds{2000});
    const string request = "GET /close HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    socket.send_all(memory_view<const char>(request.data(), request.size()));
    string response;
    char buffer[1024];
    while (response.find("\r\n\r\nbye") == string::npos) {
        const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
        ASSERT_GT(received, 0);
        response.append(buffer, static_cast<size_t>(received));
    }
    const auto started = steady_clock::now();
    bool closed = false;
    try {
        closed = socket.receive(memory_view<char>(buffer, sizeof(buffer))) <= 0;
    } catch (...) {
        closed = true;
    }
    EXPECT_TRUE(closed);
    EXPECT_LT(time_cast<milliseconds>(steady_clock::now() - started).count(), 1000);
    socket.close();
    server.stop();
}

TEST_F(HttpServerCoreTest, PreBodyHandlerExceptionsBecomeServerErrors) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> mode{0};
    server.set_pre_body_handler([&](http_request&, http_response&) -> bool {
        if (mode.load() == 0) {
            NEFORCE_THROW_EXCEPTION(value_exception("pre-body failed"));
        }
        if (mode.load() == 1) {
            throw 42;
        }
        NEFORCE_THROW_EXCEPTION(http_exception("denied", http_status::forbidden));
        return true;
    });
    server.router().post("/upload", [](http_request&, http_response& response) { response.status = http_status::ok; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string request =
            "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 1\r\nConnection: close\r\n\r\nx";
    mode = 0;
    const string standard = raw_http_exchange(port, request.view());
    EXPECT_TRUE(standard.starts_with("HTTP/1.1 500"));
    EXPECT_TRUE(standard.contains("Internal Server Error"));

    mode = 1;
    const string unknown = raw_http_exchange(port, request.view());
    EXPECT_TRUE(unknown.starts_with("HTTP/1.1 500"));
    EXPECT_TRUE(unknown.contains("Unknown internal error"));

    mode = 2;
    EXPECT_TRUE(raw_http_exchange(port, request.view()).starts_with("HTTP/1.1 403"));
    server.stop();
}

TEST_F(HttpServerCoreTest, ServerSettersAndConstAccessors) {
    path certificate;
    path private_key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, private_key));
    ssl_context ctx(ssl_method::tls_server);
    ASSERT_TRUE(ctx.load_certificate(certificate, private_key));
    reactor ioc;
    http_server server(ports(0u), ioc, move(ctx), 1);
    server.set_session_cleanup_interval(seconds{30});
    server.set_max_sessions(7);
    server.set_upgrade_handler("proto", [](http_request&, tcp_socket*) { return false; });
    server.set_pre_body_handler(http_server::pre_body_handler{});
    EXPECT_TRUE(server.load_certificate(certificate, private_key));
    const http_server& view = server;
    EXPECT_EQ(&view.sni(), &server.sni());
    EXPECT_EQ(&view.router(), &server.router());
    EXPECT_EQ(&view.websocket(), &server.websocket());
    EXPECT_EQ(view.server(), server.server());
    EXPECT_TRUE(server.enable_metrics_endpoint("/metrics"));
    EXPECT_TRUE(server.metrics_endpoint_enabled());
}

TEST_F(HttpSessionManagerCoverageTest, EvictsOldestSessionWhenLimitReached) {
    vector<session_event> events;
    mutex events_mutex;
    http_server::session_manager manager;
    manager.set_event_handler([&](const session_event& event) {
        lock<mutex> lk(events_mutex);
        events.push_back(event);
    });
    manager.set_max_sessions(2);
    ASSERT_NE(manager.acquire_session("", true), nullptr);
    ASSERT_NE(manager.acquire_session("", true), nullptr);
    ASSERT_EQ(manager.sessions_.size(), 2u);
    auto first = manager.sessions_.begin();
    auto second = first;
    ++second;
    first->second->set_last_access(datetime::now());
    second->second->set_last_access(datetime::now() - 100);
    const string evicted_id = second->first;
    ASSERT_NE(manager.acquire_session("", true), nullptr);
    EXPECT_EQ(manager.session_count(), 2u);
    EXPECT_FALSE(manager.session_exists(evicted_id));
    bool saw_eviction = false;
    {
        lock<mutex> lk(events_mutex);
        for (const auto& event: events) {
            if (event.type == session_event_type::removed && event.session_id == evicted_id) {
                saw_eviction = event.reason == "max sessions eviction";
            }
        }
    }
    EXPECT_TRUE(saw_eviction);
}

TEST_F(HttpSessionManagerCoverageTest, CleanupRemovesExpiredAndInvalidatedSessions) {
    vector<session_event> events;
    mutex events_mutex;
    http_server::session_manager manager;
    manager.set_event_handler([&](const session_event& event) {
        lock<mutex> lk(events_mutex);
        events.push_back(event);
    });
    const auto expired = manager.acquire_session("", true);
    const auto invalid = manager.acquire_session("", true);
    const auto active = manager.acquire_session("", true);
    ASSERT_NE(expired, nullptr);
    ASSERT_NE(invalid, nullptr);
    ASSERT_NE(active, nullptr);
    expired->set_max_age(seconds{1});
    expired->set_last_access(datetime::now() - 100);
    invalid->invalidate();
    const string expired_id = expired->session_id();
    const string invalid_id = invalid->session_id();
    const string active_id = active->session_id();
    manager.cleanup_expired_sessions_now();
    EXPECT_EQ(manager.session_count(), 1u);
    EXPECT_TRUE(manager.session_exists(active_id));
    EXPECT_FALSE(manager.session_exists(expired_id));
    EXPECT_FALSE(manager.session_exists(invalid_id));
    bool saw_expired = false;
    bool saw_invalidated = false;
    const auto deadline = steady_clock::now() + milliseconds{2000};
    for (;;) {
        {
            lock<mutex> lk(events_mutex);
            for (const auto& event: events) {
                if (event.type == session_event_type::expired && event.session_id == expired_id) {
                    saw_expired = event.reason == "expired";
                }
                if (event.type == session_event_type::invalidated && event.session_id == invalid_id) {
                    saw_invalidated = event.reason == "invalidated";
                }
            }
        }
        if ((saw_expired && saw_invalidated) || steady_clock::now() >= deadline) {
            break;
        }
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(saw_expired);
    EXPECT_TRUE(saw_invalidated);
}

TEST_F(HttpSessionManagerCoverageTest, SessionEventHandlerExceptionsAreContained) {
    http_server::session_manager manager;
    manager.set_event_handler(
            [](const session_event&) { NEFORCE_THROW_EXCEPTION(value_exception("event handler failed")); });
    EXPECT_NE(manager.acquire_session("", true), nullptr);
    manager.set_event_handler([](const session_event&) { throw 42; });
    EXPECT_NE(manager.acquire_session("", true), nullptr);
    EXPECT_EQ(manager.session_count(), 2u);
}

TEST_F(HttpSessionManagerCoverageTest, RemoveEmitsOnlyForExistingAndRegenerateRejectsForeignHandle) {
    vector<session_event> events;
    mutex events_mutex;
    http_server::session_manager manager;
    manager.set_event_handler([&](const session_event& event) {
        lock<mutex> lk(events_mutex);
        events.push_back(event);
    });
    const auto live = manager.acquire_session("", true);
    ASSERT_NE(live, nullptr);
    const string live_id = live->session_id();
    {
        lock<mutex> lk(events_mutex);
        events.clear();
    }
    http_session foreign;
    foreign.id = live_id;
    EXPECT_TRUE(manager.regenerate_session(foreign).empty());
    EXPECT_TRUE(manager.session_exists(live_id));
    manager.remove_session(live_id);
    EXPECT_EQ(manager.session_count(), 0u);
    EXPECT_FALSE(manager.session_exists(live_id));
    size_t removed = 0;
    {
        lock<mutex> lk(events_mutex);
        for (const auto& event: events) {
            if (event.type == session_event_type::removed && event.session_id == live_id) {
                ++removed;
            }
        }
    }
    EXPECT_EQ(removed, 1u);

    const auto invalid = manager.acquire_session("", true);
    ASSERT_NE(invalid, nullptr);
    const string invalid_id = invalid->session_id();
    invalid->invalidate();
    EXPECT_FALSE(manager.session_exists(invalid_id));
    {
        lock<mutex> lk(events_mutex);
        events.clear();
    }
    manager.remove_session(invalid_id);
    EXPECT_EQ(manager.session_count(), 0u);
    {
        lock<mutex> lk(events_mutex);
        events.clear();
    }
    manager.remove_session("missing");
    {
        lock<mutex> lk(events_mutex);
        EXPECT_TRUE(events.empty());
    }
}

TEST_F(HttpServerCoreTest, SessionStoreLazilyLoadsExistingAndCreatesFreshOverHttp) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    auto store = make_unique<memory_session_store>();
    auto* store_ptr = store.get();
    http_session seed;
    seed.id = "known-session";
    seed.is_new = false;
    seed.set("user", "bob");
    store_ptr->save(seed);
    server.set_session_store(move(store));
    server.router().get("/read", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = string(request.session->get("user"));
    });
    server.router().get("/touch", [](http_request& request, http_response& response) {
        request.session->set("seen", "1");
        response.status = http_status::ok;
        response.body = "touched";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string loaded =
            raw_http_exchange(port, "GET /read HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: JSESSIONID=known-session\r\n"
                                    "Connection: close\r\n\r\n");
    EXPECT_TRUE(loaded.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(loaded.ends_with("\r\n\r\nbob"));
    EXPECT_EQ(loaded.find("Set-Cookie"), string::npos);

    const string stale =
            raw_http_exchange(port, "GET /read HTTP/1.1\r\nHost: 127.0.0.1\r\nCookie: JSESSIONID=unknown-session\r\n"
                                    "Connection: close\r\n\r\n");
    EXPECT_TRUE(stale.starts_with("HTTP/1.1 200"));
    EXPECT_FALSE(response_cookie(stale, "JSESSIONID").empty());

    const string fresh = raw_http_exchange(port, "GET /touch HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(fresh.starts_with("HTTP/1.1 200"));
    EXPECT_FALSE(response_cookie(fresh, "JSESSIONID").empty());
    EXPECT_EQ(store_ptr->count(), 3u);
    server.stop();
}

TEST_F(HttpServerCoreTest, GetSessionWithStoreLoadsSavedAndRejectsStaleIds) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    auto store = make_unique<memory_session_store>();
    auto* store_ptr = store.get();
    http_session seed;
    seed.id = "stored-session";
    seed.is_new = false;
    seed.set("k", "v");
    store_ptr->save(seed);
    server.set_session_store(move(store));

    http_request stored;
    stored.set_cookie("JSESSIONID", "stored-session");
    auto* loaded = server.get_session(stored, true);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->id, "stored-session");
    EXPECT_EQ(loaded->get("k"), "v");

    http_request stale;
    stale.set_cookie("JSESSIONID", "missing-session");
    auto* fresh = server.get_session(stale, true);
    ASSERT_NE(fresh, nullptr);
    EXPECT_NE(fresh->id, "missing-session");
    EXPECT_FALSE(fresh->id.empty());

    http_request plain;
    auto* created = server.get_session(plain, true);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(server.get_session(plain, false), created);
}

TEST_F(HttpServerCoreTest, PersistSessionSwallowsStoreExceptions) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.set_session_store(make_unique<throwing_session_store>());
    server.router().get("/touch", [](http_request& request, http_response& response) {
        request.session->set("a", "b");
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /touch HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(response.ends_with("\r\n\r\nok"));
    EXPECT_FALSE(response_cookie(response, "JSESSIONID").empty());
    server.stop();
}

TEST_F(HttpServerCoreTest, StopFromWorkerThreadIsDeferred) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<bool> stop_called{false};
    server.router().get("/self-stop", [&](http_request&, http_response& response) {
        server.stop();
        stop_called = true;
        response.status = http_status::ok;
        response.body = "still";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_exchange(port, "GET /self-stop HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(stop_called);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(response.ends_with("\r\n\r\nstill"));
    // stop() from a reactor pool thread is deferred to a teardown thread once the handler finishes.
    for (int i = 0; i < 300 && server.is_running(); ++i) {
        this_thread::sleep_for_ms(10);
    }
    EXPECT_FALSE(server.is_running());
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, StreamingVariantsAndCloseAfterSend) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    const auto stream_handler = [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer write) { static_cast<void>(write("abc")); };
    };
    server.router().get("/stream", stream_handler);
    server.router().head("/stream", stream_handler);
    server.router().get("/close", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "bye";
        response.close_after_send = true;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string head =
            raw_http_exchange(port, "HEAD /stream HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(head.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(head.contains("Transfer-Encoding: chunked\r\n"));
    EXPECT_TRUE(head.ends_with("\r\n\r\n"));
    EXPECT_FALSE(head.contains("abc"));

    const string http10 =
            raw_http_exchange(port, "GET /stream HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n");
    EXPECT_TRUE(http10.starts_with("HTTP/1.0 200 OK\r\n"));
    EXPECT_TRUE(http10.contains("Connection: close\r\n"));
    EXPECT_FALSE(http10.contains("Transfer-Encoding"));
    EXPECT_TRUE(http10.ends_with("\r\n\r\nabc"));

    const string closed = raw_http_exchange(port, "GET /close HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    EXPECT_TRUE(closed.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(closed.contains("Connection: close\r\n"));
    EXPECT_TRUE(closed.ends_with("\r\n\r\nbye"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, AsyncForwardAndMultipartParseFailure) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().get("/start", [](http_request&, http_response& response) { response.forward_path = "/finish"; });
    server.router().get("/finish", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "finished";
    });
    server.router().post("/parse", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string forwarded =
            raw_http_exchange(port, "GET /start HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(forwarded.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(forwarded.ends_with("\r\n\r\nfinished"));

    const string malformed =
            raw_http_exchange(port, "POST /parse HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: multipart/form-data\r\n"
                                    "Content-Length: 1\r\nConnection: close\r\n\r\nx");
    EXPECT_TRUE(malformed.starts_with("HTTP/1.1 400"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, RejectsUnsupportedVersionAndOversizedPendingRequest) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.max_server_header_size = byte_size{64};
    server.max_server_body_size = byte_size{64};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string unsupported =
            raw_http_exchange(port, "GET / HTTP/9.9\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(unsupported.starts_with("HTTP/1.1 505"));

    const string oversized_request(200, 'a');
    const string oversized = raw_http_exchange(port, oversized_request.view());
    EXPECT_TRUE(oversized.starts_with("HTTP/1.1 413"));
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, SplitRequestAndClientDisconnect) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string split =
            raw_http_exchange_parts(port, "GET /ok HTTP/1.1\r\nHo", "st: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(split.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(split.ends_with("\r\n\r\nok"));

    tcp_socket idle;
    idle.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(idle.connect(endpoint.value(), milliseconds{3000}));
    idle.close();
    this_thread::sleep_for_ms(50);

    const string after = raw_http_exchange(port, "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(after.starts_with("HTTP/1.1 200"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketUpgradeDisabledFallsBackToNotImplemented) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_websocket = false;
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 501"));
    EXPECT_TRUE(response.contains("Unsupported upgrade protocol"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketHandshakeRejectsHttp10) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(
            port, "GET /ws HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(response.contains("Invalid WebSocket handshake"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketUpgradeNegotiatesDeflateExtension) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> upgrades{0};
    server.websocket().route("/ws", [&](websocket_server::session_ptr) { upgrades.fetch_add(1); });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string negotiated =
            raw_http_read_until(port,
                                "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                                "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                                "Sec-WebSocket-Extensions: permessage-deflate\r\n\r\n",
                                "\r\n\r\n");
    EXPECT_TRUE(negotiated.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_TRUE(negotiated.contains("Sec-WebSocket-Extensions: permessage-deflate"));
#else
    EXPECT_FALSE(negotiated.contains("Sec-WebSocket-Extensions"));
#endif

    const string ignored =
            raw_http_read_until(port,
                                "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                                "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                                "Sec-WebSocket-Extensions: bogus\r\n\r\n",
                                "\r\n\r\n");
    EXPECT_TRUE(ignored.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
    EXPECT_FALSE(ignored.contains("Sec-WebSocket-Extensions"));
    for (int i = 0; i < 200 && upgrades.load() < 2; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(upgrades.load(), 2);
    for (int i = 0; i < 200 && server.websocket().session_count() != 0; ++i) {
        server.websocket().sweep_sessions();
        this_thread::sleep_for_ms(5);
    }
    server.websocket().stop();
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketMiddlewarePassRunsCoreFilters) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> core_calls{0};
    atomic<int> post_calls{0};
    atomic<int> upgrades{0};
    server.router().use(make_unique<test_http_filter>(&core_calls, &post_calls, false, false));
    server.websocket().route("/ws", [&](websocket_server::session_ptr) { upgrades.fetch_add(1); });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response =
            raw_http_read_until(port,
                                "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                                "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
                                "\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));
    EXPECT_TRUE(response.contains("X-Filter: core\r\n"));
    EXPECT_EQ(core_calls.load(), 1);
    EXPECT_EQ(post_calls.load(), 1);
    for (int i = 0; i < 200 && upgrades.load() == 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(upgrades.load(), 1);
    for (int i = 0; i < 200 && server.websocket().session_count() != 0; ++i) {
        server.websocket().sweep_sessions();
        this_thread::sleep_for_ms(5);
    }
    server.websocket().stop();
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, WebSocketMiddlewareRejectionsUseForbidden) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> core_calls{0};
    atomic<int> post_calls{0};
    server.router().use(make_unique<test_http_filter>(&core_calls, &post_calls, true, false));
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string rejected = raw_http_exchange(
            port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    EXPECT_TRUE(rejected.starts_with("HTTP/1.1 403"));
    EXPECT_TRUE(rejected.contains("Connection: close\r\n"));
    EXPECT_EQ(core_calls.load(), 0);
    EXPECT_EQ(post_calls.load(), 1);
    server.stop();

    const ports second_port = reserve_loopback_port();
    ASSERT_NE(second_port.value(), 0u);
    reactor second_ioc;
    http_server second(second_port, second_ioc, 1);
    atomic<int> second_core{0};
    atomic<int> second_post{0};
    second.router().use(make_unique<test_http_filter>(&second_core, &second_post, false, true));
    if (!second.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string denied = raw_http_exchange(
            second_port, "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n"
                         "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
    EXPECT_TRUE(denied.starts_with("HTTP/1.1 403"));
    EXPECT_TRUE(denied.contains("Connection: close\r\n"));
    EXPECT_EQ(second_core.load(), 0);
    EXPECT_EQ(second_post.load(), 1);
    second.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, UpgradeHandlerOwnsSocketAndResponds) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.set_upgrade_handler("custom", [](http_request&, tcp_socket* socket) {
        unique_ptr<tcp_socket> owner(socket);
        const string reply = "HTTP/1.1 101 Switching Protocols\r\nX-Custom: yes\r\nConnection: close\r\n\r\n";
        owner->send_all(memory_view<const char>(reply.data(), reply.size()));
        return true;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string response = raw_http_exchange(
            port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: custom\r\n\r\n");
    EXPECT_EQ(response, "HTTP/1.1 101 Switching Protocols\r\nX-Custom: yes\r\nConnection: close\r\n\r\n");
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeRejectsInvalidSettingsAndLimit) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string short_payload =
            raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n"
                                    "HTTP2-Settings: AA\r\n\r\n");
    EXPECT_TRUE(short_payload.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(short_payload.contains("Invalid HTTP2-Settings"));

    const string padded_empty =
            raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n"
                                    "HTTP2-Settings: =\r\n\r\n");
    EXPECT_TRUE(padded_empty.starts_with("HTTP/1.1 400"));
    EXPECT_TRUE(padded_empty.contains("Invalid HTTP2-Settings"));

    server.max_h2c_upgrades = 0;
    const string limited = raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                   "Connection: Upgrade, HTTP2-Settings, close\r\nUpgrade: h2c\r\n"
                                                   "HTTP2-Settings: AAT_-___\r\n\r\n");
    EXPECT_TRUE(limited.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(limited.ends_with("\r\n\r\nok"));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeCompletesHandshakeForGetAndHead) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    const auto handler = [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "h2c";
    };
    server.router().get("/", handler);
    server.router().head("/", handler);
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const string settings = "AAT_-___";
    const string get_request = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                               "Connection: Upgrade, HTTP2-Settings\r\nUpgrade: h2c\r\nHTTP2-Settings: " +
                               settings + "\r\n\r\n";
    tcp_socket get_socket;
    const string get_response = raw_http_upgrade_read(port, get_request.view(), get_socket);
    EXPECT_TRUE(get_response.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));

    const string head_request = "HEAD / HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                "Connection: Upgrade, HTTP2-Settings\r\nUpgrade: h2c\r\nHTTP2-Settings: " +
                                settings + "\r\n\r\n";
    tcp_socket head_socket;
    const string head_response = raw_http_upgrade_read(port, head_request.view(), head_socket);
    EXPECT_TRUE(head_response.starts_with("HTTP/1.1 101 Switching Protocols\r\n"));

    server.stop();
    EXPECT_FALSE(server.is_running());
    get_socket.close();
    head_socket.close();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeServesGetHeadAndPostResponses) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "get-body";
    });
    server.router().head("/head", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "head-body";
    });
    server.router().post("/post", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = "post:";
        response.body += request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        EXPECT_TRUE(client.response_header.starts_with("HTTP/1.1 101"));
        const auto initial = client.read_frames(1);
        ASSERT_FALSE(initial.empty());
        EXPECT_EQ(initial[0].type, http2_frame_type::settings);
        EXPECT_EQ(initial[0].stream_id, 0u);

        client.send(neforce::test::handshake());
        const auto frames = client.read_frames(3);
        bool settings_ack = false;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::settings && (frame.flags & http2_flag::ack) != http2_flag::none) {
                settings_ack = true;
            }
        }
        EXPECT_TRUE(settings_ack);
        const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
        ASSERT_NE(headers, nullptr);
        EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
        EXPECT_EQ(h2c_data_payload(frames, 1), "get-body");
        client.socket.close();
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("HEAD", "/head")));
        const auto initial = client.read_frames(1);
        ASSERT_FALSE(initial.empty());
        EXPECT_EQ(initial[0].type, http2_frame_type::settings);

        client.send(neforce::test::handshake());
        const auto frames = client.read_frames(2);
        const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
        ASSERT_NE(headers, nullptr);
        EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
        EXPECT_NE(headers->flags & http2_flag::end_stream, http2_flag::none);
        bool saw_data = false;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data && frame.stream_id == 1) {
                saw_data = true;
            }
        }
        EXPECT_FALSE(saw_data);
        client.socket.close();
    }

    {
        const string body = "payload";
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("POST", "/post", body.view())));
        const auto initial = client.read_frames(1);
        ASSERT_FALSE(initial.empty());
        EXPECT_EQ(initial[0].type, http2_frame_type::settings);

        client.send(neforce::test::handshake());
        const auto frames = client.read_frames(3);
        const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
        ASSERT_NE(headers, nullptr);
        EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
        EXPECT_EQ(h2c_data_payload(frames, 1), "post:payload");
        client.socket.close();
    }

    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeStreamingResponseUsesStoppedWriter) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer writer) {
            EXPECT_TRUE(writer("one"));
            EXPECT_TRUE(writer("two"));
        };
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/stream")));
    const auto initial = client.read_frames(1);
    ASSERT_FALSE(initial.empty());
    EXPECT_EQ(initial[0].type, http2_frame_type::settings);

    client.send(neforce::test::handshake());
    const auto frames = client.read_frames(5);
    const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
    ASSERT_NE(headers, nullptr);
    EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 1), "onetwo");
    size_t data_frames = 0;
    bool saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::data && frame.stream_id == 1) {
            ++data_frames;
            if ((frame.flags & http2_flag::end_stream) != http2_flag::none) {
                saw_end_stream = true;
            }
        }
    }
    EXPECT_EQ(data_frames, 3u);
    EXPECT_TRUE(saw_end_stream);

    http2_ping_frame ping;
    ping.opaque_data = 0x0102030405060708ULL;
    client.send(http2_framer::encode_ping_frame(ping));
    const auto pong = client.read_frames(1);
    ASSERT_EQ(pong.size(), 1u);
    EXPECT_EQ(pong[0].type, http2_frame_type::ping);
    EXPECT_NE(pong[0].flags & http2_flag::ack, http2_flag::none);
    ASSERT_EQ(pong[0].payload.size(), 8u);
    EXPECT_EQ(pong[0].payload[0], 0x01);
    EXPECT_EQ(pong[0].payload[7], 0x08);

    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeHonorsResetStreamAndPing) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake());
    ASSERT_EQ(client.read_frames(3).size(), 3u);

    const vector<hpack_header_field> headers{
            {":method", "POST"}, {":scheme", "http"}, {":path", "/reset"}, {":authority", "127.0.0.1"}};
    byte_vector bytes = neforce::test::make_headers_frame(3, headers, false);
    http2_rst_stream_frame reset;
    reset.stream_id = 3;
    reset.error_code = http2_error::cancel;
    const auto reset_bytes = http2_framer::encode_rst_stream_frame(reset);
    bytes.insert(bytes.end(), reset_bytes.begin(), reset_bytes.end());
    http2_ping_frame ping;
    ping.opaque_data = 0x1122334455667788ULL;
    const auto ping_bytes = http2_framer::encode_ping_frame(ping);
    bytes.insert(bytes.end(), ping_bytes.begin(), ping_bytes.end());
    client.send(bytes);

    const auto frames = client.read_frames(1);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::ping);
    EXPECT_NE(frames[0].flags & http2_flag::ack, http2_flag::none);
    ASSERT_EQ(frames[0].payload.size(), 8u);
    EXPECT_EQ(frames[0].payload[0], 0x11);
    EXPECT_EQ(frames[0].payload[7], 0x88);

    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeClosesAfterPeerGoawayWithActiveStream) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().post("/post", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = "post:";
        response.body += request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake());
    ASSERT_EQ(client.read_frames(3).size(), 3u);

    const vector<hpack_header_field> headers{
            {":method", "POST"}, {":scheme", "http"}, {":path", "/post"}, {":authority", "127.0.0.1"}};
    byte_vector bytes = neforce::test::make_headers_frame(3, headers, false);
    http2_goaway_frame goaway;
    goaway.last_stream_id = 0;
    goaway.error_code = http2_error::no_error;
    const auto goaway_bytes = http2_framer::encode_goaway_frame(goaway);
    bytes.insert(bytes.end(), goaway_bytes.begin(), goaway_bytes.end());
    const auto data = neforce::test::make_data_frame(3, "late", true);
    bytes.insert(bytes.end(), data.begin(), data.end());
    client.send(bytes);

    const auto frames = client.read_frames(4);
    const auto* response_headers = h2c_find_frame(frames, http2_frame_type::headers, 3);
    ASSERT_NE(response_headers, nullptr);
    EXPECT_EQ(h2c_header_value(*response_headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 3), "post:late");
    EXPECT_TRUE(wait_for_active_connections(server, 0));

    client.socket.close();
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeRejectsInvalidSettingsAndFrames) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        ASSERT_FALSE(client.read_frames(1).empty());
        client.send(neforce::test::handshake({{http2_settings_id::enable_push, 2}}));
        const auto frames = client.read_frames(1);
        ASSERT_FALSE(frames.empty());
        EXPECT_EQ(frames[0].type, http2_frame_type::goaway);
        EXPECT_EQ(h2c_goaway_code(frames[0]), static_cast<uint32_t>(http2_error::protocol_error));
        EXPECT_TRUE(wait_for_active_connections(server, 0));
        client.socket.close();
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        ASSERT_FALSE(client.read_frames(1).empty());
        byte_vector bytes = neforce::test::handshake();
        byte_vector malformed_ping = neforce::test::raw_frame_header(4, http2_frame_type::ping, http2_flag::none, 0);
        malformed_ping.resize(13, 0);
        bytes.insert(bytes.end(), malformed_ping.begin(), malformed_ping.end());
        client.send(bytes);
        const auto frames = client.read_frames(2);
        const auto* goaway = h2c_find_frame(frames, http2_frame_type::goaway, 0);
        ASSERT_NE(goaway, nullptr);
        EXPECT_EQ(h2c_goaway_code(*goaway), static_cast<uint32_t>(http2_error::frame_size_error));
        EXPECT_TRUE(wait_for_active_connections(server, 0));
        client.socket.close();
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        ASSERT_FALSE(client.read_frames(1).empty());
        const string invalid_preface(24, 'x');
        client.send(invalid_preface.view());
        const auto frames = client.read_frames(1);
        ASSERT_FALSE(frames.empty());
        EXPECT_EQ(frames[0].type, http2_frame_type::goaway);
        EXPECT_EQ(h2c_goaway_code(frames[0]), static_cast<uint32_t>(http2_error::protocol_error));
        EXPECT_TRUE(wait_for_active_connections(server, 0));
        client.socket.close();
    }

    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeServerStopSendsGoawayAndReleasesAccounting) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());

    server.stop();
    EXPECT_FALSE(server.is_running());
    const auto frames = client.read_frames(1);
    const auto* goaway = h2c_find_frame(frames, http2_frame_type::goaway, 0);
    ASSERT_NE(goaway, nullptr);
    EXPECT_EQ(h2c_goaway_code(*goaway), static_cast<uint32_t>(http2_error::no_error));
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    client.socket.close();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeLimitFallsBackAndReleasesSlot) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.max_h2c_upgrades = 1;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client first;
    ASSERT_TRUE(first.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(first.read_frames(1).empty());

    const string fallback = raw_http_exchange(port, "GET /get HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Connection: Upgrade, HTTP2-Settings, close\r\nUpgrade: h2c\r\n"
                                                    "HTTP2-Settings: AAMAAABkAAQAAP__\r\n\r\n");
    EXPECT_TRUE(fallback.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(fallback.ends_with("\r\n\r\nok"));

    first.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));

    h2c_test_client second;
    ASSERT_TRUE(second.upgrade(port, h2c_upgrade_request("GET", "/get")));
    EXPECT_TRUE(second.response_header.starts_with("HTTP/1.1 101"));
    ASSERT_FALSE(second.read_frames(1).empty());
    second.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cAbruptCloseWhileWaitingForPreface) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/get", [](http_request&, http_response& response) { response.body = "ok"; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeSplitPrefaceCompletesHandshake) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());

    const byte_vector handshake = neforce::test::handshake();
    ASSERT_GT(handshake.size(), 16u);
    byte_vector first;
    first.insert(first.end(), handshake.begin(), handshake.begin() + 10);
    client.send(first);
    this_thread::sleep_for_ms(50);
    byte_vector rest;
    rest.insert(rest.end(), handshake.begin() + 10, handshake.end());
    client.send(rest);

    const auto frames = client.read_frames(3);
    const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
    ASSERT_NE(headers, nullptr);
    EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 1), "ok");
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeWriteBufferOverflowSendsGoaway) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/big", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = string(5u * 1024u * 1024u, 'b');
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/big")));
    ASSERT_FALSE(client.read_frames(1).empty());
    byte_vector bytes = neforce::test::handshake(
            {{http2_settings_id::initial_window_size, static_cast<uint32_t>(http2_max_window_size.bytes())}});
    const auto update = neforce::test::make_window_update(0, http2_max_window_size - http2_default_initial_window_size);
    bytes.insert(bytes.end(), update.begin(), update.end());
    client.send(bytes);

    const auto frames = client.read_frames(2);
    const auto* goaway = h2c_find_frame(frames, http2_frame_type::goaway, 0);
    ASSERT_NE(goaway, nullptr);
    EXPECT_EQ(h2c_goaway_code(*goaway), static_cast<uint32_t>(http2_error::enhance_your_calm));
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    client.socket.close();
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeGoawayWithoutActiveStreamsKeepsConnectionOpen) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake());
    ASSERT_EQ(client.read_frames(3).size(), 3u);

    http2_goaway_frame goaway;
    goaway.last_stream_id = 1;
    goaway.error_code = http2_error::no_error;
    client.send(http2_framer::encode_goaway_frame(goaway));
    http2_ping_frame ping;
    ping.opaque_data = 0x0102030405060708ULL;
    client.send(http2_framer::encode_ping_frame(ping));
    const auto frames = client.read_frames(1);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::ping);
    EXPECT_NE(frames[0].flags & http2_flag::ack, http2_flag::none);
    ASSERT_EQ(frames[0].payload.size(), 8u);
    EXPECT_EQ(frames[0].payload[0], 0x01);
    EXPECT_EQ(frames[0].payload[7], 0x08);
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeHandlesConcurrentStreamsAndBufferedBodies) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().post("/post", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = "post:";
        response.body += request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake());
    ASSERT_EQ(client.read_frames(3).size(), 3u);

    const vector<hpack_header_field> headers{
            {":method", "POST"}, {":scheme", "http"}, {":path", "/post"}, {":authority", "127.0.0.1"}};
    byte_vector bytes = neforce::test::make_headers_frame(3, headers, false);
    const auto first_data = neforce::test::make_data_frame(3, "abc", false);
    bytes.insert(bytes.end(), first_data.begin(), first_data.end());
    client.send(bytes);
    const auto updates = client.read_frames(2);
    ASSERT_EQ(updates.size(), 2u);
    for (const auto& frame: updates) {
        EXPECT_EQ(frame.type, http2_frame_type::window_update);
    }

    client.send(neforce::test::make_headers_frame(5, headers, true));
    const auto fifth = client.read_frames(2);
    const auto* fifth_headers = h2c_find_frame(fifth, http2_frame_type::headers, 5);
    ASSERT_NE(fifth_headers, nullptr);
    EXPECT_EQ(h2c_header_value(*fifth_headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(fifth, 5), "post:");

    client.send(neforce::test::make_data_frame(3, "de", true));
    const auto third = client.read_frames(4);
    const auto* third_headers = h2c_find_frame(third, http2_frame_type::headers, 3);
    ASSERT_NE(third_headers, nullptr);
    EXPECT_EQ(h2c_header_value(*third_headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(third, 3), "post:abcde");
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeRejectsOversizedAndMismatchedBodies) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.h2_max_request_body_size = 4_B;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().post("/post", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = "post:";
        response.body += request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        ASSERT_FALSE(client.read_frames(1).empty());
        client.send(neforce::test::handshake());
        ASSERT_EQ(client.read_frames(3).size(), 3u);

        const vector<hpack_header_field> headers{{":method", "POST"},
                                                 {":scheme", "http"},
                                                 {":path", "/post"},
                                                 {":authority", "127.0.0.1"},
                                                 {"content-length", "5"}};
        byte_vector bytes = neforce::test::make_headers_frame(3, headers, false);
        const auto body = neforce::test::make_data_frame(3, "", true);
        bytes.insert(bytes.end(), body.begin(), body.end());
        client.send(bytes);
        const auto frames = client.read_frames(1);
        ASSERT_EQ(frames.size(), 1u);
        EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
        EXPECT_EQ(frames[0].stream_id, 3u);
        ASSERT_GE(frames[0].payload.size(), 4u);
        EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
        client.socket.close();
        EXPECT_TRUE(wait_for_active_connections(server, 0));
    }

    {
        h2c_test_client client;
        ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
        ASSERT_FALSE(client.read_frames(1).empty());
        client.send(neforce::test::handshake());
        ASSERT_EQ(client.read_frames(3).size(), 3u);

        const vector<hpack_header_field> headers{
                {":method", "POST"}, {":scheme", "http"}, {":path", "/post"}, {":authority", "127.0.0.1"}};
        byte_vector bytes = neforce::test::make_headers_frame(3, headers, false);
        const auto body = neforce::test::make_data_frame(3, "0123456789", true);
        bytes.insert(bytes.end(), body.begin(), body.end());
        client.send(bytes);
        const auto frames = client.read_frames(3);
        const auto* reset = h2c_find_frame(frames, http2_frame_type::rst_stream, 3);
        ASSERT_NE(reset, nullptr);
        ASSERT_GE(reset->payload.size(), 4u);
        EXPECT_EQ(endian::read_be32(reset->payload.data()), static_cast<uint32_t>(http2_error::enhance_your_calm));
        bool connection_credit = false;
        bool stream_credit = false;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::window_update && frame.stream_id == 0) {
                connection_credit = true;
            }
            if (frame.type == http2_frame_type::window_update && frame.stream_id == 3) {
                stream_credit = true;
            }
        }
        EXPECT_TRUE(connection_credit);
        EXPECT_TRUE(stream_credit);

        http2_ping_frame ping;
        ping.opaque_data = 9;
        client.send(http2_framer::encode_ping_frame(ping));
        const auto pong = client.read_frames(1);
        ASSERT_EQ(pong.size(), 1u);
        EXPECT_EQ(pong[0].type, http2_frame_type::ping);
        EXPECT_NE(pong[0].flags & http2_flag::ack, http2_flag::none);
        client.socket.close();
        EXPECT_TRUE(wait_for_active_connections(server, 0));
    }
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeUnlimitedConnectionsAndDefaultBodyLimit) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.max_h2_connections = 0;
    server.h2_max_request_body_size = 0_B;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake());
    const auto frames = client.read_frames(3);
    const auto* headers = h2c_find_frame(frames, http2_frame_type::headers, 1);
    ASSERT_NE(headers, nullptr);
    EXPECT_EQ(h2c_header_value(*headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 1), "ok");
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeMaxConnectionsLimitRejectsWithoutSession) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.max_h2_connections = 1;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client first;
    ASSERT_TRUE(first.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(first.read_frames(1).empty());

    const string fallback = raw_http_exchange(port, "GET /get HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Connection: Upgrade, HTTP2-Settings, close\r\nUpgrade: h2c\r\n"
                                                    "HTTP2-Settings: AAMAAABkAAQAAP__\r\n\r\n");
    EXPECT_TRUE(fallback.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(fallback.ends_with("\r\n\r\nok"));
    EXPECT_TRUE(wait_for_active_connections(server, 1));
    first.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerUpgradeCoverageTest, H2cUpgradeSupportsServerPushOnNewStream) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.h2_drain_timeout = milliseconds{20};
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().get("/root", [](http_request& request, http_response& response) {
        static_cast<void>(request.push("/asset"));
        response.status = http_status::ok;
        response.body = "root";
    });
    server.router().get("/asset", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "asset";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    h2c_test_client client;
    ASSERT_TRUE(client.upgrade(port, h2c_upgrade_request("GET", "/get")));
    ASSERT_FALSE(client.read_frames(1).empty());
    client.send(neforce::test::handshake({{http2_settings_id::enable_push, 1}}));
    ASSERT_EQ(client.read_frames(3).size(), 3u);

    const vector<hpack_header_field> headers{
            {":method", "GET"}, {":scheme", "http"}, {":path", "/root"}, {":authority", "127.0.0.1"}};
    client.send(neforce::test::make_headers_frame(3, headers, true));
    const auto frames = client.read_frames(5);
    const auto* promise = h2c_find_frame(frames, http2_frame_type::push_promise, 3);
    ASSERT_NE(promise, nullptr);
    ASSERT_GE(promise->payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(promise->payload.data()), 2u);
    const auto* pushed_headers = h2c_find_frame(frames, http2_frame_type::headers, 2);
    ASSERT_NE(pushed_headers, nullptr);
    EXPECT_EQ(h2c_header_value(*pushed_headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 2), "asset");
    const auto* original_headers = h2c_find_frame(frames, http2_frame_type::headers, 3);
    ASSERT_NE(original_headers, nullptr);
    EXPECT_EQ(h2c_header_value(*original_headers, ":status"), "200");
    EXPECT_EQ(h2c_data_payload(frames, 3), "root");
    client.socket.close();
    EXPECT_TRUE(wait_for_active_connections(server, 0));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, ConnectTunnelRelaysTrafficAndHalfCloses) {
    tcp_echo_server echo;
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    server.connect_allowlist = {"127.0.0.1:" + to_string(echo.port.value())};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket client;
    client.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(client.connect(endpoint.value(), milliseconds{3000}));
    client.set_receive_timeout(milliseconds{3000});
    const string request = "CONNECT 127.0.0.1:" + to_string(echo.port.value()) + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    client.send_all(memory_view<const char>(request.data(), request.size()));
    string response;
    char buffer[1024];
    while (response.find("\r\n\r\n") == string::npos) {
        const ssize_t received = client.receive(memory_view<char>(buffer, sizeof(buffer)));
        ASSERT_GT(received, 0);
        response.append(buffer, static_cast<size_t>(received));
    }
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200 Connection Established\r\n"));

    const string payload = "ping-through-tunnel";
    client.send_all(memory_view<const char>(payload.data(), payload.size()));
    string echoed;
    while (echoed.find(payload) == string::npos) {
        const ssize_t received = client.receive(memory_view<char>(buffer, sizeof(buffer)));
        ASSERT_GT(received, 0);
        echoed.append(buffer, static_cast<size_t>(received));
    }
    EXPECT_TRUE(echoed.contains(payload));

    ASSERT_TRUE(client.shutdown_send());
    bool client_closed = false;
    try {
        for (;;) {
            const ssize_t received = client.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                client_closed = true;
                break;
            }
        }
    } catch (...) {
        client_closed = true;
    }
    EXPECT_TRUE(client_closed);
    client.close();
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, ConnectAllowlistHandlesIpv6AndMalformedEntries) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    server.connect_allowlist = {"[::1]:9", "[::1]", "::1", "127.0.0.1:1:2"};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    EXPECT_TRUE(raw_http_exchange(port, "CONNECT [::1]:9 HTTP/1.1\r\nHost: ::1\r\n\r\n").starts_with("HTTP/1.1 502"));
    EXPECT_TRUE(raw_http_exchange(port, "CONNECT [::1]:8 HTTP/1.1\r\nHost: ::1\r\n\r\n").starts_with("HTTP/1.1 502"));
    EXPECT_TRUE(raw_http_exchange(port, "CONNECT 127.0.0.1:9 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
                        .starts_with("HTTP/1.1 403"));
    server.stop();
}

TEST(HttpServerHttp3ExtraCoverageTest, RejectsFurtherValidationAndInvalidCredentials) {
    path certificate;
    path private_key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, private_key));
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    config.certificate_pem = test::read_text_file(certificate);
    config.private_key_pem = test::read_text_file(private_key);
    config.accept_timeout = milliseconds{500};

    auto long_accept = config;
    long_accept.accept_timeout = milliseconds{10001};
    EXPECT_THROW(static_cast<void>(server.enable_http3(long_accept)), value_exception);

    auto negative_drain = config;
    negative_drain.drain_timeout = milliseconds{-1};
    EXPECT_THROW(static_cast<void>(server.enable_http3(negative_drain)), value_exception);

    auto bad_certificate = config;
    bad_certificate.certificate_pem = "not a certificate";
    EXPECT_FALSE(server.enable_http3(bad_certificate));

    auto mismatched_key = config;
    const auto fixture = certificate.parent_path() / "vectors/quic/certs";
    mismatched_key.private_key_pem = test::read_text_file(fixture / "good.key.pem");
    EXPECT_FALSE(server.enable_http3(mismatched_key));

    udp_socket occupied;
    occupied.open(ip_family::inet4);
    occupied.bind(ip_address::any(ports{0}));
    const auto occupied_endpoint = occupied.local_endpoint();
    ASSERT_TRUE(occupied_endpoint.has_value());
    auto conflicting_port = config;
    conflicting_port.port = occupied_endpoint.value().port();
    EXPECT_FALSE(server.enable_http3(conflicting_port));
    EXPECT_FALSE(server.http3_running());
    EXPECT_EQ(server.http3_port(), ports::undef);
}

TEST(HttpServerHttp3ExtraCoverageTest, ListenerLifecycleBeforeStartAndDisable) {
    path certificate;
    path private_key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, private_key));
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    config.certificate_pem = test::read_text_file(certificate);
    config.private_key_pem = test::read_text_file(private_key);
    config.accept_timeout = milliseconds{500};

    ASSERT_TRUE(server.enable_http3(config));
    EXPECT_FALSE(server.http3_running());
    EXPECT_NE(server.http3_port(), ports::undef);
    EXPECT_FALSE(server.is_running());
    EXPECT_TRUE(server.disable_http3());
    EXPECT_FALSE(server.http3_running());
    EXPECT_EQ(server.http3_port(), ports::undef);

    ASSERT_TRUE(server.enable_http3(config));
    ASSERT_TRUE(server.start());
    EXPECT_TRUE(server.http3_running());
    EXPECT_TRUE(server.is_running());
    server.stop();
    EXPECT_FALSE(server.http3_running());
}

TEST_F(HttpServerConnectCoverageTest, ExpectContinueHeaderComparisonIsCaseInsensitive) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    for (const auto& value: {string("100-continue"), string("100-CONTINUE")}) {
        string request = "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nExpect: ";
        request += value;
        request += "\r\nContent-Length: 1\r\nConnection: close\r\n\r\nx";
        const string response = raw_http_exchange(port, request.view());
        EXPECT_TRUE(response.contains("HTTP/1.1 100 Continue")) << value.data();
        EXPECT_TRUE(response.ends_with("\r\n\r\nx")) << value.data();
    }
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, ChunkSizeHexDigitBoundariesAreAccepted) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const vector<pair<string, string>> cases = {{"0", ""},           {"9", "123456789"},
                                                {"a", "0123456789"}, {"f", "0123456789abcde"},
                                                {"A", "0123456789"}, {"F", "0123456789abcde"}};
    for (const auto& entry: cases) {
        string request =
                "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
        if (entry.second.empty()) {
            request += entry.first + "\r\n\r\n";
        } else {
            request += entry.first + "\r\n" + entry.second + "\r\n0\r\n\r\n";
        }
        const string response = raw_http_exchange(port, request.view());
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200")) << entry.first.data();
        if (entry.second.empty()) {
            EXPECT_TRUE(response.ends_with("\r\n\r\n")) << entry.first.data();
        } else {
            EXPECT_TRUE(response.ends_with("\r\n\r\n" + entry.second)) << entry.first.data();
        }
    }
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, ChunkedMaxBodyAndRawLimitBoundaries) {
    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.max_server_body_size = byte_size{4};
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string response =
                raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                                        "Connection: close\r\n\r\n4\r\nabcd\r\n0\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\nabcd"));
        server.stop();
    }

    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.max_server_header_size = byte_size{128};
        server.max_server_body_size = byte_size{1};
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        string body(1150, '0');
        body += "1\r\n";
        string request =
                "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
        request += body;
        const string response = raw_http_exchange_eof(port, request.view());
        EXPECT_TRUE(response.starts_with("HTTP/1.1 413"));
        server.stop();
    }
}

TEST_F(HttpServerConnectCoverageTest, ChunkedScanBoundariesAndTimeouts) {
    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string response =
                raw_http_exchange_eof(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                                            "Connection: close\r\n\r\n4\r\nabcdXX");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 400"));
        server.stop();
    }

    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.body_read_timeout = milliseconds{100};
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string chunked =
                raw_http_exchange(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                                        "Connection: close\r\n\r\n3\r\nab");
        EXPECT_TRUE(chunked.starts_with("HTTP/1.1 408"));
        const string fixed = raw_http_exchange(
                port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 5\r\nConnection: close\r\n\r\nab");
        EXPECT_TRUE(fixed.starts_with("HTTP/1.1 408"));
        server.stop();
    }
}

TEST_F(HttpServerConnectCoverageTest, OversizedLeadingChunkSizeDigitBoundary) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_body_size = byte_size{numeric_traits<uint64_t>::max() - 15};
    server.router().post("/echo", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = request.body;
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string response =
            raw_http_exchange_eof(port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n"
                                        "Connection: close\r\n\r\nfffffffffffffff0\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 408"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, FixedBodySizeAndSplitReceiveBoundaries) {
    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.max_server_body_size = byte_size{4};
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string response = raw_http_exchange(
                port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 4\r\nConnection: close\r\n\r\nabcd");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\nabcd"));
        server.stop();
    }

    {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.router().post("/echo", [](http_request& request, http_response& response) {
            response.status = http_status::ok;
            response.body = request.body;
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string response = raw_http_exchange_parts(
                port, "POST /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 6\r\nConnection: close\r\n\r\nabc",
                "def");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
        EXPECT_TRUE(response.ends_with("\r\n\r\nabcdef"));
        server.stop();
    }
}

TEST_F(HttpServerConnectCoverageTest, HeaderSizeExactLimitAccepted) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_header_size = byte_size{64};
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    string request = "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\nX-Pad: ";
    request += string(64 - request.size() - 4, 'a');
    request += "\r\n\r\n";
    ASSERT_EQ(request.size(), 64u);
    const string response = raw_http_exchange(port, request.view());
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, HeaderPartialAtExactLimitTimesOut) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_server_header_size = byte_size{64};
    server.body_read_timeout = milliseconds{150};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    string request = "GET / HTTP/1.1\r\nHost: x\r\nX-Long: ";
    request += string(64 - request.size(), 'a');
    ASSERT_EQ(request.size(), 64u);
    const string response = raw_http_exchange(port, request.view());
    EXPECT_TRUE(response.starts_with("HTTP/1.1 408"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, HeaderCountExactBoundaries) {
    for (const size_t limit: {size_t{0}, size_t{2}}) {
        const ports port = reserve_loopback_port();
        ASSERT_NE(port.value(), 0u);
        reactor ioc;
        http_server server(port, ioc, 1);
        server.max_header_count = limit;
        server.router().get("/", [](http_request&, http_response& response) {
            response.status = http_status::ok;
            response.body = "ok";
        });
        if (!server.start()) {
            GTEST_SKIP() << "http_server failed to bind local port";
        }
        const string response = raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n");
        EXPECT_TRUE(response.starts_with("HTTP/1.1 200")) << limit;
        server.stop();
    }
}

TEST_F(HttpServerConnectCoverageTest, KeepAliveExactLimitProcessesOnlyAllowed) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_keep_alive_requests = 2;
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string request = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                           "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                           "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    const string response = raw_http_exchange(port, request.view());
    EXPECT_EQ(count_occurrences(response, "HTTP/1.1 200"), 2u);
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, MaxConnectionsPerIpRejectsAtExactLimit) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 2);
    server.max_connections_per_ip = 1;
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "hello";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket first;
    first.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(first.connect(endpoint.value(), milliseconds{3000}));
    first.set_receive_timeout(milliseconds{2000});
    const string first_request = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    first.send_all(memory_view<const char>(first_request.data(), first_request.size()));
    char buffer[1024] = {};
    const ssize_t first_read = first.receive(memory_view<char>(buffer, sizeof(buffer)));
    ASSERT_GT(first_read, 0);
    EXPECT_TRUE(string(buffer, static_cast<size_t>(first_read)).contains("HTTP/1.1 200"));

    tcp_socket second;
    second.open(ip_family::inet4);
    ASSERT_TRUE(second.connect(endpoint.value(), milliseconds{3000}));
    second.set_receive_timeout(milliseconds{1000});
    const string second_request = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    second.send_all(memory_view<const char>(second_request.data(), second_request.size()));
    bool got_response = false;
    try {
        got_response = second.receive(memory_view<char>(buffer, sizeof(buffer))) > 0;
    } catch (...) {
        got_response = false;
    }
    EXPECT_FALSE(got_response);
    second.close();
    first.close();
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, AsyncUnlimitedKeepAliveProcessesAllPipelined) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.max_keep_alive_requests = 0;
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string request = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"
                           "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    const string response = raw_http_exchange(port, request.view());
    EXPECT_EQ(count_occurrences(response, "HTTP/1.1 200"), 2u);
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, AsyncPendingAtExactSizeLimitDoesNotReject) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.max_server_header_size = byte_size{64};
    server.max_server_body_size = byte_size{64};
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    tcp_socket socket;
    socket.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(socket.connect(endpoint.value(), milliseconds{3000}));
    socket.set_receive_timeout(milliseconds{500});
    const string partial(128, 'a');
    socket.send_all(memory_view<const char>(partial.data(), partial.size()));
    bool got_response = false;
    char buffer[1024] = {};
    try {
        got_response = socket.receive(memory_view<char>(buffer, sizeof(buffer))) > 0;
    } catch (...) {
        got_response = false;
    }
    EXPECT_FALSE(got_response);
    socket.close();
    this_thread::sleep_for_ms(20);
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, ConnectAcceptsPort65535BeforeAllowlist) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_connect = true;
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string response = raw_http_exchange(port, "CONNECT example.com:65535 HTTP/1.1\r\nHost: example.com\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 403"));
    server.stop();
}

TEST_F(HttpServerConnectCoverageTest, H2cUpgradeAtZeroLimitFallsBackToHttp1) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_h2c_upgrades = 0;
    server.router().get("/", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string response = raw_http_read_until(port,
                                                "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                "Connection: Upgrade, HTTP2-Settings, close\r\nUpgrade: h2c\r\n"
                                                "HTTP2-Settings: AAT_-___\r\n\r\n",
                                                "\r\n\r\n");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 200"));
    server.stop();
}

TEST_F(HttpSessionManagerCoverageTest, SessionIdHasThirtyTwoHexDigits) {
    http_server::session_manager manager;
    const auto session = manager.acquire_session("", true);
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(session->session_id().size(), 32u);
}

TEST_F(HttpSessionManagerCoverageTest, ZeroMaxSessionsDoesNotEvict) {
    http_server::session_manager manager;
    manager.set_max_sessions(0);
    {
        lock<shared_mutex> guard(manager.mutex_);
        auto seeded = make_shared<http_session>();
        seeded->id = "seed-session";
        manager.sessions_.emplace(seeded->id, seeded);
    }
    const auto created = manager.acquire_session("", true);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(manager.session_count(), 2u);
    EXPECT_TRUE(manager.session_exists("seed-session"));
    EXPECT_TRUE(manager.session_exists(created->session_id()));
}

TEST(HttpServerHttp3ValidationCoverageTest, MaxPendingBytesBoundaryIsAcceptedByValidation) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    http_server::http3_server_config config;
    config.certificate_pem = "cert";
    config.private_key_pem = "key";
    config.max_pending_bytes = byte_size{numeric_traits<size_t>::max()};
    EXPECT_FALSE(server.enable_http3(config));
}

TEST_F(HttpServerCoreTest, StoreAwareRegenerateRotatesKeyAndUpdatesSession) {
    reactor ioc;
    http_server server(ports(0u), ioc, 1);
    auto store = make_unique<memory_session_store>();
    memory_session_store* raw_store = store.get();
    server.set_session_store(move(store));

    http_session stored;
    stored.id = "old-store-id";
    stored.set("user", "alice");
    stored.max_age = seconds{600};
    stored.is_new = false;
    raw_store->save(stored);
    ASSERT_TRUE(raw_store->exists("old-store-id"));

    auto loaded = raw_store->load("old-store-id");
    ASSERT_TRUE(loaded.has_value());
    http_request request;
    request.session.set_session(make_shared<http_session>(move(*loaded)));
    ASSERT_EQ(request.session.materialized()->session_id(), "old-store-id");

    const string new_id = server.regenerate_session(request);
    ASSERT_FALSE(new_id.empty());
    EXPECT_NE(new_id, "old-store-id");
    ASSERT_NE(request.session.materialized(), nullptr);
    EXPECT_EQ(request.session.materialized()->session_id(), new_id);
    EXPECT_TRUE(request.session.materialized()->is_new_session());
    EXPECT_EQ(request.session.materialized()->get("user"), "alice");
    EXPECT_FALSE(raw_store->exists("old-store-id"));
    EXPECT_TRUE(raw_store->exists(new_id));

    http_request empty_request;
    EXPECT_TRUE(server.regenerate_session(empty_request).empty());
}

TEST_F(HttpServerCoreTest, MetricsNormalizeUnknownMethodLabels) {
    auto& metrics = http_metrics::instance();
    metrics.reset();
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.router().get("/", [](http_request&, http_response& response) { response.body = "ok"; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    static_cast<void>(raw_http_exchange(port, "BREW / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n"));
    const string rendered = metrics.prometheus();
    EXPECT_TRUE(rendered.contains("method=\"OTHER\""));
    EXPECT_FALSE(rendered.contains("BREW"));
    metrics.reset();
    server.stop();
}

TEST_F(HttpServerCoreTest, TotalRequestReadTimeoutBoundsSlowHeaderTrickle) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.body_read_timeout = milliseconds{5000};
    server.request_read_timeout = milliseconds{150};
    server.router().get("/", [](http_request&, http_response& response) { response.body = "ok"; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string response = raw_http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Partial: no-terminator");
    EXPECT_TRUE(response.starts_with("HTTP/1.1 408"));
    server.stop();
}

TEST_F(HttpServerCoreTest, MaxConnectionsAdmissionRejectsExcessConnections) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 2);
    server.max_connections = 1;
    server.body_read_timeout = milliseconds{2000};
    server.router().get("/hello", [](http_request&, http_response& response) { response.body = "hello"; });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    tcp_socket first;
    first.open(ip_family::inet4);
    ASSERT_TRUE(first.connect(endpoint.value(), milliseconds{3000}));
    first.set_receive_timeout(milliseconds{2000});
    const string partial = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    first.send_all(memory_view<const char>(partial.data(), partial.size()));
    this_thread::sleep_for_ms(100);

    tcp_socket second;
    second.open(ip_family::inet4);
    ASSERT_TRUE(second.connect(endpoint.value(), milliseconds{3000}));
    second.set_receive_timeout(milliseconds{2000});
    const string request = "GET /hello HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    second.send_all(memory_view<const char>(request.data(), request.size()));
    bool rejected = false;
    try {
        char buffer[256] = {};
        rejected = second.receive(memory_view<char>(buffer, sizeof(buffer))) <= 0;
    } catch (...) {
        rejected = true;
    }
    EXPECT_TRUE(rejected);
    first.close();
    second.close();
    server.stop();
}

TEST_F(HttpServerCoreTest, SessionStoreBackendFailureReturns503UnlessFailOpen) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.set_session_store(make_unique<failing_load_session_store>());
    server.router().get("/read", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = string(request.session->get("user"));
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string denied = raw_http_exchange(port, "GET /read HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                  "Cookie: JSESSIONID=existing-session\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(denied.starts_with("HTTP/1.1 503"));
    EXPECT_TRUE(response_cookie(denied, "JSESSIONID").empty());
    EXPECT_EQ(denied.find("existing-session"), string::npos);
    server.stop();
}

TEST_F(HttpServerCoreTest, SessionStoreFailOpenCreatesFreshSessionOnBackendError) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.session_store_fail_open = true;
    server.set_session_store(make_unique<failing_load_session_store>());
    server.router().get("/read", [](http_request& request, http_response& response) {
        request.session->set("seen", "1");
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string allowed = raw_http_exchange(port, "GET /read HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                   "Cookie: JSESSIONID=existing-session\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(allowed.starts_with("HTTP/1.1 200"));
    const string rotated = response_cookie(allowed, "JSESSIONID");
    EXPECT_FALSE(rotated.empty());
    EXPECT_NE(rotated, "existing-session");
    server.stop();
}

TEST_F(HttpServerCoreTest, SessionRotationIntervalRotatesStoreBackedSessionId) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    auto store = make_unique<memory_session_store>();
    auto* store_ptr = store.get();
    http_session seed;
    seed.id = "rotating-old-id";
    seed.is_new = false;
    seed.create_time = datetime::now() - 10;
    seed.set("user", "alice");
    store_ptr->save(seed);
    server.set_session_store(move(store));
    server.session_rotation_interval = seconds{1};
    server.router().get("/read", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = string(request.session->get("user"));
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string rotated_response =
            raw_http_exchange(port, "GET /read HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                    "Cookie: JSESSIONID=rotating-old-id\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(rotated_response.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(rotated_response.ends_with("\r\n\r\nalice"));
    const string new_id = response_cookie(rotated_response, "JSESSIONID");
    ASSERT_FALSE(new_id.empty());
    EXPECT_NE(new_id, "rotating-old-id");
    EXPECT_FALSE(store_ptr->load("rotating-old-id").has_value());
    const auto stored = store_ptr->load(new_id);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->get("user"), "alice");
    server.stop();
}

TEST_F(HttpServerCoreTest, RuntimeConfigSettersAreRejectedWhileRunning) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    atomic<int> original_pre_body{0};
    atomic<int> replaced_pre_body{0};
    atomic<int> original_upgrade{0};
    atomic<int> replaced_upgrade{0};
    server.set_cookie_name(http_cookie_name{"BEFORE"});
    server.set_pre_body_handler([&](http_request&, http_response&) {
        ++original_pre_body;
        return true;
    });
    server.set_upgrade_handler("custom", [&](http_request&, tcp_socket*) {
        ++original_upgrade;
        return false;
    });
    server.router().post("/upload", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "uploaded";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    server.set_cookie_name(http_cookie_name{"AFTER"});
    server.set_session_store(make_unique<memory_session_store>());
    server.set_pre_body_handler([&](http_request&, http_response&) {
        ++replaced_pre_body;
        return true;
    });
    server.set_upgrade_handler("custom", [&](http_request&, tcp_socket*) {
        ++replaced_upgrade;
        return true;
    });
    EXPECT_EQ(server.cookie_name().cookie_name(), "BEFORE");
    EXPECT_EQ(server.session_store(), nullptr);

    const string uploaded = raw_http_exchange(port, "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                    "Content-Length: 1\r\nConnection: close\r\n\r\nx");
    EXPECT_TRUE(uploaded.starts_with("HTTP/1.1 200"));
    EXPECT_EQ(original_pre_body.load(), 1);
    EXPECT_EQ(replaced_pre_body.load(), 0);

    static_cast<void>(raw_http_exchange_eof(port,
                                            "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                            "Connection: Upgrade\r\nUpgrade: custom\r\n\r\n",
                                            milliseconds{800}));
    EXPECT_EQ(original_upgrade.load(), 1);
    EXPECT_EQ(replaced_upgrade.load(), 0);
    server.stop();
}

TEST_F(HttpServerCoreTest, AccessAndErrorLogHooksAndParseErrorMetrics) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    mutex log_mutex;
    int access_count = 0;
    int error_count = 0;
    http_status last_error = http_status::ok;
    string last_detail;
    uint16_t access_status = 0;
    server.access_log = [&](const http_request&, const http_response& response, milliseconds) {
        lock<mutex> lk(log_mutex);
        ++access_count;
        access_status = static_cast<uint16_t>(response.status);
    };
    server.error_log = [&](const http_request*, http_status status, const string& detail) {
        lock<mutex> lk(log_mutex);
        ++error_count;
        last_error = status;
        last_detail = detail;
    };
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string ok_response =
            raw_http_exchange(port, "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(ok_response.starts_with("HTTP/1.1 200"));
    {
        lock<mutex> lk(log_mutex);
        EXPECT_EQ(access_count, 1);
        EXPECT_EQ(access_status, 200u);
    }
    const string bad_response = raw_http_exchange(port, "POST /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                        "Content-Length: nope\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(bad_response.starts_with("HTTP/1.1 400"));
    {
        lock<mutex> lk(log_mutex);
        EXPECT_EQ(error_count, 1);
        EXPECT_EQ(static_cast<uint16_t>(last_error), 400u);
        EXPECT_FALSE(last_detail.empty());
    }
    const string metrics = http_metrics::instance().prometheus();
    EXPECT_NE(metrics.find("http_server_parse_errors_total"), string::npos);
    EXPECT_NE(metrics.find("status=\"400\""), string::npos);
    server.stop();
}

TEST_F(HttpServerCoreTest, MetricsEndpointBearerTokenRejectsUnauthenticatedRequests) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    ASSERT_TRUE(server.enable_metrics_endpoint("/metrics"));
    server.metrics_auth_token = "s3cret-token";
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const string denied =
            raw_http_exchange(port, "GET /metrics HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(denied.starts_with("HTTP/1.1 401"));
    EXPECT_FALSE(denied.contains("http_server_requests_total"));
    const string allowed = raw_http_exchange(port, "GET /metrics HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                                   "Authorization: Bearer s3cret-token\r\nConnection: close\r\n\r\n");
    EXPECT_TRUE(allowed.starts_with("HTTP/1.1 200"));
    EXPECT_TRUE(allowed.contains("http_server_requests_total"));
    server.stop();
}

#ifdef NEFORCE_STANDARD_20
TEST_F(Http1AsyncCoverageTest, AsyncReadDeadlinesSend408AndCloseIdleKeepAlive) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.body_read_timeout = milliseconds{150};
    server.request_read_timeout = milliseconds{500};
    server.router().get("/ping", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "pong";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const auto connect = [&](tcp_socket& client) {
        client.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        return endpoint.has_value() && client.connect(endpoint.value(), milliseconds{3000});
    };
    // Idle keep-alive wait expires after the idle deadline and closes the connection.
    tcp_socket idle_client;
    ASSERT_TRUE(connect(idle_client));
    idle_client.set_receive_timeout(milliseconds{2000});
    const string waiting = "GET /ping HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    idle_client.send_all(memory_view<const char>(waiting.data(), waiting.size()));
    string idle_response;
    char buffer[4096];
    for (int i = 0; i < 200 && idle_response.find("pong") == string::npos; ++i) {
        try {
            const ssize_t n = idle_client.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            idle_response.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            break;
        }
    }
    ASSERT_NE(idle_response.find("pong"), string::npos);
    const auto idle_started = steady_clock::now();
    string idle_tail;
    for (;;) {
        const auto now = steady_clock::now();
        if (now - idle_started > milliseconds{2000}) {
            break;
        }
        idle_client.set_receive_timeout(milliseconds{100});
        try {
            const ssize_t n = idle_client.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            idle_tail.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            continue;
        }
    }
    const auto idle_elapsed = time_cast<milliseconds>(steady_clock::now() - idle_started);
    EXPECT_LT(idle_elapsed.count(), 1500);
    EXPECT_TRUE(idle_tail.empty() || idle_tail.starts_with("HTTP/1.1 408"));
    idle_client.close();

    // Slow header trickle is bounded by the total request deadline even though bytes keep arriving.
    tcp_socket slow_client;
    ASSERT_TRUE(connect(slow_client));
    slow_client.set_receive_timeout(milliseconds{100});
    const auto slow_started = steady_clock::now();
    slow_client.send_all(memory_view<const char>("GET /ping HTTP/1.1\r\nHost: 127.0.0.1\r\n", 39));
    string slow_response;
    bool closed = false;
    while (time_cast<milliseconds>(steady_clock::now() - slow_started).count() < 2500) {
        try {
            const ssize_t n = slow_client.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                closed = true;
                break;
            }
            slow_response.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            if (time_cast<milliseconds>(steady_clock::now() - slow_started).count() > 200 &&
                slow_response.find("408") != string::npos) {
                continue;
            }
        }
    }
    const auto slow_elapsed = time_cast<milliseconds>(steady_clock::now() - slow_started);
    EXPECT_TRUE(slow_response.starts_with("HTTP/1.1 408") || closed);
    EXPECT_LT(slow_elapsed.count(), 2000);
    slow_client.close();
    server.stop();
}

TEST_F(Http1AsyncCoverageTest, AsyncUpgradedSessionKeepsPerIpSlotUntilClosed) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.enable_async_http1 = true;
    server.max_connections_per_ip = 1;
    server.body_read_timeout = milliseconds{5000};
    server.request_read_timeout = milliseconds{5000};
    server.router().get("/ping", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "pong";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    const auto connect = [&](tcp_socket& client) {
        client.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        return endpoint.has_value() && client.connect(endpoint.value(), milliseconds{3000});
    };
    tcp_socket first;
    ASSERT_TRUE(connect(first));
    first.set_receive_timeout(milliseconds{2000});
    const string waiting = "GET /ping HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    first.send_all(memory_view<const char>(waiting.data(), waiting.size()));
    string first_response;
    char buffer[4096];
    for (int i = 0; i < 100 && first_response.find("pong") == string::npos; ++i) {
        try {
            const ssize_t n = first.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            first_response.append(buffer, static_cast<size_t>(n));
        } catch (...) {
        }
    }
    ASSERT_NE(first_response.find("pong"), string::npos);
    for (int i = 0; i < 100 && server.active_connections() == 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.active_connections(), 1u);

    tcp_socket second;
    ASSERT_TRUE(connect(second));
    second.set_receive_timeout(milliseconds{500});
    second.send_all(memory_view<const char>(waiting.data(), waiting.size()));
    string rejected;
    for (;;) {
        try {
            const ssize_t n = second.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            rejected.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            break;
        }
    }
    EXPECT_TRUE(rejected.empty());
    second.close();
    first.close();
    for (int i = 0; i < 200 && server.active_connections() != 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.active_connections(), 0u);
    server.stop();
}

TEST_F(HttpServerCoreTest, WebSocketUpgradeKeepsPerIpSlotUntilSessionClosed) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_connections_per_ip = 1;
    server.enable_async_http1 = false;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.websocket().route("/ws", [](websocket_server::session_ptr) {});
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    tcp_socket ws;
    const string upgrade_response =
            raw_http_upgrade_read(port,
                                  "GET /ws HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: upgrade\r\nUpgrade: websocket\r\n"
                                  "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n",
                                  ws, milliseconds{2000});
    ASSERT_TRUE(upgrade_response.starts_with("HTTP/1.1 101"));
    for (int i = 0; i < 200 && (server.websocket().session_count() == 0 || server.active_connections() == 0); ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.websocket().session_count(), 1u);
    EXPECT_EQ(server.active_connections(), 1u);

    tcp_socket second;
    second.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(second.connect(endpoint.value(), milliseconds{3000}));
    second.set_receive_timeout(milliseconds{500});
    const string request = "GET /get HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    second.send_all(memory_view<const char>(request.data(), request.size()));
    string rejected;
    char buffer[1024];
    for (;;) {
        try {
            const ssize_t n = second.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            rejected.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            break;
        }
    }
    EXPECT_TRUE(rejected.empty());
    second.close();
    ws.close();
    for (int i = 0; i < 300; ++i) {
        server.websocket().sweep_sessions();
        if (server.websocket().session_count() == 0) {
            break;
        }
        this_thread::sleep_for_ms(5);
    }
    server.websocket().sweep_sessions();
    server.stop();
    EXPECT_EQ(server.active_connections(), 0u);
}

TEST_F(HttpServerCoreTest, H2cUpgradeKeepsAccountingUntilConnectionCloses) {
    const ports port = reserve_loopback_port();
    ASSERT_NE(port.value(), 0u);
    reactor ioc;
    http_server server(port, ioc, 1);
    server.max_connections_per_ip = 1;
    server.router().get("/get", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }
    tcp_socket h2;
    const string upgraded =
            raw_http_upgrade_read(port,
                                  "GET /get HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: Upgrade, HTTP2-Settings\r\n"
                                  "Upgrade: h2c\r\nHTTP2-Settings: AAMAAABkAAQAAP__\r\n\r\n",
                                  h2, milliseconds{2000});
    ASSERT_TRUE(upgraded.starts_with("HTTP/1.1 101"));
    for (int i = 0; i < 200 && server.active_connections() == 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.active_connections(), 1u);
    tcp_socket second;
    second.open(ip_family::inet4);
    const auto endpoint = ip_address::parse("127.0.0.1", port);
    ASSERT_TRUE(endpoint.has_value());
    ASSERT_TRUE(second.connect(endpoint.value(), milliseconds{3000}));
    second.set_receive_timeout(milliseconds{500});
    const string request = "GET /get HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    second.send_all(memory_view<const char>(request.data(), request.size()));
    string rejected;
    char buffer[1024];
    for (;;) {
        try {
            const ssize_t n = second.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (n <= 0) {
                break;
            }
            rejected.append(buffer, static_cast<size_t>(n));
        } catch (...) {
            break;
        }
    }
    EXPECT_TRUE(rejected.empty());
    second.close();
    h2.close();
    for (int i = 0; i < 400 && server.active_connections() != 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.active_connections(), 0u);
    server.stop();
}
#endif
