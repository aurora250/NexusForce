#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include <helper/http_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    int stress_scale() {
        const string configured = environment::get("NEFORCE_HTTP_STRESS_SCALE");
        if (configured.empty()) {
            return 1;
        }
        try {
            const int value = to_int32(configured.view());
            if (value < 1) {
                return 1;
            }
            return value > 8 ? 8 : value;
        } catch (...) {
            return 1;
        }
    }

    struct reactor_loop {
        reactor& context;
        thread worker;

        explicit reactor_loop(reactor& ctx) :
        context(ctx),
        worker([this] { context.run(); }) {}

        ~reactor_loop() { stop(); }

        void stop() {
            context.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }
    };

    struct thread_errors {
        mutex mutex_;
        vector<string> messages;

        void add(const string& message) {
            lock<mutex> guard(mutex_);
            messages.push_back(message);
        }

        size_t size() const { return messages.size(); }

        string first() const { return messages.empty() ? string{} : messages.front(); }
    };

    bool connect_loopback(tcp_socket& socket, const ports port) {
        socket.open(ip_family::inet4);
        const auto endpoint = ip_address::parse("127.0.0.1", port);
        if (!endpoint.has_value()) {
            return false;
        }
        socket.set_receive_timeout(milliseconds{6000});
        socket.set_send_timeout(milliseconds{6000});
        return socket.connect(endpoint.value(), milliseconds{3000});
    }

    string read_http_head(tcp_socket& socket, string& buffer) {
        for (;;) {
            const size_t pos = buffer.find("\r\n\r\n");
            if (pos != string::npos) {
                const string head = string(buffer.view(0, pos + 4));
                buffer.erase(0, pos + 4);
                return head;
            }
            char chunk[4096];
            const ssize_t n = socket.receive(memory_view<char>(chunk, sizeof(chunk)));
            if (n <= 0) {
                return {};
            }
            buffer.append(chunk, static_cast<size_t>(n));
        }
    }

    bool read_http_response(tcp_socket& socket, string& buffer, string& body) {
        const string head = read_http_head(socket, buffer);
        if (head.empty()) {
            return false;
        }
        const size_t length_header = head.find("Content-Length:");
        if (length_header == string::npos) {
            body.clear();
            return true;
        }
        const size_t line_end = head.find("\r\n", length_header);
        string_view value = head.view(length_header + 15, line_end - length_header - 15);
        value = value.trim();
        size_t length = 0;
        try {
            length = static_cast<size_t>(to_int32(value));
        } catch (...) {
            return false;
        }
        while (buffer.size() < length) {
            char chunk[4096];
            const ssize_t n = socket.receive(memory_view<char>(chunk, sizeof(chunk)));
            if (n <= 0) {
                return false;
            }
            buffer.append(chunk, static_cast<size_t>(n));
        }
        body = buffer.view(0, length);
        buffer.erase(0, length);
        return true;
    }

    string read_until_close(tcp_socket& socket) {
        string response;
        char chunk[4096];
        for (;;) {
            const ssize_t n = socket.receive(memory_view<char>(chunk, sizeof(chunk)));
            if (n <= 0) {
                break;
            }
            response.append(chunk, static_cast<size_t>(n));
        }
        return response;
    }

    class ws_connection {
    public:
        bool connect_and_handshake(const ports port) {
            if (!connect_loopback(socket_, port)) {
                return false;
            }
            const string key = base64_encode(
                    byte_vector{'s', 't', 'r', 'e', 's', 's', '-', 'w', 's', '!', '1', '2', '3', '4', '5', '6'});
            const string request = "GET /stress HTTP/1.1\r\nHost: 127.0.0.1:" + to_string(port.value()) +
                                   "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                                   "\r\nSec-WebSocket-Version: 13\r\n\r\n";
            socket_.send_all(memory_view<const char>(request.data(), request.size()));
            string buffer;
            const string head = read_http_head(socket_, buffer);
            return head.starts_with("HTTP/1.1 101");
        }

        bool send_text(const string& payload) {
            string frame;
            frame += static_cast<char>(0x81);
            const size_t length = payload.size();
            if (length < 126) {
                frame += static_cast<char>(0x80u | static_cast<uint8_t>(length));
            } else if (length <= 0xFFFF) {
                frame += static_cast<char>(0x80u | 126u);
                frame += static_cast<char>((length >> 8) & 0xFF);
                frame += static_cast<char>(length & 0xFF);
            } else {
                frame += static_cast<char>(0x80u | 127u);
                for (int shift = 56; shift >= 0; shift -= 8) {
                    frame += static_cast<char>((length >> shift) & 0xFF);
                }
            }
            const char mask[4] = {static_cast<char>(0x12), static_cast<char>(0x34), static_cast<char>(0x56),
                                  static_cast<char>(0x78)};
            frame.append(mask, 4);
            for (size_t i = 0; i < payload.size(); ++i) {
                frame += static_cast<char>(payload[i] ^ mask[i % 4]);
            }
            socket_.send_all(memory_view<const char>(frame.data(), frame.size()));
            return true;
        }

        bool receive_exact(char* data, const size_t size) {
            size_t received = 0;
            while (received < size) {
                const ssize_t n = socket_.receive(memory_view<char>(data + received, size - received));
                if (n <= 0) {
                    return false;
                }
                received += static_cast<size_t>(n);
            }
            return true;
        }

        bool read_text(string& payload) {
            char header[2];
            if (!receive_exact(header, 2)) {
                return false;
            }
            const uint8_t opcode = static_cast<uint8_t>(header[0]) & 0x0Fu;
            if (opcode != 0x1u) {
                return false;
            }
            uint64_t length = static_cast<uint8_t>(header[1]) & 0x7Fu;
            if (length == 126) {
                char ext[2];
                if (!receive_exact(ext, 2)) {
                    return false;
                }
                length = (static_cast<uint64_t>(static_cast<uint8_t>(ext[0])) << 8) | static_cast<uint8_t>(ext[1]);
            } else if (length == 127) {
                char ext[8];
                if (!receive_exact(ext, 8)) {
                    return false;
                }
                length = 0;
                for (int i = 0; i < 8; ++i) {
                    length = (length << 8) | static_cast<uint8_t>(ext[i]);
                }
            }
            string body;
            body.resize(static_cast<size_t>(length));
            if (!receive_exact(body.data(), body.size())) {
                return false;
            }
            payload = move(body);
            return true;
        }

        void close() { socket_.close(); }

    private:
        tcp_socket socket_;
    };

    class h2c_client_case {
    public:
        h2c_client_case(const ports port, const int requests) :
        port_(port),
        requests_(requests) {}

        void run(thread_errors& errors, const int worker_id) {
            try {
                for (int i = 0; i < requests_; ++i) {
                    reactor client_ioc;
                    http_client::config config;
                    config.preferred = http_client::protocol_preference::http2;
                    config.fallback_to_http1 = false;
                    config.keep_alive = false;
                    config.connect_timeout = milliseconds{3000};
                    config.receive_timeout = milliseconds{5000};
                    http_client client(client_ioc, config);
                    const string url = "http://127.0.0.1:" + to_string(port_.value()) + "/h2c";
                    const auto response = client.get(url);
                    if (!response.is_success() || response.http_version_major != 2 || response.body != "h2c-ok") {
                        errors.add("h2c worker " + to_string(worker_id) + " request " + to_string(i) +
                                   " failed: status=" + to_string(static_cast<int>(response.status)) +
                                   " version=" + to_string(response.http_version_major) +
                                   " body=" + string(response.body) + " error=" + string(response.error_message));
                        return;
                    }
                    client.close();
                }
            } catch (const exception& e) {
                errors.add("h2c worker " + to_string(worker_id) + " exception: " + string(e.what()));
            } catch (...) {
                errors.add("h2c worker " + to_string(worker_id) + " unknown exception");
            }
        }

    private:
        ports port_;
        int requests_;
    };

    class h2_tls_client_case {
    public:
        h2_tls_client_case(const ports port, const int requests) :
        port_(port),
        requests_(requests) {}

        void run(thread_errors& errors, const int worker_id) {
            try {
                for (int i = 0; i < requests_; ++i) {
                    reactor client_ioc;
                    http_client::config config;
                    config.preferred = http_client::protocol_preference::http2;
                    config.fallback_to_http1 = false;
                    config.keep_alive = false;
                    config.verify_ssl = false;
                    config.connect_timeout = milliseconds{3000};
                    config.receive_timeout = milliseconds{5000};
                    http_client client(client_ioc, config);
                    const string url = "https://localhost:" + to_string(port_.value()) + "/tls";
                    const auto response = client.get(url);
                    if (!response.is_success() || response.http_version_major != 2 || response.body != "tls-ok") {
                        errors.add("h2tls worker " + to_string(worker_id) + " request " + to_string(i) +
                                   " failed: status=" + to_string(static_cast<int>(response.status)) +
                                   " version=" + to_string(response.http_version_major) +
                                   " body=" + string(response.body) + " error=" + string(response.error_message));
                        return;
                    }
                    client.close();
                }
            } catch (const exception& e) {
                errors.add("h2tls worker " + to_string(worker_id) + " exception: " + string(e.what()));
            } catch (...) {
                errors.add("h2tls worker " + to_string(worker_id) + " unknown exception");
            }
        }

    private:
        ports port_;
        int requests_;
    };

    size_t open_fd_count() {
#ifdef NEFORCE_PLATFORM_LINUX
        const path_tree tree = path_tree::scan(path("/proc/self/fd"), path_tree::scan_options{});
        if (tree.empty() || tree.root() == nullptr) {
            return 0;
        }
        return tree.root()->child_count();
#else
        return 0;
#endif
    }

    size_t resident_kb() {
#ifdef NEFORCE_PLATFORM_LINUX
        file input;
        if (!input.open(path("/proc/self/status"), false, file_access::read)) {
            return 0;
        }
        const string data = input.read();
        const size_t pos = data.find("VmRSS:");
        if (pos == string::npos) {
            return 0;
        }
        const size_t end = data.find('\n', pos);
        size_t begin = pos + 6;
        while (begin < end && (data[begin] == ' ' || data[begin] == '\t')) {
            ++begin;
        }
        size_t stop = begin;
        while (stop < end && data[stop] >= '0' && data[stop] <= '9') {
            ++stop;
        }
        if (stop == begin) {
            return 0;
        }
        return static_cast<size_t>(to_int32(data.view(begin, stop - begin)));
#else
        return 0;
#endif
    }

    bool load_test_certificate(ssl_context& context) {
        path cert;
        path key;
        if (!test::resolve_test_certificate(cert, key)) {
            return false;
        }
        return context.load_certificate(cert, key);
    }
} // namespace

