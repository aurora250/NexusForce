#include "../../../../../src/network/http/websocket/websocket_internal.hpp"
#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/network/http/websocket/websocket_client.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace http;
using neforce::test::read_request_head;
using neforce::test::resolve_test_certificate;

namespace {
    constexpr auto test_max_message_size = 16_MB;

    websocket_client::options fast_options() {
        websocket_client::options opts;
        opts.connect_timeout = milliseconds(2000);
        opts.send_timeout = milliseconds(2000);
        opts.receive_timeout = milliseconds(2000);
        opts.close_timeout = milliseconds(500);
        return opts;
    }

    class loopback_ws_server {
    public:
        loopback_ws_server() {
            acceptor_.open(ip_address::loopback());
            const auto bound = acceptor_.local_endpoint();
            if (bound.has_value()) {
                port_ = bound->port();
            }
        }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        NEFORCE_NODISCARD string url(const string& path = "/") const {
            return "ws://127.0.0.1:" + to_string(port_.value()) + path;
        }

        NEFORCE_NODISCARD tcp_socket accept() { return acceptor_.accept(); }

    private:
        tcp_acceptor acceptor_;
        ports port_{0u};
    };

    class thread_joiner {
    public:
        explicit thread_joiner(thread& target) :
        target_(target) {}

        ~thread_joiner() {
            if (target_.joinable()) {
                target_.join();
            }
        }

        thread_joiner(const thread_joiner&) = delete;
        thread_joiner& operator=(const thread_joiner&) = delete;

    private:
        thread& target_;
    };

    void raw_send(tcp_socket& sock, const string_view data) {
        sock.send_all(memory_view<const char>(data.data(), data.size()));
    }

    void raw_send(tcp_socket& sock, const byte_vector& data) {
        sock.send_all(memory_view<const char>(reinterpret_cast<const char*>(data.data()), data.size()));
    }

    flat_unordered_map<string, string> parse_request_headers(const string& request) {
        flat_unordered_map<string, string> headers;
        const size_t head_end = request.find("\r\n\r\n");
        const string_view head(request.data(), head_end == string::npos ? request.size() : head_end);
        const size_t first_line_end = head.find("\r\n");
        if (first_line_end == string_view::npos) {
            return headers;
        }

        size_t position = first_line_end + 2;
        while (position < head.size()) {
            const size_t line_end = head.find("\r\n", position);
            const string_view line =
                    line_end == string_view::npos ? head.tail(position) : head.view(position, line_end - position);
            const size_t colon = line.find(':');
            if (colon != string_view::npos) {
                string name = string(line.head(colon).trim());
                name.lowercase();
                headers.emplace(move(name), string(line.tail(colon + 1).trim()));
            }
            if (line_end == string_view::npos) {
                break;
            }
            position = line_end + 2;
        }
        return headers;
    }

    string header_value(const flat_unordered_map<string, string>& headers, const char* name) {
        const auto found = headers.find(string(name));
        return found == headers.end() ? string{} : found->second;
    }

    string handshake_response(const flat_unordered_map<string, string>& request_headers, const string& protocol = {},
                              const string& extensions = {}) {
        string response = "HTTP/1.1 101 Switching Protocols\r\n";
        response += "Upgrade: websocket\r\n";
        response += "Connection: Upgrade\r\n";
        response += "Sec-WebSocket-Accept: ";
        response += compute_websocket_accept(header_value(request_headers, "sec-websocket-key").view());
        response += "\r\n";
        if (!protocol.empty()) {
            response += "Sec-WebSocket-Protocol: ";
            response += protocol;
            response += "\r\n";
        }
        if (!extensions.empty()) {
            response += "Sec-WebSocket-Extensions: ";
            response += extensions;
            response += "\r\n";
        }
        response += "\r\n";
        return response;
    }

