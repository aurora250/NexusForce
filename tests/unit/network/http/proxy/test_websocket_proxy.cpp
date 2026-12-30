#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/http/proxy/websocket_proxy.hpp>
#include <NeForce/network/http/websocket/websocket_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <helper/valgrind.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#endif
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/socket.h>
#endif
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

    bool write_ws_frame(tcp_socket& socket, const uint8_t opcode, const string_view payload,
                        const bool masked = false) {
        string frame;
        frame += static_cast<char>(0x80U | (opcode & 0x0FU));
        const uint8_t mask_bit = masked ? 0x80U : 0x00U;
        const size_t size = payload.size();
        if (size < 126) {
            frame += static_cast<char>(mask_bit | size);
        } else if (size <= 0xFFFF) {
            frame += static_cast<char>(mask_bit | 126U);
            frame += static_cast<char>((size >> 8) & 0xFFU);
            frame += static_cast<char>(size & 0xFFU);
        } else {
            frame += static_cast<char>(mask_bit | 127U);
            for (int shift = 7; shift >= 0; --shift) {
                frame += static_cast<char>((static_cast<uint64_t>(size) >> (shift * 8)) & 0xFFU);
            }
        }
        if (masked) {
            const uint8_t key[4] = {0x12, 0x34, 0x56, 0x78};
            for (const auto value: key) {
                frame += static_cast<char>(value);
            }
            for (size_t i = 0; i < size; ++i) {
                frame += static_cast<char>(static_cast<uint8_t>(payload[i]) ^ key[i % 4]);
            }
        } else {
            frame.append(payload.data(), payload.size());
        }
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
        explicit raw_ws_echo_backend(const ip_family family = ip_family::inet4) {
            acceptor_.open(ip_address::loopback(ports::undef, family));
            acceptor_.set_nonblocking(true);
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
            acceptor_.close();
        }

    private:
        void accept_loop() {
            while (running_.load(memory_order_relaxed)) {
                tcp_socket socket;
                try {
                    auto accepted = acceptor_.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for_ms(2);
                        continue;
                    }
                    socket = move(*accepted);
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(thread([this, connection = move(socket)]() mutable { serve(move(connection)); }));
            }
        }

        void serve(tcp_socket socket) {
            active_.fetch_add(1, memory_order_relaxed);
            try {
                static_cast<void>(socket.set_receive_timeout(milliseconds(1000)));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
            }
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
            acceptor_.set_nonblocking(true);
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
            worker_ = thread([this] { accept_loop(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
            if (worker_.joinable()) {
                worker_.join();
            }
            for (auto& accepted: workers_) {
                if (accepted.joinable()) {
                    accepted.join();
                }
            }
            workers_.clear();
            acceptor_.close();
        }

    private:
        void accept_loop() {
            while (running_.load(memory_order_relaxed)) {
                unique_ptr<tcp_socket> socket;
                try {
                    auto accepted = acceptor_.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for_ms(2);
                        continue;
                    }
                    socket = make_unique<tcp_socket>(move(*accepted));
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(
                        thread([this, connection = move(socket)]() mutable { accept_one(move(connection)); }));
            }
        }

        void accept_one(unique_ptr<tcp_socket> socket) {
            try {
                static_cast<void>(socket->set_receive_timeout(milliseconds(1000)));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (const exception&) {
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
        vector<thread> workers_;
    };

    bool proxy_ipv6_loopback_available() {
        tcp_acceptor probe;
        try {
            probe.open(ip_address::loopback(ports::undef, ip_family::inet6));
            return true;
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception&) {
            return false;
        }
    }

    string ws_url(const ports port, const string& path) { return "ws://127.0.0.1:" + to_string(port.value()) + path; }

    bool connect_throws(websocket_client& client, const string& url, const websocket_client::options& options) {
        try {
            client.connect(url, options);
        } catch (const exception&) {
            return true;
        }
        return false;
    }

    http_request make_upgrade_request(const string& path = "/ws/echo", const string& key = "dGhlIHNhbXBsZSBub25jZQ==") {
        http_request request;
        request.method = http_method::GET();
        request.path = path;
        request.version = "HTTP/1.1";
        request.remote_address = "203.0.113.7";
        request.set_header("Host", "frontend.example");
        request.set_header("Upgrade", "websocket");
        request.set_header("Connection", "Upgrade");
        request.set_header("Sec-WebSocket-Key", key);
        request.set_header("Sec-WebSocket-Version", "13");
        return request;
    }

    string raw_upgrade_request(const string& path, const string& extra_headers = {}) {
        string request = "GET ";
        request += path;
        request += " HTTP/1.1\r\nHost: frontend.example\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n";
        request += extra_headers;
        request += "\r\n";
        return request;
    }

    string receive_all(tcp_socket& socket) {
        string received;
        vector<char> buffer(4096);
        for (;;) {
            ssize_t count = 0;
            try {
                count = socket.receive(memory_view<char>(buffer.data(), buffer.size()));
            } catch (const exception&) {
                break;
            }
            if (count <= 0) {
                break;
            }
            received.append(buffer.data(), static_cast<size_t>(count));
        }
        return received;
    }

    bool make_socket_pair(tcp_socket& client, tcp_socket& server) {
        try {
            tcp_acceptor acceptor;
            acceptor.open(ip_address::loopback());
            const auto endpoint = acceptor.local_endpoint();
            if (!endpoint) {
                return false;
            }
            tcp_socket connecting;
            connecting.open(ip_family::inet4);
            if (!connecting.connect(*endpoint, milliseconds(2000))) {
                return false;
            }
            tcp_socket accepted = acceptor.accept();
            client = move(connecting);
            server = move(accepted);
            return true;
        } catch (const exception&) {
            return false;
        }
    }

    class recording_ws_backend {
    public:
        explicit recording_ws_backend(string response, const bool hold = false,
                                      const ip_family family = ip_family::inet4, const size_t split_at = 0,
                                      const milliseconds split_delay = milliseconds{0}) :
        response_(move(response)),
        hold_(hold),
        split_at_(split_at),
        split_delay_(split_delay) {
            acceptor_.open(ip_address::loopback(ports::undef, family));
            acceptor_.set_nonblocking(true);
            if (const auto bound = acceptor_.local_endpoint()) {
                port_ = bound->port();
            }
        }

        ~recording_ws_backend() { stop(); }

        recording_ws_backend(const recording_ws_backend&) = delete;
        recording_ws_backend& operator=(const recording_ws_backend&) = delete;

        NEFORCE_NODISCARD bool is_bound() const noexcept { return port_.value() != 0; }
        NEFORCE_NODISCARD ports port() const noexcept { return port_; }
        NEFORCE_NODISCARD int connections() const noexcept { return connections_.load(memory_order_relaxed); }
        NEFORCE_NODISCARD int active_connections() const noexcept { return active_.load(memory_order_relaxed); }

        void enable_dynamic_handshake() { dynamic_handshake_ = true; }

        string last_request() const {
            lock<mutex> lk(mutex_);
            return last_request_;
        }

        void start() {
            running_.store(true);
            accept_thread_ = thread([this] { accept_loop(); });
        }

        void stop() {
            if (!running_.exchange(false)) {
                return;
            }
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
            acceptor_.close();
        }

    private:
        void accept_loop() {
            while (running_.load(memory_order_relaxed)) {
                tcp_socket socket;
                try {
                    auto accepted = acceptor_.accept_nonblock();
                    if (!accepted) {
                        this_thread::sleep_for_ms(2);
                        continue;
                    }
                    socket = move(*accepted);
                } catch (const exception&) {
                    break;
                }
                workers_.push_back(thread([this, connection = move(socket)]() mutable { serve(move(connection)); }));
            }
        }

        void serve(tcp_socket socket) {
            active_.fetch_add(1, memory_order_relaxed);
            try {
                static_cast<void>(socket.set_receive_timeout(milliseconds(2000)));
            } catch (const exception&) {
            }
            string pending;
            size_t head_end = 0;
            if (receive_http_head(socket, pending, head_end)) {
                {
                    lock<mutex> lk(mutex_);
                    last_request_ = string(pending.view(0, head_end + 4));
                }
                connections_.fetch_add(1, memory_order_relaxed);
                string response = response_;
                if (dynamic_handshake_) {
                    const string key = header_value(string(pending.view(0, head_end + 4)), "Sec-WebSocket-Key");
                    response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                               "Sec-WebSocket-Accept: ";
                    response += compute_websocket_accept(key.view());
                    response += "\r\n\r\n";
                }
                if (split_at_ > 0 && split_at_ < response.size()) {
                    static_cast<void>(send_bytes(socket, response.view(0, split_at_)));
                    this_thread::sleep_for_ms(split_delay_.count());
                    static_cast<void>(send_bytes(socket, response.view().tail(split_at_)));
                } else {
                    static_cast<void>(send_bytes(socket, response.view()));
                }
                if (hold_) {
                    char buffer[512];
                    for (;;) {
                        ssize_t count = 0;
                        try {
                            count = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
                        } catch (const exception&) {
                            break;
                        }
                        if (count <= 0) {
                            break;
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

        string response_;
        bool hold_{false};
        bool dynamic_handshake_{false};
        size_t split_at_{0};
        milliseconds split_delay_{0};
        tcp_acceptor acceptor_;
        ports port_{0u};
        atomic<bool> running_{false};
        atomic<int> active_{0};
        atomic<int> connections_{0};
        mutable mutex mutex_;
        string last_request_;
        thread accept_thread_;
        vector<thread> workers_;
    };

    string proxy_handshake(const websocket_proxy& proxy, recording_ws_backend& backend, const string& request,
                           const bool release_frontend) {
        proxy_gateway gateway(proxy);
        if (!gateway.is_bound()) {
            return {};
        }
        gateway.start();
        tcp_socket client;
        client.open(ip_family::inet4);
        if (!client.connect(ip_address::loopback(gateway.port()), milliseconds(2000))) {
            gateway.stop();
            return {};
        }
        try {
            static_cast<void>(client.set_receive_timeout(milliseconds(6000)));
        } catch (const exception&) {
        }
        if (!send_bytes(client, request.view())) {
            try {
                client.close();
            } catch (const exception&) {
            }
            gateway.stop();
            return {};
        }
        string pending;
        size_t head_end = 0;
        if (!receive_http_head(client, pending, head_end)) {
            try {
                client.close();
            } catch (const exception&) {
            }
            gateway.stop();
            return {};
        }
        string response(pending.view(0, head_end + 4));
        if (!response.starts_with("HTTP/1.1 101")) {
            response += string(pending.view(head_end + 4));
            response += receive_all(client);
        }
        if (release_frontend) {
            try {
                client.close();
            } catch (const exception&) {
            }
            for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
                this_thread::sleep_for_ms(5);
            }
            gateway.stop();
        }
        return response;
    }

    string direct_upgrade_exchange(const websocket_proxy& proxy, http_request& request) {
        tcp_socket client;
        tcp_socket server;
        if (!make_socket_pair(client, server)) {
            return {};
        }
        auto owned = make_unique<tcp_socket>(move(server));
        if (!proxy.handle_upgrade(request, owned.get())) {
            try {
                client.close();
            } catch (const exception&) {
            }
            return {};
        }
        static_cast<void>(owned.release());
        try {
            static_cast<void>(client.set_receive_timeout(milliseconds(1000)));
        } catch (const exception&) {
        }
        string response = receive_all(client);
        try {
            client.close();
        } catch (const exception&) {
        }
        return response;
    }

    string direct_upgrade_head(const websocket_proxy& proxy, http_request& request, recording_ws_backend& backend) {
        tcp_socket client;
        tcp_socket server;
        if (!make_socket_pair(client, server)) {
            return {};
        }
        auto owned = make_unique<tcp_socket>(move(server));
        if (!proxy.handle_upgrade(request, owned.get())) {
            try {
                client.close();
            } catch (const exception&) {
            }
            return {};
        }
        static_cast<void>(owned.release());
        try {
            static_cast<void>(client.set_receive_timeout(milliseconds(6000)));
        } catch (const exception&) {
        }
        string pending;
        size_t head_end = 0;
        string head;
        if (receive_http_head(client, pending, head_end)) {
            head = string(pending.view(0, head_end + 4));
        }
        try {
            client.close();
        } catch (const exception&) {
        }
        for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
            this_thread::sleep_for_ms(5);
        }
        return head;
    }

    string upgrade_101_response(const string& extra_headers = {}) {
        string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          "Sec-WebSocket-Accept: ";
        response += compute_websocket_accept(string_view("dGhlIHNhbXBsZSBub25jZQ=="));
        response += "\r\n";
        response += extra_headers;
        response += "\r\n";
        return response;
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
    class capture_origin final : public http_filter {
    public:
        string origin;

        void do_filter(http_request&, http_response&) override {}

        bool pre_filter(http_request& request, http_response&) override {
            origin = string(request.header("Origin"));
            return true;
        }
    };
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context listener(ssl_method::tls_server);
    ASSERT_TRUE(listener.load_certificate(certificate, key));
    reactor backend_ctx;
    http_server backend(ports(0u), backend_ctx, move(listener), 2);
    auto origin_filter = make_unique<capture_origin>();
    capture_origin* origin_capture = origin_filter.get();
    backend.router().use(move(origin_filter));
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
    config.rewrite_origin = true;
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
    EXPECT_EQ(origin_capture->origin, "https://127.0.0.1:" + to_string(backend.port().value()));
    client.close();
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, ConfigAccessorAndNullSocketHandling) {
    websocket_proxy_config config;
    config.backend = {"backend.example", ports(9000), "wss"};
    config.path_prefix = "/ws";
    config.relay_buffer_size = byte_size{8_KB};
    websocket_proxy proxy(move(config));

    EXPECT_EQ(proxy.config().backend.host, "backend.example");
    EXPECT_EQ(proxy.config().backend.port, ports(9000));
    EXPECT_EQ(proxy.config().backend.scheme, "wss");
    EXPECT_EQ(proxy.config().path_prefix, "/ws");
    EXPECT_EQ(proxy.config().relay_buffer_size.bytes(), byte_size{8_KB}.bytes());

    auto request = make_upgrade_request();
    EXPECT_FALSE(proxy.handle_upgrade(request, nullptr));
}

TEST(WebSocketProxyTest, TargetWhitelistHandlesIpv6AndEmptyEntries) {
    websocket_proxy_config config;
    config.allowed_targets = {"", "::1", "fe80::1", "backend.example:8080"};
    websocket_proxy proxy(move(config));

    EXPECT_TRUE(proxy.is_target_allowed("[::1]:8443"));
    EXPECT_TRUE(proxy.is_target_allowed("::1"));
    EXPECT_TRUE(proxy.is_target_allowed("[fe80::1]:443"));
    EXPECT_FALSE(proxy.is_target_allowed("[::2]:8443"));
    EXPECT_FALSE(proxy.is_target_allowed("[::1"));
    EXPECT_TRUE(proxy.is_target_allowed("Backend.Example:8080"));
    EXPECT_FALSE(proxy.is_target_allowed("backend.example:9090"));
    EXPECT_FALSE(proxy.is_target_allowed("backend.example"));

    websocket_proxy_config open_config;
    websocket_proxy open_proxy(move(open_config));
    EXPECT_TRUE(open_proxy.is_target_allowed(""));
}

TEST(WebSocketProxyTest, UpgradeRejectsInvalidHandshakeRequests) {
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", ports(1), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));
    tcp_socket unused_socket;

    {
        auto request = make_upgrade_request("/other");
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.method = http_method::POST();
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.version = "HTTP/1.0";
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.headers["Host"] = "";
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.set_header("Upgrade", "h2c");
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.set_header("Connection", "keep-alive");
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.headers["Sec-WebSocket-Key"] = "";
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.set_header("Sec-WebSocket-Version", "12");
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        auto request = make_upgrade_request();
        request.headers["Sec-WebSocket-Version"] = "";
        EXPECT_FALSE(proxy.handle_upgrade(request, &unused_socket));
    }
    {
        websocket_proxy_config slash_config;
        slash_config.backend = {"127.0.0.1", ports(1), "ws"};
        slash_config.path_prefix = "/ws/";
        websocket_proxy slash_proxy(move(slash_config));
        auto request = make_upgrade_request("/ws");
        EXPECT_FALSE(slash_proxy.handle_upgrade(request, &unused_socket));
    }
    {
        websocket_proxy_config boundary_config;
        boundary_config.backend = {"127.0.0.1", ports(1), "ws"};
        boundary_config.path_prefix = "/ws";
        websocket_proxy boundary_proxy(move(boundary_config));
        auto request = make_upgrade_request("/wsx/echo");
        EXPECT_FALSE(boundary_proxy.handle_upgrade(request, &unused_socket));
    }
}

TEST(WebSocketProxyTest, PathPrefixStrippingRules) {
    struct prefix_case {
        string prefix;
        string path;
        string expected_target;
    };
    const prefix_case cases[] = {
            {"/ws", "/ws/echo?x=1", "GET /echo?x=1 HTTP/1.1"},
            {"/ws/", "/ws/echo?y=2", "GET /echo?y=2 HTTP/1.1"},
            {"/ws", "/ws", "GET / HTTP/1.1"},
            {"", "/any/path", "GET /any/path HTTP/1.1"},
    };
    for (const auto& current: cases) {
        recording_ws_backend backend(upgrade_101_response(), true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();

        websocket_proxy_config config;
        config.backend = {"127.0.0.1", backend.port(), "ws"};
        config.path_prefix = current.prefix;
        websocket_proxy proxy(move(config));

        const string response = proxy_handshake(proxy, backend, raw_upgrade_request(current.path), true);
        ASSERT_TRUE(response.starts_with("HTTP/1.1 101")) << current.path.data();
        EXPECT_TRUE(backend.last_request().starts_with(current.expected_target)) << backend.last_request().data();
        backend.stop();
    }
}

TEST(WebSocketProxyTest, BackendResolutionAndConnectionFailures) {
    {
        recording_ws_backend unused("");
        websocket_proxy_config config;
        config.backend = {":::", ports(80), "ws"};
        config.path_prefix = "/ws";
        websocket_proxy proxy(move(config));

        const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway"));
        EXPECT_NE(response.find("WebSocket backend resolution failed"), string::npos);
    }
    {
        tcp_socket guard;
        guard.open(ip_family::inet4);
        const auto dead_endpoint = ip_address::parse("127.0.0.1", ports{0});
        ASSERT_TRUE(dead_endpoint.has_value());
        guard.bind(dead_endpoint.value());
        const auto bound = guard.local_endpoint();
        ASSERT_TRUE(bound.has_value());
        recording_ws_backend unused("");
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", bound->port(), "ws"};
        config.path_prefix = "/ws";
        websocket_proxy proxy(move(config));

        const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway"));
        EXPECT_NE(response.find("WebSocket backend connection failed"), string::npos);
    }
}

TEST(WebSocketProxyTest, HandshakeWriteBudgetExhausted) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback());
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    recording_ws_backend unused("");
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", endpoint->port(), "ws"};
    config.path_prefix = "/ws";
    config.handshake_timeout = milliseconds(0);
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway"));
    EXPECT_NE(response.find("WebSocket handshake write failed"), string::npos);
}

TEST(WebSocketProxyTest, RejectsMalformedBackendHandshake) {
    struct malformed_case {
        string response;
        string expected_body;
    };
    const malformed_case cases[] = {
            {"", "WebSocket handshake response failed"},
            {"NOTHTTP 200 OK\r\n\r\n", "WebSocket handshake response is malformed"},
            {"HTTP/1.1 abc\r\n\r\n", "WebSocket handshake response is malformed"},
            {"HTTP/1.1\r\n\r\n", "WebSocket handshake response is malformed"},
            {"HTTP/1.1 101\r\nBadHeader\r\n\r\n", "WebSocket handshake response is malformed"},
            {"HTTP/1.1 101\r\nBad Name: x\r\n\r\n", "WebSocket handshake response is malformed"},
    };
    for (const auto& current: cases) {
        recording_ws_backend backend(current.response);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", backend.port(), "ws"};
        config.path_prefix = "/ws";
        websocket_proxy proxy(move(config));

        const auto response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << current.response.data();
        EXPECT_NE(response.find(current.expected_body), string::npos) << response.data();
        backend.stop();
    }
}

TEST(WebSocketProxyTest, RejectsInvalidBackendHandshakeValidation) {
    const string accept = compute_websocket_accept(string_view("dGhlIHNhbXBsZSBub25jZQ=="));
    string with_accept = "HTTP/1.1 101 Switching Protocols\r\nSec-WebSocket-Accept: ";
    with_accept += accept;
    with_accept += "\r\n\r\n";
    string bad_upgrade = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: h2c\r\nConnection: Upgrade\r\n"
                         "Sec-WebSocket-Accept: ";
    bad_upgrade += accept;
    bad_upgrade += "\r\n\r\n";
    string bad_connection = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: close\r\n"
                            "Sec-WebSocket-Accept: ";
    bad_connection += accept;
    bad_connection += "\r\n\r\n";
    string missing_connection = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: ";
    missing_connection += accept;
    missing_connection += "\r\n\r\n";
    const string responses[] = {
            "HTTP/1.1 101 Switching Protocols\r\n\r\n",
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            "Sec-WebSocket-Accept: wrong\r\n\r\n",
            with_accept,
            missing_connection,
            bad_upgrade,
            bad_connection,
    };
    for (const auto& current: responses) {
        recording_ws_backend backend(current);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", backend.port(), "ws"};
        config.path_prefix = "/ws";
        websocket_proxy proxy(move(config));

        const auto response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << current.data();
        EXPECT_NE(response.find("WebSocket handshake validation failed"), string::npos) << response.data();
        backend.stop();
    }
    EXPECT_EQ(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(WebSocketProxyTest, ForwardsBackendRejectionResponse) {
    const string rejection = "HTTP/1.1 403 Forbidden\r\nContent-Type: text/plain\r\nContent-Length: 7\r\n\r\nblocked";
    recording_ws_backend backend(rejection);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 403 Forbidden"));
    EXPECT_NE(response.find("blocked"), string::npos);
    EXPECT_EQ(backend.connections(), 1);
    backend.stop();
}

TEST(WebSocketProxyTest, ForwardsHandshakeHeadersAndFiltersResponse) {
    const string response_headers = "X-Upstream: yes\r\nKeep-Alive: timeout=5\r\nSec-WebSocket-Protocol: chat\r\n";
    recording_ws_backend backend(upgrade_101_response(response_headers), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const string extra = "Origin: https://frontend.example\r\nSec-WebSocket-Protocol: chat\r\n"
                         "X-Custom: value\r\nCookie: a=b\r\nProxy-Authorization: Basic x\r\n"
                         "X-Forwarded-For: 198.51.100.1\r\nX-Forwarded-Proto: https\r\n"
                         "X-Forwarded-Host: spoofed.example\r\n";
    const string head = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo?x=1", extra), true);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();
    EXPECT_NE(head.find("X-Upstream: yes"), string::npos);
    EXPECT_NE(head.find("Sec-WebSocket-Protocol: chat"), string::npos);
    EXPECT_EQ(head.find("Keep-Alive:"), string::npos);
    EXPECT_NE(head.find("Upgrade: websocket\r\nConnection: Upgrade\r\n\r\n"), string::npos);

    const string forwarded = backend.last_request();
    EXPECT_TRUE(forwarded.starts_with("GET /echo?x=1 HTTP/1.1\r\n"));
    EXPECT_NE(forwarded.find("Host: 127.0.0.1:" + to_string(backend.port().value()) + "\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Origin: https://frontend.example\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Custom: value\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Cookie: a=b\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Sec-WebSocket-Protocol: chat\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Forwarded-For: 127.0.0.1\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Forwarded-Proto: http\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Forwarded-Host: frontend.example\r\n"), string::npos);
    EXPECT_EQ(forwarded.find("Proxy-Authorization:"), string::npos);
    EXPECT_EQ(forwarded.find("198.51.100.1"), string::npos);
    EXPECT_EQ(forwarded.find("spoofed.example"), string::npos);
    EXPECT_NE(forwarded.find("Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Upgrade: websocket\r\nConnection: Upgrade\r\n"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, RewritesOriginHostAndForwardedHeadersOptions) {
    {
        recording_ws_backend backend(upgrade_101_response(), true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", backend.port(), "ws"};
        config.path_prefix = "/ws";
        config.passthrough_host_header = true;
        config.rewrite_origin = true;
        websocket_proxy proxy(move(config));

        const auto head = proxy_handshake(
                proxy, backend, raw_upgrade_request("/ws/echo", "Origin: https://frontend.example\r\n"), true);
        ASSERT_TRUE(head.starts_with("HTTP/1.1 101"));
        const string forwarded = backend.last_request();
        EXPECT_NE(forwarded.find("Host: frontend.example\r\n"), string::npos);
        EXPECT_NE(forwarded.find("Origin: http://127.0.0.1:" + to_string(backend.port().value()) + "\r\n"),
                  string::npos);
        EXPECT_NE(forwarded.find("X-Forwarded-Host: frontend.example\r\n"), string::npos);
        backend.stop();
    }
    {
        recording_ws_backend backend(upgrade_101_response(), true);
        ASSERT_TRUE(backend.is_bound());
        backend.start();
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", backend.port(), "ws"};
        config.path_prefix = "/ws";
        config.origin_override = "https://forced.example";
        config.append_forwarded_headers = false;
        websocket_proxy proxy(move(config));

        const auto head = proxy_handshake(
                proxy, backend, raw_upgrade_request("/ws/echo", "Origin: https://frontend.example\r\n"), true);
        ASSERT_TRUE(head.starts_with("HTTP/1.1 101"));
        const string forwarded = backend.last_request();
        EXPECT_NE(forwarded.find("Origin: https://forced.example\r\n"), string::npos);
        EXPECT_EQ(forwarded.find("X-Forwarded-For:"), string::npos);
        EXPECT_EQ(forwarded.find("X-Forwarded-Proto:"), string::npos);
        EXPECT_EQ(forwarded.find("X-Forwarded-Host:"), string::npos);
        backend.stop();
    }
}

TEST(WebSocketProxyTest, SkipsUnsafeHeadersAndEmptyRemoteAddress) {
    recording_ws_backend backend(upgrade_101_response(), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    auto request = make_upgrade_request();
    request.remote_address.clear();
    request.headers["Bad Name"] = "x";
    request.headers["X-Unsafe"] = "a\nb";
    const string head = direct_upgrade_head(proxy, request, backend);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();

    const string forwarded = backend.last_request();
    EXPECT_NE(forwarded.find("X-Forwarded-Proto: http\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Forwarded-Host: frontend.example\r\n"), string::npos);
    EXPECT_EQ(forwarded.find("X-Forwarded-For:"), string::npos);
    EXPECT_EQ(forwarded.find("Bad Name:"), string::npos);
    EXPECT_EQ(forwarded.find("X-Unsafe:"), string::npos);
    EXPECT_EQ(forwarded.find("Origin:"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsInvalidRequestTargetAndForbiddenHost) {
    {
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", ports(1), "ws"};
        config.path_prefix = "/ws";
        websocket_proxy proxy(move(config));

        auto request = make_upgrade_request("/ws/\x01");
        const auto response = direct_upgrade_exchange(proxy, request);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 400 Bad Request")) << response.data();
        EXPECT_NE(response.find("Invalid WebSocket request target"), string::npos);

        auto query_request = make_upgrade_request("/ws/echo");
        query_request.query = "x=\x01";
        const auto query_response = direct_upgrade_exchange(proxy, query_request);
        EXPECT_TRUE(query_response.starts_with("HTTP/1.1 400 Bad Request")) << query_response.data();
    }
    {
        websocket_proxy_config config;
        config.backend = {"127.0.0.1", ports(1), "ws"};
        config.path_prefix = "/ws";
        config.allowed_targets = {"allowed.example"};
        websocket_proxy proxy(move(config));

        auto request = make_upgrade_request();
        const auto response = direct_upgrade_exchange(proxy, request);
        EXPECT_TRUE(response.starts_with("HTTP/1.1 403 Forbidden")) << response.data();
        EXPECT_NE(response.find("WebSocket target is not allowed"), string::npos);

        websocket_proxy_config open_config;
        open_config.backend = {"127.0.0.1", ports(1), "ws"};
        open_config.path_prefix = "";
        websocket_proxy open_proxy(move(open_config));
        auto denied = make_upgrade_request("/anything");
        denied.headers["Host"] = "allowed.example";
        const auto open_response = direct_upgrade_exchange(open_proxy, denied);
        EXPECT_TRUE(open_response.starts_with("HTTP/1.1 502 Bad Gateway")) << open_response.data();
    }
}

TEST(WebSocketProxyTest, ForwardsInitialBytesAfterBackendHandshake) {
    recording_ws_backend backend(upgrade_101_response() + "EXTRA-DATA", true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();
    tcp_socket client;
    client.open(ip_family::inet4);
    ASSERT_TRUE(client.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(client.set_receive_timeout(neforce::test::slow_timeout(milliseconds(500))));
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(client, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(client, pending, head_end));
    EXPECT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 101"));
    for (int attempt = 0; attempt < 50 && pending.find("EXTRA-DATA") == string::npos; ++attempt) {
        char buffer[256];
        const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
        if (!status) {
            continue;
        }
        if (*status <= 0) {
            break;
        }
        pending.append(buffer, static_cast<size_t>(*status));
    }
    EXPECT_NE(pending.find("EXTRA-DATA"), string::npos) << pending.data();
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, IdleRelayTimeoutClosesConnection) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.idle_timeout = neforce::test::slow_timeout(milliseconds(120));
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();
    tcp_socket client;
    client.open(ip_family::inet4);
    ASSERT_TRUE(client.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(client.set_receive_timeout(neforce::test::slow_timeout(milliseconds(500))));
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(client, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(client, pending, head_end));
    ASSERT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 101"));

    bool closed = false;
    const auto deadline = steady_clock::now() + neforce::test::slow_timeout(milliseconds(3000));
    while (!closed && steady_clock::now() < deadline) {
        char buffer[256];
        const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
        if (status && *status <= 0) {
            closed = true;
        }
    }
    EXPECT_TRUE(closed);
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, PropagatesHalfCloseAndRelaysControlFrames) {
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
    tcp_socket client;
    client.open(ip_family::inet4);
    ASSERT_TRUE(client.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(client.set_receive_timeout(milliseconds(1000)));
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(client, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(client, pending, head_end));
    ASSERT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 101"));

    ASSERT_TRUE(write_ws_frame(client, ws_op_ping, "probe", true));
    uint8_t opcode = 0;
    string payload;
    ASSERT_TRUE(read_ws_frame(client, opcode, payload));
    EXPECT_EQ(opcode, ws_op_pong);
    EXPECT_EQ(payload, "probe");

    ASSERT_TRUE(write_ws_frame(client, ws_op_text, "raw frame", true));
    ASSERT_TRUE(read_ws_frame(client, opcode, payload));
    EXPECT_EQ(opcode, ws_op_text);
    EXPECT_EQ(payload, "raw frame");

    static_cast<void>(client.shutdown_send());
    bool closed = false;
    const auto deadline = steady_clock::now() + milliseconds(3000);
    while (!closed && steady_clock::now() < deadline) {
        char buffer[256];
        const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
        if (status && *status <= 0) {
            closed = true;
        }
    }
    EXPECT_TRUE(closed);
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsTlsBackendWithInvalidCaFile) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback());
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    recording_ws_backend unused("");
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", endpoint->port(), "wss"};
    config.path_prefix = "/ws";
    config.ca_file = path("/nonexistent/ca.pem");
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket backend connection failed"), string::npos);
}

TEST(WebSocketProxyTest, RelaysThroughTlsBackendWithoutVerification) {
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
    config.verify_backend_ssl = false;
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
    ASSERT_TRUE(client.send_text("unverified upstream"));
    const auto message = client.receive(milliseconds(3000));
    ASSERT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, "unverified upstream");
    client.close();
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsBackendHandshakeHeaderWithEmptyName) {
    recording_ws_backend backend("HTTP/1.1 101\r\n: x\r\n\r\n");
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket handshake response is malformed"), string::npos) << response.data();
    backend.stop();
}

TEST(WebSocketProxyTest, ForwardsTabbedHeaderAndParsesCommaTokens) {
    recording_ws_backend backend(upgrade_101_response(), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    auto request = make_upgrade_request();
    request.set_header("Upgrade", "h2c, websocket");
    request.set_header("Connection", "keep-alive, Upgrade");
    request.set_header("X-Tab", "a\tb");
    const string head = direct_upgrade_head(proxy, request, backend);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();
    const string forwarded = backend.last_request();
    EXPECT_NE(forwarded.find("X-Tab: a\tb\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Upgrade: websocket\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Connection: Upgrade\r\n"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsOversizedBackendHandshakeHead) {
    recording_ws_backend backend(string(70000, 'x'));
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket handshake response failed"), string::npos) << response.data();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsTlsBackendConnectionFailure) {
    ports dead_port{0u};
    {
        recording_ws_backend probe("");
        dead_port = probe.port();
    }
    recording_ws_backend unused("");
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", dead_port, "wss"};
    config.path_prefix = "/ws";
    config.verify_backend_ssl = false;
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket backend connection failed"), string::npos) << response.data();
}

TEST(WebSocketProxyTest, RelaySendTimeoutAbortsInitialBackendBytes) {
    recording_ws_backend backend(upgrade_101_response() + "EXTRA-DATA", true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.send_timeout = milliseconds(0);
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();
    tcp_socket client;
    client.open(ip_family::inet4);
    ASSERT_TRUE(client.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(client.set_receive_timeout(neforce::test::slow_timeout(milliseconds(500))));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(client, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(client, pending, head_end));
    EXPECT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 101"));
    string extra;
    bool closed = false;
    const auto deadline = steady_clock::now() + neforce::test::slow_timeout(milliseconds(3000));
    while (!closed && steady_clock::now() < deadline) {
        char buffer[256];
        const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
        if (status && *status > 0) {
            extra.append(buffer, static_cast<size_t>(*status));
        } else if (status && *status <= 0) {
            closed = true;
        }
    }
    EXPECT_TRUE(closed);
    EXPECT_EQ(extra.find("EXTRA-DATA"), string::npos);
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RelaySendTimeoutAbortsClientFrames) {
    recording_ws_backend backend(upgrade_101_response(), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.send_timeout = milliseconds(0);
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();
    tcp_socket client;
    client.open(ip_family::inet4);
    ASSERT_TRUE(client.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(client.set_receive_timeout(neforce::test::slow_timeout(milliseconds(500))));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(client, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(client, pending, head_end));
    ASSERT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 101"));

    ASSERT_TRUE(write_ws_frame(client, ws_op_text, "blocked", true));
    bool closed = false;
    const auto deadline = steady_clock::now() + neforce::test::slow_timeout(milliseconds(3000));
    while (!closed && steady_clock::now() < deadline) {
        char buffer[256];
        const auto status = client.receive_with_status(memory_view<char>(buffer, sizeof(buffer)));
        if (status && *status <= 0) {
            closed = true;
        }
    }
    EXPECT_TRUE(closed);
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, ForwardsTokenHeadersAndSkipsFramingAndUnsafeValues) {
    recording_ws_backend backend(upgrade_101_response(), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    auto request = make_upgrade_request();
    request.headers["Content-Length"] = "0";
    request.headers["Expect"] = "100-continue";
    request.headers["X-Del"] = string("a\x7F", 2);
    request.headers["x-lower"] = "ok";
    request.headers["X-Token!#$%&'*+-.^_`|~"] = "ok";
    const string head = direct_upgrade_head(proxy, request, backend);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();

    const string forwarded = backend.last_request();
    EXPECT_EQ(forwarded.find("Content-Length:"), string::npos);
    EXPECT_EQ(forwarded.find("Expect:"), string::npos);
    EXPECT_EQ(forwarded.find("X-Del:"), string::npos);
    EXPECT_NE(forwarded.find("x-lower: ok\r\n"), string::npos);
    EXPECT_NE(forwarded.find("X-Token!#$%&'*+-.^_`|~: ok\r\n"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, FiltersHopByHopHeadersFromBackendResponse) {
    const string response_headers = "X-Upstream: yes\r\nContent-Length: 0\r\nTransfer-Encoding: chunked\r\n"
                                    "Keep-Alive: timeout=5\r\nProxy-Connection: keep-alive\r\n"
                                    "Proxy-Authenticate: Basic realm=x\r\nProxy-Authorization: Basic x\r\n"
                                    "TE: trailers\r\nTrailer: X-Sum\r\nSec-WebSocket-Protocol: chat\r\n"
                                    "x-token!#$%&'*+-.^_`|~: ok\r\n";
    recording_ws_backend backend(upgrade_101_response(response_headers), true);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const string head = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();
    EXPECT_NE(head.find("X-Upstream: yes\r\n"), string::npos);
    EXPECT_NE(head.find("Sec-WebSocket-Protocol: chat\r\n"), string::npos);
    EXPECT_NE(head.find("x-token!#$%&'*+-.^_`|~: ok\r\n"), string::npos);
    EXPECT_EQ(head.find("Content-Length:"), string::npos);
    EXPECT_EQ(head.find("Transfer-Encoding:"), string::npos);
    EXPECT_EQ(head.find("Keep-Alive:"), string::npos);
    EXPECT_EQ(head.find("Proxy-Connection:"), string::npos);
    EXPECT_EQ(head.find("Proxy-Authenticate:"), string::npos);
    EXPECT_EQ(head.find("Proxy-Authorization:"), string::npos);
    EXPECT_EQ(head.find("TE:"), string::npos);
    EXPECT_EQ(head.find("Trailer:"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, ForwardsSplitBackendRejectionBody) {
    const string rejection = "HTTP/1.1 403 Forbidden\r\nContent-Type: text/plain\r\nContent-Length: 7\r\n\r\nblocked";
    const size_t head_end = rejection.find("\r\n\r\n") + 4;
    recording_ws_backend backend(rejection, false, ip_family::inet4, head_end, milliseconds{30});
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const string response = proxy_handshake(proxy, backend, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 403 Forbidden")) << response.data();
    EXPECT_NE(response.find("blocked"), string::npos);
    EXPECT_EQ(backend.connections(), 1);
    backend.stop();
}

TEST(WebSocketProxyTest, RelaysThroughIpv6BackendWithBracketedAuthority) {
    if (!proxy_ipv6_loopback_available()) {
        GTEST_SKIP() << "IPv6 loopback is not available";
    }
    recording_ws_backend backend(upgrade_101_response(), true, ip_family::inet6);
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"::1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.rewrite_origin = true;
    websocket_proxy proxy(move(config));

    const string head = proxy_handshake(proxy, backend,
                                        raw_upgrade_request("/ws/echo", "Origin: https://frontend.example\r\n"), true);
    ASSERT_TRUE(head.starts_with("HTTP/1.1 101")) << head.data();
    const string forwarded = backend.last_request();
    const string authority = "[::1]:" + to_string(backend.port().value());
    EXPECT_NE(forwarded.find("Host: " + authority + "\r\n"), string::npos);
    EXPECT_NE(forwarded.find("Origin: http://" + authority + "\r\n"), string::npos);
    backend.stop();
}

TEST(WebSocketProxyTest, TlsFrontendForwardsHttpsProtoHeader) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context listener(ssl_method::tls_server);
    ASSERT_TRUE(listener.load_certificate(certificate, key));
    recording_ws_backend backend("", true);
    backend.enable_dynamic_handshake();
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));
    reactor server_ctx;
    http_server server(ports(0u), server_ctx, move(listener), 2);
    proxy.install(server);
    ASSERT_TRUE(server.start());

    reactor client_ctx;
    websocket_client client(client_ctx);
    auto client_options = ws_client_options();
    client_options.verify_ssl = false;
    client_options.close_timeout = milliseconds{100};
    ASSERT_NO_THROW(client.connect("wss://127.0.0.1:" + to_string(server.port().value()) + "/ws/echo", client_options));
    ASSERT_TRUE(client.is_open());
    const string forwarded = backend.last_request();
    EXPECT_NE(forwarded.find("X-Forwarded-Proto: https\r\n"), string::npos);
    client.close();
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    server.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsTlsBackendWithInvalidCaPath) {
    tcp_acceptor listener;
    listener.open(ip_address::loopback());
    const auto endpoint = listener.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    recording_ws_backend unused("");
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", endpoint->port(), "wss"};
    config.path_prefix = "/ws";
    config.ca_path = path("/nonexistent/ca-directory");
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket backend connection failed"), string::npos);
}

TEST(WebSocketProxyTest, FailsHandshakeWriteWhenBackendStopsReading) {
    if (neforce::test::running_on_valgrind()) {
        GTEST_SKIP() << "timing-sensitive WebSocket handshake failure is skipped under Valgrind";
    }
    tcp_acceptor closer;
    closer.open(ip_address::loopback());
    const int receive_buffer = 4096;
    static_cast<void>(
            closer.set_option(socket_base::level::socket, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer)));
    closer.set_nonblocking(true);
    const auto endpoint = closer.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread backend_thread([&closer, &stop] {
        const auto deadline = steady_clock::now() + milliseconds(2000);
        while (!stop.load(memory_order_relaxed) && steady_clock::now() < deadline) {
            try {
                auto accepted = closer.accept_nonblock();
                if (accepted) {
                    linger reset{};
                    reset.l_onoff = 1;
                    reset.l_linger = 0;
                    static_cast<void>(
                            accepted->set_option(socket_base::level::socket, SO_LINGER, &reset, sizeof(reset)));
                    accepted->close();
                    return;
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                }
            } catch (const exception&) {
                return;
            }
            this_thread::yield();
        }
    });
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", endpoint->port(), "ws"};
    config.path_prefix = "/ws";
    config.handshake_timeout = milliseconds{2000};
    websocket_proxy proxy(move(config));

    auto request = make_upgrade_request();
    request.headers["X-Huge"] = string(8 * 1024 * 1024, 'a');
    const auto response = direct_upgrade_exchange(proxy, request);
    stop.store(true, memory_order_relaxed);
    backend_thread.join();
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    EXPECT_NE(response.find("WebSocket handshake write failed"), string::npos);
}

TEST(WebSocketProxyTest, RejectsTlsBackendWithoutTrustedCa) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context listener(ssl_method::tls_server);
    ASSERT_TRUE(listener.load_certificate(certificate, key));
    reactor backend_ctx;
    http_server backend(ports(0u), backend_ctx, move(listener), 2);
    ASSERT_TRUE(backend.start());
    recording_ws_backend unused("");
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "wss"};
    config.path_prefix = "/ws";
    websocket_proxy proxy(move(config));

    const auto response = proxy_handshake(proxy, unused, raw_upgrade_request("/ws/echo"), true);
    EXPECT_TRUE(response.starts_with("HTTP/1.1 502 Bad Gateway")) << response.data();
    backend.stop();
}

TEST(WebSocketProxyTest, RejectsBeyondConnectionCapacity) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.worker_threads = 1;
    config.max_connections = 1;
    websocket_proxy proxy(move(config));

    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    reactor client_ctx;
    websocket_client first(client_ctx);
    first.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
    ASSERT_TRUE(first.is_open());

    tcp_socket second;
    second.open(ip_family::inet4);
    ASSERT_TRUE(second.connect(ip_address::loopback(gateway.port()), milliseconds(2000)));
    try {
        static_cast<void>(second.set_receive_timeout(milliseconds(3000)));
    } catch (const exception&) {
    }
    ASSERT_TRUE(send_bytes(second, raw_upgrade_request("/ws/echo").view()));
    string pending;
    size_t head_end = 0;
    ASSERT_TRUE(receive_http_head(second, pending, head_end));
    EXPECT_TRUE(string(pending.view(0, head_end + 4)).starts_with("HTTP/1.1 503")) << pending.data();

    first.close();
    try {
        second.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 200 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, RelaysLargeTlsPayloadWithSmallBuffer) {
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
    config.verify_backend_ssl = false;
    config.relay_buffer_size = byte_size{1024};
    websocket_proxy proxy(move(config));
    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    reactor client_ctx;
    websocket_client client(client_ctx);
    client.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
    ASSERT_TRUE(client.is_open());
    const string payload(7000, 'x');
    ASSERT_TRUE(client.send_text(payload.view()));
    const auto message = client.receive(milliseconds(5000));
    ASSERT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, payload);
    client.close();
    gateway.stop();
    backend.stop();
}

TEST(WebSocketProxyTest, CapacitySlotReleasedAfterDisconnect) {
    raw_ws_echo_backend backend;
    ASSERT_TRUE(backend.is_bound());
    backend.start();
    websocket_proxy_config config;
    config.backend = {"127.0.0.1", backend.port(), "ws"};
    config.path_prefix = "/ws";
    config.worker_threads = 1;
    config.max_connections = 1;
    websocket_proxy proxy(move(config));
    proxy_gateway gateway(proxy);
    ASSERT_TRUE(gateway.is_bound());
    gateway.start();

    {
        reactor client_ctx;
        websocket_client first(client_ctx);
        first.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
        ASSERT_TRUE(first.is_open());
        first.close();
    }
    for (int attempt = 0; attempt < 400 && backend.active_connections() > 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    this_thread::sleep_for_ms(50);
    reactor second_ctx;
    websocket_client second(second_ctx);
    second.connect(ws_url(gateway.port(), "/ws/echo"), ws_client_options());
    EXPECT_TRUE(second.is_open());
    second.close();
    gateway.stop();
    backend.stop();
}