TEST(HttpStress, H2cUpgradeConcurrentReconnect) {
    const int scale = stress_scale();
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 4);
    server.max_h2c_upgrades = 256;
    server.max_h2_connections = 512;
    server.router().get("/h2c", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "h2c-ok";
    });
    ASSERT_TRUE(server.start());
    reactor_loop server_loop(server_ioc);
    const ports port = server.port();

    thread_errors errors;
    vector<thread> workers;
    const int clients = 12 * scale;
    for (int i = 0; i < clients; ++i) {
        workers.push_back(thread([&, i] { h2c_client_case(port, 6 * scale).run(errors, i); }));
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_TRUE(errors.size() == 0) << errors.first().data();
    server.stop();
    server_loop.stop();
    EXPECT_EQ(server.active_connections(), 0u);
}

TEST(HttpStress, H2TlsConcurrentHandshake) {
    ssl_context server_context(ssl_method::tls_server);
    if (!load_test_certificate(server_context)) {
        GTEST_SKIP() << "test certificate unavailable";
    }
    const int scale = stress_scale();
    reactor server_ioc;
    http_server server(ports(0), server_ioc, move(server_context), 4);
    server.router().get("/tls", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "tls-ok";
    });
    ASSERT_TRUE(server.start());
    reactor_loop server_loop(server_ioc);
    const ports port = server.port();

    thread_errors errors;
    vector<thread> workers;
    const int clients = 12 * scale;
    for (int i = 0; i < clients; ++i) {
        workers.push_back(thread([&, i] { h2_tls_client_case(port, 6 * scale).run(errors, i); }));
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_TRUE(errors.size() == 0) << errors.first().data();
    server.stop();
    server_loop.stop();
    EXPECT_EQ(server.active_connections(), 0u);
}