    flat_unordered_map<string, string> accept_handshake(tcp_socket& sock, const string& protocol = {},
                                                        const string& extensions = {}, string* request_line = nullptr) {
        const string request = read_request_head(sock);
        if (request_line != nullptr) {
            const size_t line_end = request.find("\r\n");
            *request_line = request.head(line_end == string::npos ? request.size() : line_end);
        }
        const auto headers = parse_request_headers(request);
        raw_send(sock, handshake_response(headers, protocol, extensions).view());
        return headers;
    }

    struct wire_frame {
        websocket_opcode opcode = websocket_opcode::text;
        bool fin = true;
        bool rsv1 = false;
        string payload;
    };

    wire_frame read_masked_frame(tcp_socket& sock, byte_vector& buffer, const bool expect_masked = true,
                                 const bool permessage_deflate = false) {
        byte_t chunk[4096];
        while (true) {
            http::inner::ws_frame_header_info header;
            const auto error = http::inner::parse_frame_header(buffer.data(), buffer.size(), expect_masked,
                                                               permessage_deflate, test_max_message_size, header);
            if (error == http::inner::ws_frame_error::none) {
                const size_t payload_length = static_cast<size_t>(header.payload_length);
                const size_t total = header.header_length + payload_length;
                while (buffer.size() < total) {
                    const ssize_t received =
                            sock.receive(memory_view<char>(reinterpret_cast<char*>(chunk), sizeof(chunk)));
                    if (received <= 0) {
                        throw websocket_exception("Connection closed while reading a frame");
                    }
                    buffer.insert(buffer.end(), chunk, chunk + received);
                }
                string payload;
                if (payload_length > 0) {
                    payload.assign(reinterpret_cast<const char*>(buffer.data() + header.header_length), payload_length);
                    if (header.masked) {
                        http::inner::apply_mask(reinterpret_cast<byte_t*>(payload.data()), payload_length,
                                                buffer.data() + header.header_length - 4);
                    }
                }
                buffer.erase(buffer.begin(), buffer.begin() + static_cast<ptrdiff_t>(total));
                return wire_frame{header.opcode, header.fin, header.rsv1, move(payload)};
            }
            if (error != http::inner::ws_frame_error::need_more_data) {
                throw websocket_exception("Client sent an invalid frame");
            }
            const ssize_t received = sock.receive(memory_view<char>(reinterpret_cast<char*>(chunk), sizeof(chunk)));
            if (received <= 0) {
                throw websocket_exception("Connection closed while reading a frame");
            }
            buffer.insert(buffer.end(), chunk, chunk + received);
        }
    }

    wire_frame read_masked_frame(tcp_socket& sock, const bool expect_masked = true,
                                 const bool permessage_deflate = false) {
        byte_vector buffer;
        return read_masked_frame(sock, buffer, expect_masked, permessage_deflate);
    }

    uint16_t close_code_of(const string& payload) {
        if (payload.size() < 2) {
            return 0;
        }
        return (static_cast<uint16_t>(static_cast<uint8_t>(payload[0])) << 8) |
               static_cast<uint16_t>(static_cast<uint8_t>(payload[1]));
    }

    bool connect_ok(websocket_client& client, const string& url, const websocket_client::options& opts, string& error) {
        try {
            client.connect(url, opts);
            return true;
        } catch (const exception& e) {
            error = e.what();
            return false;
        }
    }
} // namespace


