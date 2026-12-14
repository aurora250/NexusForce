#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/http/proxy/websocket_proxy.hpp>
#include <NeForce/network/http/websocket/websocket_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    constexpr uint8_t ws_op_continuation = 0x0;
    constexpr uint8_t ws_op_text = 0x1;
    constexpr uint8_t ws_op_binary = 0x2;
    constexpr uint8_t ws_op_close = 0x8;
    constexpr uint8_t ws_op_ping = 0x9;
    constexpr uint8_t ws_op_pong = 0xA;

    websocket_client::options ws_client_options() {
        websocket_client::options options;
        options.connect_timeout = milliseconds(3000);
        options.send_timeout = milliseconds(3000);
        options.receive_timeout = milliseconds(3000);
        options.close_timeout = milliseconds(1000);
        options.enable_permessage_deflate = false;
        return options;
    }

    bool send_bytes(tcp_socket& socket, const string_view data) {
        try {
            socket.send_all(memory_view<const char>(data.data(), data.size()));
            return true;
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            return false;
        }
    }

    bool receive_exact(tcp_socket& socket, char* data, const size_t size) {
        size_t offset = 0;
        while (offset < size) {
            ssize_t received = 0;
            try {
                received = socket.receive(memory_view<char>(data + offset, size - offset));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
                return false;
            }
            if (received <= 0) {
                return false;
            }
            offset += static_cast<size_t>(received);
        }
        return true;
    }

    bool receive_http_head(tcp_socket& socket, string& pending, size_t& head_end) {
        vector<char> buffer(4096);
        for (;;) {
            head_end = pending.find("\r\n\r\n");
            if (head_end != string::npos) {
                return true;
            }
            ssize_t received = 0;
            try {
                received = socket.receive(memory_view<char>(buffer.data(), buffer.size()));
            } catch (const exception&) {
                return false;
            }
            if (received <= 0) {
                return false;
            }
            pending.append(buffer.data(), static_cast<size_t>(received));
        }
    }

    bool write_ws_frame(tcp_socket& socket, const uint8_t opcode, const string_view payload) {
        string frame;
        frame += static_cast<char>(0x80U | (opcode & 0x0FU));
        const size_t size = payload.size();
        if (size < 126) {
            frame += static_cast<char>(size);
        } else if (size <= 0xFFFF) {
            frame += static_cast<char>(126);
            frame += static_cast<char>((size >> 8) & 0xFFU);
            frame += static_cast<char>(size & 0xFFU);
        } else {
            frame += static_cast<char>(127);
            for (int shift = 7; shift >= 0; --shift) {
                frame += static_cast<char>((static_cast<uint64_t>(size) >> (shift * 8)) & 0xFFU);
            }
        }
        frame.append(payload.data(), payload.size());
        return send_bytes(socket, frame.view());
    }

    bool read_ws_frame(tcp_socket& socket, uint8_t& opcode, string& payload) {
        char header[2];
        if (!receive_exact(socket, header, 2)) {
            return false;
        }
        const bool masked = (static_cast<uint8_t>(header[1]) & 0x80U) != 0;
        uint64_t length = static_cast<uint8_t>(header[1]) & 0x7FU;
        if (length == 126) {
            char extended[2];
            if (!receive_exact(socket, extended, 2)) {
                return false;
            }
            length =
                    (static_cast<uint64_t>(static_cast<uint8_t>(extended[0])) << 8) | static_cast<uint8_t>(extended[1]);
        } else if (length == 127) {
            char extended[8];
            if (!receive_exact(socket, extended, 8)) {
                return false;
            }
            length = 0;
            for (const char byte: extended) {
                length = (length << 8) | static_cast<uint8_t>(byte);
            }
        }
        char mask[4]{};
        if (masked && !receive_exact(socket, mask, 4)) {
            return false;
        }
        if (length > static_cast<uint64_t>(16UL) * 1024UL * 1024UL) {
            return false;
        }
        payload.resize(static_cast<size_t>(length));
        if (length > 0 && !receive_exact(socket, payload.data(), static_cast<size_t>(length))) {
            return false;
        }
        if (masked) {
            for (size_t i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(static_cast<uint8_t>(payload[i]) ^ static_cast<uint8_t>(mask[i % 4]));
            }
        }
        opcode = static_cast<uint8_t>(header[0]) & 0x0FU;
        return true;
    }

    string header_value(const string& head, const string& name) {
        size_t pos = head.find("\r\n");
        if (pos == string::npos) {
            return {};
        }
        pos += 2;
        while (pos < head.size()) {
            const size_t line_end = head.find("\r\n", pos);
            if (line_end == string::npos) {
                break;
            }
            const string_view line = head.view(pos, line_end - pos);
            const size_t colon = line.find(':');
            if (colon != string_view::npos && line.head(colon).trim().compare_ignore_case(name.view()) == 0) {
                return string(line.tail(colon + 1).trim());
            }
            pos = line_end + 2;
        }
        return {};
    }

    class raw_ws_echo_backend {
    public:
        raw_ws_echo_backend() {
            acceptor_.open(ip_address::loopback());
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~raw_ws_echo_backend() { stop(); }

        raw_ws_echo_backend(const raw_ws_echo_backend&) = delete;
        raw_ws_echo_backend& operator=(const raw_ws_echo_backend&) = delete;

        NEFORCE_NODISCARD bool is_bound() const noexcept { return port_.value() != 0; }
        NEFORCE_NODISCARD ports port() const noexcept { return port_; }
        NEFORCE_NODISCARD int handshakes() const noexcept { return handshakes_.load(memory_order_relaxed); }
        NEFORCE_NODISCARD int messages() const noexcept { return messages_.load(memory_order_relaxed); }
        NEFORCE_NODISCARD int active_connections() const noexcept { return active_.load(memory_order_relaxed); }

        void start() {
            running_.store(true);
            accept_thread_ = thread([this] { accept_loop(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
            acceptor_.close();
            if (accept_thread_.joinable()) {
                accept_thread_.join();
            }
            for (int attempt = 0; attempt < 400 && active_.load(memory_order_relaxed) > 0; ++attempt) {
                this_thread::sleep_for_ms(5);
            }
            for (auto& worker: workers_) {
                if (worker.joinable()) {
                    worker.join();
                }
            }
            workers_.clear();
        }

    private:
        void accept_loop() {
            for (;;) {
                tcp_socket socket;
                try {
                    socket = acceptor_.accept();
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(thread([this, connection = move(socket)]() mutable { serve(move(connection)); }));
            }
        }

        void serve(tcp_socket socket) {
            active_.fetch_add(1, memory_order_relaxed);
            string pending;
            size_t head_end = 0;
            if (receive_http_head(socket, pending, head_end)) {
                const string key = header_value(string(pending.view(0, head_end)), "Sec-WebSocket-Key");
                if (!key.empty()) {
                    string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                                      "Connection: Upgrade\r\nSec-WebSocket-Accept: ";
                    response += compute_websocket_accept(key.view());
                    response += "\r\n\r\n";
                    if (send_bytes(socket, response.view())) {
                        handshakes_.fetch_add(1, memory_order_relaxed);
                        for (;;) {
                            uint8_t opcode = 0;
                            string payload;
                            if (!read_ws_frame(socket, opcode, payload)) {
                                break;
                            }
                            if (opcode == ws_op_close) {
                                static_cast<void>(write_ws_frame(socket, ws_op_close, payload.view()));
                                break;
                            }
                            if (opcode == ws_op_ping) {
                                static_cast<void>(write_ws_frame(socket, ws_op_pong, payload.view()));
                                continue;
                            }
                            if (opcode == ws_op_text || opcode == ws_op_binary) {
                                messages_.fetch_add(1, memory_order_relaxed);
                                if (!write_ws_frame(socket, opcode, payload.view())) {
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            try {
                socket.close();
            } catch (const exception&) {
            }
            active_.fetch_sub(1, memory_order_relaxed);
        }

        tcp_acceptor acceptor_;
        ports port_{0u};
        atomic<bool> running_{false};
        atomic<int> active_{0};
        atomic<int> handshakes_{0};
        atomic<int> messages_{0};
        thread accept_thread_;
        vector<thread> workers_;
    };

    class proxy_gateway {
    public:
        explicit proxy_gateway(const websocket_proxy& proxy) :
        proxy_(&proxy) {
            acceptor_.open(ip_address::loopback());
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~proxy_gateway() { stop(); }

        proxy_gateway(const proxy_gateway&) = delete;
        proxy_gateway& operator=(const proxy_gateway&) = delete;

        NEFORCE_NODISCARD bool is_bound() const noexcept { return port_.value() != 0; }
        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        void start() {
            running_.store(true);
            worker_ = thread([this] { accept_one(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
            acceptor_.close();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

    private:
        void accept_one() {
            unique_ptr<tcp_socket> socket;
            try {
                socket = make_unique<tcp_socket>(acceptor_.accept());
            } catch (const exception&) {
                return;
            }
            string pending;
            size_t head_end = 0;
            if (!receive_http_head(*socket, pending, head_end)) {
                return;
            }
            try {
                http_request request = http_request::parse(pending.view(0, head_end + 4));
                request.remote_address = "127.0.0.1";
                if (proxy_->handle_upgrade(request, socket.get())) {
                    static_cast<void>(socket.release());
                }
            } catch (const exception&) {
            }
        }

        const websocket_proxy* proxy_;
        tcp_acceptor acceptor_;
        ports port_{0u};
        atomic<bool> running_{false};
        thread worker_;
    };

    string ws_url(const ports port, const string& path) { return "ws://127.0.0.1:" + to_string(port.value()) + path; }

    bool connect_throws(websocket_client& client, const string& url, const websocket_client::options& options) {
        try {
            client.connect(url, options);
        } catch (const exception&) {
            return true;
        }
        return false;
    }
} // namespace


TEST(WebSocketProxyTest, EchoRoundTripThroughProxy) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    reactor client_ctx;
    websocket_client client(client_ctx);
    client.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
    ASSERT_TRUE(client.is_open());
    EXPECT_EQ(backend.handshakes(), 1);

    ASSERT_TRUE(client.send_text("hello"));
    auto text = client.receive(milliseconds(3000));
    ASSERT_EQ(text.status, websocket_receive_status::message);
    EXPECT_EQ(text.opcode, websocket_opcode::text);
    EXPECT_EQ(text.data, "hello");

    ASSERT_TRUE(client.send_text("second message"));
    auto second = client.receive(milliseconds(3000));
    ASSERT_EQ(second.status, websocket_receive_status::message);
    EXPECT_EQ(second.data, "second message");

    const string binary_payload("\x00\x01\xFF\x7F", 4);
    ASSERT_TRUE(client.send_binary(binary_payload.view()));
    auto binary = client.receive(milliseconds(3000));
    ASSERT_EQ(binary.status, websocket_receive_status::message);
    EXPECT_EQ(binary.opcode, websocket_opcode::binary);
    EXPECT_EQ(binary.data, binary_payload);
    EXPECT_EQ(backend.messages(), 3);

    client.close();
    EXPECT_FALSE(client.is_open());

    for (int attempt = 0; attempt < 200 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsTargetOutsideAllowlist) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.allowed_targets = {"allowed.example"};
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    reactor client_ctx;
    websocket_client client(client_ctx);
    EXPECT_TRUE(connect_throws(client, ws_url(gateway.port(), "/ws/echo"), ws_client_options()));
    EXPECT_FALSE(client.is_open());
    EXPECT_EQ(backend.handshakes(), 0);

    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, TargetWhitelistMatchingRules) {
    websocket_proxy_config config;
    config.allowed_targets = {"Allowed.Example", "127.0.0.1:8080"};
    websocket_proxy proxy(move(config));

    EXPECT_TRUE(proxy.is_target_allowed("allowed.example"));
    EXPECT_TRUE(proxy.is_target_allowed("ALLOWED.EXAMPLE:8443"));
    EXPECT_TRUE(proxy.is_target_allowed("127.0.0.1:8080"));
    EXPECT_FALSE(proxy.is_target_allowed("127.0.0.1:9090"));
    EXPECT_FALSE(proxy.is_target_allowed("other.example"));
    EXPECT_FALSE(proxy.is_target_allowed(""));

    websocket_proxy_config open_config;
    websocket_proxy open_proxy(move(open_config));
    EXPECT_TRUE(open_proxy.is_target_allowed("anything.example"));
}

TEST(WebSocketProxyTest, NonMatchingPathIsHandedBackToServer) {
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", ports(1), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    tcp_socket unused_socket;

    http_request request;
    request.method = http_method::GET();
    request.version = "HTTP/1.1";
    request.path = "/other/echo";
    request.set_header("Host", "frontend.example");
    request.set_header("Upgrade", "websocket");
    request.set_header("Connection", "Upgrade");
    request.set_header("Sec-WebSocket-Key", "dGhlIHNhbXBsZSBub25jZQ==");
    request.set_header("Sec-WebSocket-Version", "13");

    EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
}

TEST(WebSocketProxyTest, RejectsPlainHttpRequestOnProxyPath) {
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", ports(1), "ws"};
    websocket_proxy proxy(move(config));

    tcp_socket unused_socket;

    http_request request;
    request.method = http_method::GET();
    request.version = "HTTP/1.1";
    request.path = "/ws/echo";
    request.set_header("Host", "frontend.example");

    EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
}

TEST(WebSocketProxyTest, InstallsIntoHttpServerAndRelaysEndToEnd) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();

    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    proxy.install(server);
    ASSERT_TRUE(server.start());
    const ports gateway_port = server.port();
    ASSERT_NE(gateway_port.value(), 0U);

    reactor client_ctx;
    websocket_client client(client_ctx);
    client.connect(ws_url(gateway_port, "/ws/echo"), ws_client_options());
    ASSERT_TRUE(client.is_open());

    ASSERT_TRUE(client.send_text("via-http-server"));
    const auto message = client.receive(milliseconds(3000));
    ASSERT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, "via-http-server");
    EXPECT_EQ(backend.handshakes(), 1);

    client.close();
    for (int attempt = 0; attempt < 200 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    server.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, AppliesAuthorizationBeforeContactingBackend) {
    class require_authorization final : public http_filter {
        void do_filter(http_request&, http_response&) override {}

        bool pre_filter(http_request& request, http_response& response) override {
            if (request.header("Authorization").empty()) {
                response.status = http_status::unauthorized;
                return false;
            }
            return true;
        }
    };
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, 2);
    server.router().use(make_unique<require_authorization>());
    proxy.install(server);
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    websocket_client client(client_ctx);
    EXPECT_THROW(client.connect(ws_url(server.port(), "/ws/echo"), ws_client_options()), websocket_exception);
    EXPECT_EQ(backend.handshakes(), 0);
    EXPECT_FALSE(client.is_open());
    server.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RelaysThroughVerifiedTlsBackend) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context listener(ssl_method::tls_server);
    ASSERT_TRUE(listener.load_certificate(certificate, key));
    reactor backend_ctx;
    http_server backend(ports(0u), backend_ctx, move(listener), 2);
    backend.websocket().route("/echo", [](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& message, websocket_opcode opcode) {
            if (const auto current = weak.lock()) {
                current->send(message, opcode);
            }
        });
    });
    ASSERT_TRUE(backend.start());

    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "wss"};
    config.path_prefix = "/ws";
    config.ca_file = certificate;
    websocket_proxy proxy(move(config));
    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    reactor client_ctx;
    websocket_client client(client_ctx);
    try {
        client.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
    } catch (const exception& error) {
        FAIL() << error.what();
    }
    ASSERT_TRUE(client.send_text("encrypted upstream"));
    const auto message = client.receive(milliseconds(3000));
    ASSERT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, "encrypted upstream");
    client.close();
    gateway.stop();
    backend.stop();
}