TEST(HttpStress, WebSocketMultiConnectionMessages) {
    const int scale = stress_scale();
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 4);
    server.websocket().route("/stress", [](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& message, websocket_opcode) {
            if (const auto current = weak.lock()) {
                current->send("echo:" + message);
            }
        });
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    thread_errors errors;
    vector<thread> workers;
    const int connections = 16 * scale;
    for (int i = 0; i < connections; ++i) {
        workers.push_back(thread([&, i] {
            try {
                ws_connection connection;
                if (!connection.connect_and_handshake(port)) {
                    errors.add("ws " + to_string(i) + " handshake failed");
                    return;
                }
                for (int n = 0; n < 10 * scale; ++n) {
                    const string message = "worker-" + to_string(i) + "-message-" + to_string(n);
                    connection.send_text(message);
                    string echo;
                    if (!connection.read_text(echo) || echo != "echo:" + message) {
                        errors.add("ws " + to_string(i) + " message " + to_string(n) + " echo mismatch");
                        return;
                    }
                }
                connection.close();
            } catch (const exception& e) {
                errors.add("ws " + to_string(i) + " exception: " + string(e.what()));
            } catch (...) {
                errors.add("ws " + to_string(i) + " unknown exception");
            }
        }));
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_TRUE(errors.size() == 0) << errors.first().data();
    for (int i = 0; i < 200 && server.websocket().session_count() != 0; ++i) {
        server.websocket().sweep_sessions();
        this_thread::sleep_for_ms(5);
    }
    server.websocket().stop();
    server.stop();
    EXPECT_EQ(server.active_connections(), 0u);
}