TEST(WebsocketClientAcceptKey, MatchesRfc6455Example) {
    EXPECT_EQ(compute_websocket_accept("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(WebsocketClientAcceptKey, DependsOnTheClientKey) {
    const string first = compute_websocket_accept("AAAAAAAAAAAAAAAAAAAAAA==");
    const string second = compute_websocket_accept("BBBBBBBBBBBBBBBBBBBBBB==");
    EXPECT_EQ(first.size(), 28u);
    EXPECT_NE(first, second);
}

class WebsocketClientIoTest : public ::testing::Test {
protected:
    reactor ctx_;
};

TEST_F(WebsocketClientIoTest, ReceiveWithoutConnectionReturnsClosed) {
    websocket_client client(ctx_);
    const auto message = client.receive(milliseconds(10));
    EXPECT_EQ(message.status, websocket_receive_status::closed);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, ConnectRejectsUnsupportedScheme) {
    websocket_client client(ctx_);
    EXPECT_THROW(client.connect("http://127.0.0.1:9/"), websocket_exception);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, CloseValidatesStatusAndReason) {
    websocket_client client(ctx_);
    EXPECT_THROW(client.close(static_cast<websocket_status>(1005)), value_exception);
    EXPECT_THROW(client.close(websocket_status::normal_closure, string(200, 'x').view()), value_exception);
    EXPECT_THROW(client.close(websocket_status::normal_closure, string_view("\xFF", 1)), value_exception);
}

TEST_F(WebsocketClientIoTest, HandshakeCarriesRequiredHeadersPathAndSubprotocols) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string request_line;
    flat_unordered_map<string, string> captured;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            captured = accept_handshake(sock, "chat", {}, &request_line);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.subprotocols.push_back("chat");
    opts.subprotocols.push_back("superchat");
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/room?token=1"), opts, error)) << error.data();
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(request_line, "GET /room?token=1 HTTP/1.1");
    EXPECT_EQ(header_value(captured, "host"), "127.0.0.1:" + to_string(server.port().value()));
    EXPECT_EQ(header_value(captured, "upgrade"), "websocket");
    EXPECT_EQ(header_value(captured, "connection"), "Upgrade");
    EXPECT_EQ(header_value(captured, "sec-websocket-version"), "13");
    EXPECT_EQ(header_value(captured, "sec-websocket-protocol"), "chat, superchat");
    EXPECT_EQ(base64_decode(header_value(captured, "sec-websocket-key")).size(), 16u);
#ifdef NEFORCE_SUPPORT_ZLIB
    EXPECT_NE(header_value(captured, "sec-websocket-extensions").find("permessage-deflate"), string::npos);
#else
    EXPECT_TRUE(header_value(captured, "sec-websocket-extensions").empty());
#endif
    EXPECT_EQ(client.subprotocol(), "chat");
    EXPECT_TRUE(client.is_open());
}

TEST_F(WebsocketClientIoTest, HandshakeRejectsInvalidAccept) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           "Sec-WebSocket-Accept: invalid\r\n\r\n");
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    EXPECT_THROW(client.connect(server.url("/")), websocket_exception);
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, HandshakeRejectsNon101Status) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(read_request_head(sock));
            raw_send(sock, "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    EXPECT_THROW(client.connect(server.url("/")), websocket_exception);
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

TEST_F(WebsocketClientIoTest, HandshakeRejectsUnrequestedSubprotocol) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock, "other"));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.subprotocols.push_back("chat");
    EXPECT_THROW(client.connect(server.url("/"), opts), websocket_exception);
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

TEST_F(WebsocketClientIoTest, SendsMaskedTextFrame) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame captured;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            captured = read_masked_frame(sock);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    const auto opts = fast_options();
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), opts, error)) << error.data();
    EXPECT_TRUE(client.send_text("hello"));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(captured.opcode, websocket_opcode::text);
    EXPECT_TRUE(captured.fin);
    EXPECT_FALSE(captured.rsv1);
    EXPECT_EQ(captured.payload, "hello");
}

TEST_F(WebsocketClientIoTest, SendsFragmentedBinaryMessageWithMask) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame first;
    wire_frame second;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            byte_vector frames;
            first = read_masked_frame(sock, frames);
            second = read_masked_frame(sock, frames);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    EXPECT_TRUE(client.send_binary("ab", false));
    EXPECT_TRUE(client.send_continuation("cd", true));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(first.opcode, websocket_opcode::binary);
    EXPECT_FALSE(first.fin);
    EXPECT_EQ(first.payload, "ab");
    EXPECT_EQ(second.opcode, websocket_opcode::continuation);
    EXPECT_TRUE(second.fin);
    EXPECT_EQ(second.payload, "cd");
}

TEST_F(WebsocketClientIoTest, ReceivesTextAndBinaryMessages) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, "hello"));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::binary, string_view("\x01\x02", 2)));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();

    const auto first = client.receive(milliseconds(2000));
    const auto second = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(first.status, websocket_receive_status::message);
    EXPECT_EQ(first.opcode, websocket_opcode::text);
    EXPECT_EQ(first.data, "hello");
    EXPECT_EQ(second.status, websocket_receive_status::message);
    EXPECT_EQ(second.opcode, websocket_opcode::binary);
    EXPECT_EQ(second.data.size(), 2u);
    EXPECT_EQ(static_cast<uint8_t>(second.data[0]), 0x01);
    EXPECT_EQ(static_cast<uint8_t>(second.data[1]), 0x02);
}

TEST_F(WebsocketClientIoTest, ReceivesFragmentedTextMessage) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, "Hel", false));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::continuation, "lo ", false));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::continuation, "world", true));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.opcode, websocket_opcode::text);
    EXPECT_EQ(message.data, "Hello world");
}

TEST_F(WebsocketClientIoTest, RejectsMaskedServerFrame) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            byte_vector frame = http::inner::encode_frame(websocket_opcode::text, "x");
            frame[1] = static_cast<byte_t>(frame[1] | 0x80);
            raw_send(sock, frame);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::protocol_error);
    EXPECT_EQ(message.close_status, websocket_status::protocol_error);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, PingsAreAnsweredAutomatically) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame pong;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::ping, "hi"));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, "after"));
            pong = read_masked_frame(sock);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(pong.opcode, websocket_opcode::pong);
    EXPECT_EQ(pong.payload, "hi");
    EXPECT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, "after");
}

TEST_F(WebsocketClientIoTest, ReceivesCloseFrameAndEchoesStatus) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame echo;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            const string payload = http::inner::encode_close_payload(websocket_status::normal_closure, "bye");
            raw_send(sock, http::inner::encode_frame(websocket_opcode::close, payload.view()));
            echo = read_masked_frame(sock);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::closed);
    EXPECT_TRUE(message.has_close_status);
    EXPECT_EQ(message.close_status, websocket_status::normal_closure);
    EXPECT_EQ(message.close_reason, "bye");
    EXPECT_EQ(echo.opcode, websocket_opcode::close);
    EXPECT_EQ(close_code_of(echo.payload), 1000u);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, ClientClosePerformsClosingHandshake) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame request;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            request = read_masked_frame(sock);
            const string payload = http::inner::encode_close_payload(websocket_status::going_away, "");
            raw_send(sock, http::inner::encode_frame(websocket_opcode::close, payload.view()));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    EXPECT_NO_THROW(client.close(websocket_status::going_away, "done"));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    ASSERT_EQ(request.opcode, websocket_opcode::close);
    EXPECT_EQ(close_code_of(request.payload), 1001u);
    EXPECT_EQ(request.payload.substr(2), "done");
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, ReceiveTimeoutKeepsConnectionUsable) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            this_thread::sleep_for_ms(150);
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, "late"));
            this_thread::sleep_for_ms(100);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto timed_out = client.receive(milliseconds(30));
    EXPECT_EQ(timed_out.status, websocket_receive_status::timeout);
    EXPECT_TRUE(client.is_open());

    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.data, "late");
}

TEST_F(WebsocketClientIoTest, ReceiveReturnsClosedWhenPeerDropsConnection) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::closed);
    EXPECT_FALSE(message.has_close_status);
    EXPECT_EQ(message.close_status, websocket_status::abnormal_closure);
}