TEST(HttpStress, SlowClientLargeBodyKeepAlive) {
    const int scale = stress_scale();
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 4);
    server.router().post("/upload", [](http_request& request, http_response& response) {
        response.status = http_status::ok;
        response.body = to_string(request.body.size());
    });
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    server.router().get("/large", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = string(512 * 1024, 'L');
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    thread_errors errors;
    vector<thread> workers;
    const int clients = 8 * scale;
    for (int i = 0; i < clients; ++i) {
        workers.push_back(thread([&, i] {
            try {
                tcp_socket slow;
                if (!connect_loopback(slow, port)) {
                    errors.add("slow client connect failed");
                    return;
                }
                const size_t body_size = 256 * 1024;
                const string head =
                        "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: " + to_string(body_size) +
                        "\r\nConnection: close\r\n\r\n";
                slow.send_all(memory_view<const char>(head.data(), head.size()));
                const string chunk(16 * 1024, 's');
                for (size_t sent = 0; sent < body_size; sent += chunk.size()) {
                    slow.send_all(memory_view<const char>(chunk.data(), min(chunk.size(), body_size - sent)));
                    this_thread::sleep_for_ms(2);
                }
                const string slow_response = read_until_close(slow);
                if (!slow_response.starts_with("HTTP/1.1 200") || !slow_response.contains(to_string(body_size))) {
                    errors.add("slow client bad response for worker " + to_string(i));
                    return;
                }
                slow.close();

                tcp_socket keep;
                if (!connect_loopback(keep, port)) {
                    errors.add("keep-alive connect failed");
                    return;
                }
                for (int n = 0; n < 3; ++n) {
                    const string request = "GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n";
                    keep.send_all(memory_view<const char>(request.data(), request.size()));
                    string buffer;
                    string response_body;
                    if (!read_http_response(keep, buffer, response_body) || response_body != "ok") {
                        errors.add("keep-alive response failed for worker " + to_string(i));
                        return;
                    }
                }
                const string large_request = "GET /large HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
                keep.send_all(memory_view<const char>(large_request.data(), large_request.size()));
                const string large_response = read_until_close(keep);
                if (large_response.size() < 512 * 1024 || !large_response.starts_with("HTTP/1.1 200")) {
                    errors.add("large response failed for worker " + to_string(i));
                    return;
                }
                keep.close();
            } catch (const exception& e) {
                errors.add("slow worker " + to_string(i) + " exception: " + string(e.what()));
            } catch (...) {
                errors.add("slow worker " + to_string(i) + " unknown exception");
            }
        }));
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_TRUE(errors.size() == 0) << errors.first().data();
    server.stop();
    EXPECT_EQ(server.active_connections(), 0u);
}

TEST(HttpStress, RequestCancellationAndResourceStability) {
    const int scale = stress_scale();
    const size_t fds_before = open_fd_count();
    const size_t rss_before = resident_kb();
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 4);
    server.router().get("/stream", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](http_response::body_writer writer) {
            const string chunk(16 * 1024, 'c');
            for (int i = 0; i < 16; ++i) {
                if (!writer(chunk.view())) {
                    break;
                }
                this_thread::sleep_for_ms(2);
            }
        };
    });
    server.router().get("/ok", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "ok";
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();

    thread_errors errors;
    vector<thread> workers;
    const int clients = 8 * scale;
    for (int i = 0; i < clients; ++i) {
        workers.push_back(thread([&, i] {
            try {
                reactor client_ioc;
                http_client::config config;
                config.preferred = http_client::protocol_preference::http1_1;
                config.keep_alive = false;
                http_client client(client_ioc, config);
                http_client_request request;
                request.method = http_method::GET();
                request.scheme = "http";
                request.host = "127.0.0.1";
                request.port = port;
                request.path = "/stream";
                http_stream_handle handle;
                http_stream_observer observer;
                observer.on_headers = [&](const http_client_response&) { handle.abort(); };
                observer.on_data = [](string_view) { return true; };
                const auto cancelled = client.request_stream(request, observer, &handle);
                if (cancelled.stream_completion != http_stream_completion::cancelled) {
                    errors.add("cancel worker " + to_string(i) + " did not cancel");
                    return;
                }
                const string url = "http://127.0.0.1:" + to_string(port.value()) + "/ok";
                const auto next = client.get(url);
                if (!next.is_success() || next.body != "ok") {
                    errors.add("cancel worker " + to_string(i) + " follow-up failed");
                }
                client.close();
            } catch (const exception& e) {
                errors.add("cancel worker " + to_string(i) + " exception: " + string(e.what()));
            } catch (...) {
                errors.add("cancel worker " + to_string(i) + " unknown exception");
            }
        }));
    }
    for (auto& worker: workers) {
        worker.join();
    }
    EXPECT_TRUE(errors.size() == 0) << errors.first().data();
    server.stop();
    EXPECT_EQ(server.active_connections(), 0u);
    for (int i = 0; i < 200 && server.active_connections() != 0; ++i) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(server.active_connections(), 0u);
    const size_t fds_after = open_fd_count();
    const size_t rss_after = resident_kb();
    EXPECT_LE(fds_after, fds_before + 16);
    EXPECT_LE(rss_after, rss_before + 256 * 1024);
}