TEST_F(WebsocketClientIoTest, RejectsInvalidUtf8TextMessage) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, string_view("\xC3\x28", 2)));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::invalid_utf8);
    EXPECT_EQ(message.close_status, websocket_status::invalid_frame_payload_data);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, RejectsInvalidCloseCode) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            const string payload("\x03\xED", 2);
            raw_send(sock, http::inner::encode_frame(websocket_opcode::close, payload.view()));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::protocol_error);
    EXPECT_EQ(message.close_status, websocket_status::protocol_error);
}

TEST_F(WebsocketClientIoTest, SendTextRejectsInvalidUtf8) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame captured;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            captured = read_masked_frame(sock);
            if (captured.opcode == websocket_opcode::close) {
                const string payload = http::inner::encode_close_payload(websocket_status::normal_closure, "");
                raw_send(sock, http::inner::encode_frame(websocket_opcode::close, payload.view()));
            }
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    EXPECT_THROW(client.send_text(string_view("\xC3\x28", 2)), value_exception);
    EXPECT_TRUE(client.is_open());
    EXPECT_NO_THROW(client.close());
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(captured.opcode, websocket_opcode::close);
}

#ifndef NEFORCE_SUPPORT_ZLIB

TEST_F(WebsocketClientIoTest, DeflateIsNotOfferedWithoutZlibSupport) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    flat_unordered_map<string, string> captured;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            captured = accept_handshake(sock);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_TRUE(header_value(captured, "sec-websocket-extensions").empty());
    EXPECT_FALSE(client.deflate_active());
}

#else

TEST_F(WebsocketClientIoTest, NegotiatesPerMessageDeflateAndRoundTrips) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    wire_frame client_frame;
    string decoded_client_text;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock, {}, "permessage-deflate; client_max_window_bits=15"));
            client_frame = read_masked_frame(sock, true, true);
            websocket_deflate inflater(false, 15, false);
            decoded_client_text = inflater.process(client_frame.payload.view(), true);
            websocket_deflate deflater(true, 15, false);
            const string compressed = deflater.process(string_view("server compressed"), true);
            raw_send(sock, http::inner::encode_frame(websocket_opcode::text, compressed.view(), true, true));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.enable_permessage_deflate = true;
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), opts, error)) << error.data();
    EXPECT_TRUE(client.deflate_active());
    EXPECT_FALSE(client.extensions().empty());
    EXPECT_TRUE(client.send_text("client compressed"));

    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_TRUE(client_frame.rsv1);
    EXPECT_TRUE(client_frame.fin);
    EXPECT_EQ(decoded_client_text, "client compressed");
    EXPECT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.opcode, websocket_opcode::text);
    EXPECT_EQ(message.data, "server compressed");
}

TEST_F(WebsocketClientIoTest, DeflateNotOfferedWhenDisabled) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    flat_unordered_map<string, string> captured;
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            captured = accept_handshake(sock);
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.enable_permessage_deflate = false;
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), opts, error)) << error.data();
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_TRUE(header_value(captured, "sec-websocket-extensions").empty());
    EXPECT_FALSE(client.deflate_active());
}

TEST_F(WebsocketClientIoTest, HandshakeRejectsUnrequestedExtension) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock, {}, "permessage-deflate"));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.enable_permessage_deflate = false;
    EXPECT_THROW(client.connect(server.url("/"), opts), websocket_exception);
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

#endif

TEST_F(WebsocketClientIoTest, ConnectsOverTlsAndExchangesMessages) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    ssl_context server_context(ssl_method::tls_server);
    if (!server_context.load_certificate(cert, key)) {
        GTEST_SKIP() << "Failed to load the local test certificate";
    }

    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());

    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket tcp = server.accept();
            ssl_socket secured(move(tcp));
            secured.init_server_ssl(server_context);
            static_cast<void>(accept_handshake(secured));
            const auto frame = read_masked_frame(secured);
            if (frame.payload != "secure") {
                server_error = "unexpected client payload";
                return;
            }
            raw_send(secured, http::inner::encode_frame(websocket_opcode::text, "secure reply"));
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);

    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.verify_ssl = false;
    string error;
    ASSERT_TRUE(connect_ok(client, "wss://127.0.0.1:" + to_string(server.port().value()) + "/", opts, error))
            << error.data();
    EXPECT_TRUE(client.is_open());
    EXPECT_TRUE(client.send_text("secure"));
    const auto message = client.receive(milliseconds(2000));
    server_thread.join();

    ASSERT_TRUE(server_error.empty()) << server_error.data();
    EXPECT_EQ(message.status, websocket_receive_status::message);
    EXPECT_EQ(message.opcode, websocket_opcode::text);
    EXPECT_EQ(message.data, "secure reply");
}

TEST_F(WebsocketClientIoTest, ConnectRejectsHeaderInjection) {
    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.headers.emplace("X-Test", "value\r\nInjected: 1");
    EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, ConnectRejectsInvalidSubprotocolToken) {
    websocket_client client(ctx_);
    auto opts = fast_options();
    opts.subprotocols.push_back("chat,other");
    EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    EXPECT_FALSE(client.is_open());
}

TEST_F(WebsocketClientIoTest, ConnectValidatesOptionsAndTimeouts) {
    websocket_client client(ctx_);
    {
        auto opts = fast_options();
        opts.connect_timeout = milliseconds(0);
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.send_timeout = milliseconds(-1);
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.receive_timeout = milliseconds(0);
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.close_timeout = milliseconds(0);
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.max_message_size = 0_B;
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.origin = "https://example.com\r\nX-Injected: 1";
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.user_agent = "agent\ninjected";
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.headers.emplace("", "value");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.headers.emplace("Bad:Name", "value");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.headers.emplace("X-Test", "value\r\nInjected: 1");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.subprotocols.push_back("");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.subprotocols.push_back("bad,protocol");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.subprotocols.push_back("bad protocol");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.subprotocols.push_back("bad\tprotocol");
        EXPECT_THROW(client.connect("ws://127.0.0.1:9/", opts), value_exception);
    }
    {
        auto opts = fast_options();
        opts.headers.emplace("X-Custom", "ok");
        opts.origin = "https://example.com";
        opts.user_agent = "nexus-test";
        EXPECT_THROW(client.connect("http://127.0.0.1:9/", opts), websocket_exception);
    }
}

TEST_F(WebsocketClientIoTest, ConnectRejectsMalformedHandshakeResponses) {
    const string responses[] = {
            "garbage\r\n\r\n",
            "HTTP/1.0 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n",
            "HTTP/1.1\r\n\r\n",
            "HTTP/1.1 abc\r\n\r\n",
            "HTTP/1.1 101\r\n\r\n",
            "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
            "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n",
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
            "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n",
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n",
    };
    for (const auto& response: responses) {
        loopback_ws_server server;
        ASSERT_NE(0u, server.port().value());
        string server_error;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                static_cast<void>(read_request_head(sock));
                raw_send(sock, response.view());
            } catch (const exception& e) {
                server_error = e.what();
            }
        });
        thread_joiner joiner(server_thread);
        websocket_client client(ctx_);
        EXPECT_THROW(client.connect(server.url("/")), websocket_exception) << response.data();
        EXPECT_FALSE(client.is_open());
        server_thread.join();
        EXPECT_TRUE(server_error.empty()) << server_error.data();
    }
}

TEST_F(WebsocketClientIoTest, ConnectRejectsMultipleSubprotocolsAndExtensions) {
    {
        loopback_ws_server server;
        ASSERT_NE(0u, server.port().value());
        string server_error;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                const string request = read_request_head(sock);
                const auto headers = parse_request_headers(request);
                string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                  "Sec-WebSocket-Accept: ";
                response += compute_websocket_accept(header_value(headers, "sec-websocket-key").view());
                response += "\r\nSec-WebSocket-Protocol: chat, superchat\r\n\r\n";
                raw_send(sock, response.view());
            } catch (const exception& e) {
                server_error = e.what();
            }
        });
        thread_joiner joiner(server_thread);
        websocket_client client(ctx_);
        auto opts = fast_options();
        opts.subprotocols.push_back("chat");
        opts.subprotocols.push_back("superchat");
        EXPECT_THROW(client.connect(server.url("/"), opts), websocket_exception);
        server_thread.join();
        EXPECT_TRUE(server_error.empty()) << server_error.data();
    }
    {
        loopback_ws_server server;
        ASSERT_NE(0u, server.port().value());
        string server_error;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                const string request = read_request_head(sock);
                const auto headers = parse_request_headers(request);
                string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                  "Sec-WebSocket-Accept: ";
                response += compute_websocket_accept(header_value(headers, "sec-websocket-key").view());
                response += "\r\nSec-WebSocket-Extensions: permessage-deflate, permessage-deflate\r\n\r\n";
                raw_send(sock, response.view());
            } catch (const exception& e) {
                server_error = e.what();
            }
        });
        thread_joiner joiner(server_thread);
        websocket_client client(ctx_);
        EXPECT_THROW(client.connect(server.url("/"), fast_options()), websocket_exception);
        server_thread.join();
        EXPECT_TRUE(server_error.empty()) << server_error.data();
    }
    {
        loopback_ws_server server;
        ASSERT_NE(0u, server.port().value());
        string server_error;
        thread server_thread([&] {
            try {
                tcp_socket sock = server.accept();
                const string request = read_request_head(sock);
                const auto headers = parse_request_headers(request);
                string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                  "Sec-WebSocket-Accept: ";
                response += compute_websocket_accept(header_value(headers, "sec-websocket-key").view());
                response += "\r\nSec-WebSocket-Extensions: permessage-deflate; server_max_window_bits=12\r\n\r\n";
                raw_send(sock, response.view());
            } catch (const exception& e) {
                server_error = e.what();
            }
        });
        thread_joiner joiner(server_thread);
        websocket_client client(ctx_);
        EXPECT_THROW(client.connect(server.url("/"), fast_options()), websocket_exception);
        server_thread.join();
        EXPECT_TRUE(server_error.empty()) << server_error.data();
    }
}

TEST_F(WebsocketClientIoTest, ConnectAcceptsCaseInsensitiveAndDuplicateHeaders) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            const string request = read_request_head(sock);
            const auto headers = parse_request_headers(request);
            string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: WebSocket\r\n"
                              "Connection: keep-alive, Upgrade\r\nUpgrade: websocket\r\n"
                              "Sec-WebSocket-Accept:   ";
            response += compute_websocket_accept(header_value(headers, "sec-websocket-key").view());
            response += "  \r\n\r\n";
            raw_send(sock, response.view());
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);
    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    EXPECT_TRUE(client.is_open());
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}

TEST_F(WebsocketClientIoTest, ConnectRejectsSecondConnectWhileOpen) {
    loopback_ws_server server;
    ASSERT_NE(0u, server.port().value());
    atomic<bool> release{false};
    string server_error;
    thread server_thread([&] {
        try {
            tcp_socket sock = server.accept();
            static_cast<void>(accept_handshake(sock));
            while (!release.load(memory_order_relaxed)) {
                this_thread::sleep_for_ms(2);
            }
        } catch (const exception& e) {
            server_error = e.what();
        }
    });
    thread_joiner joiner(server_thread);
    websocket_client client(ctx_);
    string error;
    ASSERT_TRUE(connect_ok(client, server.url("/"), fast_options(), error)) << error.data();
    EXPECT_THROW(client.connect(server.url("/"), fast_options()), value_exception);
    release.store(true, memory_order_relaxed);
    server_thread.join();
    EXPECT_TRUE(server_error.empty()) << server_error.data();
}
