#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    class ws_wire {
    public:
        explicit ws_wire(tcp_client& socket) :
        socket_(socket) {}

        bool read_head(string& response) { return read_until_head(response); }

        bool handshake(const ports port, const string& path, const string& extra_headers, string& response) {
            const string request =
                    "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + to_string(port.value()) +
                    "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + websocket_key() +
                    "\r\nSec-WebSocket-Version: 13\r\n" + extra_headers + "\r\n";
            socket_.send_all(request.view());
            return read_until_head(response);
        }

        void send_frame(const uint8_t opcode, const string& payload, const bool fin = true, const bool mask = true,
                        const bool rsv1 = false) {
            string frame;
            frame += static_cast<char>((fin ? 0x80 : 0x00) | (rsv1 ? 0x40 : 0x00) | opcode);
            const size_t length = payload.size();
            const uint8_t mask_bit = mask ? 0x80 : 0x00;
            if (length < 126) {
                frame += static_cast<char>(mask_bit | static_cast<uint8_t>(length));
            } else if (length <= 0xFFFF) {
                frame += static_cast<char>(mask_bit | 126u);
                frame += static_cast<char>((length >> 8) & 0xFF);
                frame += static_cast<char>(length & 0xFF);
            } else {
                frame += static_cast<char>(mask_bit | 127u);
                for (int shift = 56; shift >= 0; shift -= 8) {
                    frame += static_cast<char>((length >> shift) & 0xFF);
                }
            }
            if (mask) {
                const char key[4] = {static_cast<char>(0x21), static_cast<char>(0x43), static_cast<char>(0x65),
                                     static_cast<char>(0x87)};
                frame.append(key, 4);
                for (size_t i = 0; i < length; ++i) {
                    frame += static_cast<char>(payload[i] ^ key[i % 4]);
                }
            } else {
                frame += payload;
            }
            socket_.send_all(frame.view());
        }

        bool read_frame(uint8_t& opcode, string& payload, bool& fin) {
            string header;
            if (!read_exact(2, header)) {
                return false;
            }
            const auto* bytes = reinterpret_cast<const uint8_t*>(header.data());
            fin = (bytes[0] & 0x80) != 0;
            opcode = bytes[0] & 0x0F;
            uint64_t length = bytes[1] & 0x7F;
            if (length == 126) {
                string extended;
                if (!read_exact(2, extended)) {
                    return false;
                }
                length = (static_cast<uint64_t>(static_cast<uint8_t>(extended[0])) << 8) |
                         static_cast<uint8_t>(extended[1]);
            } else if (length == 127) {
                string extended;
                if (!read_exact(8, extended)) {
                    return false;
                }
                length = 0;
                for (const char c: extended) {
                    length = (length << 8) | static_cast<uint8_t>(c);
                }
            }
            return read_exact(static_cast<size_t>(length), payload);
        }

    private:
        static string websocket_key() {
            const byte_vector bytes = {'n', 'e', 'f', 'o', 'r', 'c', 'e', '-', 'w', 's', '-', 't', 'e', 's', 't', '!'};
            return base64_encode(bytes);
        }

        bool read_until_head(string& response) {
            for (;;) {
                const size_t pos = buffer_.find("\r\n\r\n");
                if (pos != string::npos) {
                    response = string(buffer_.view(0, pos + 4));
                    buffer_.erase(0, pos + 4);
                    return true;
                }
                if (!fill()) {
                    return false;
                }
            }
        }

        bool read_exact(const size_t size, string& out) {
            while (buffer_.size() < size) {
                if (!fill()) {
                    return false;
                }
            }
            out = string(buffer_.view(0, size));
            buffer_.erase(0, size);
            return true;
        }

        bool fill() {
            char data[4096];
            const ssize_t n = socket_.receive(data, sizeof(data));
            if (n <= 0) {
                return false;
            }
            buffer_.append(data, static_cast<size_t>(n));
            return true;
        }

        tcp_client& socket_;
        string buffer_;
    };

    unique_ptr<http_server> make_websocket_server(reactor& ctx, ports& out_port) {
        auto server = make_unique<http_server>(ports(0u), ctx, 1);
        server->websocket().set_subprotocol_selector([](const vector<string>& requested) {
            for (const auto& protocol: requested) {
                if (protocol == "chat") {
                    return string("chat");
                }
            }
            return string{};
        });
        server->websocket().route("/echo", [](websocket_server::session_ptr session) {
            const weak_ptr<websocket_session> weak = session;
            session->set_message_handler([weak](const string& message, websocket_opcode) {
                if (const auto current = weak.lock()) {
                    current->send("echo:" + message);
                }
            });
        });
        if (server->start()) {
            out_port = server->port();
        }
        return server;
    }
} // namespace

TEST(HttpWebSocketIntegration, HandshakeSubprotocolAndTextEcho) {
    reactor ctx;
    ports port(0u);
    auto server = make_websocket_server(ctx, port);
    ASSERT_NE(0u, port.value());

    reactor client_ctx;
    tcp_client socket(client_ctx);
    ASSERT_TRUE(socket.connect("127.0.0.1", port));
    ws_wire wire(socket);
    string response;
    ASSERT_TRUE(wire.handshake(port, "/echo", "Sec-WebSocket-Protocol: chat\r\n", response));
    EXPECT_TRUE(response.contains(" 101 "));
    EXPECT_TRUE(response.contains("Upgrade: websocket"));
    EXPECT_TRUE(response.contains("Sec-WebSocket-Accept: "));
    EXPECT_TRUE(response.contains("Sec-WebSocket-Protocol: chat"));

    wire.send_frame(0x1, "hello");
    uint8_t opcode = 0;
    string payload;
    bool fin = false;
    ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
    EXPECT_TRUE(fin);
    EXPECT_EQ(opcode, 0x1);
    EXPECT_EQ(payload, "echo:hello");

    wire.send_frame(0x8, string("\x03\xE8", 2));
    ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
    EXPECT_EQ(opcode, 0x8);
    socket.disconnect();
    server->stop();
    this_thread::sleep_for(milliseconds(100));
}

TEST(HttpWebSocketIntegration, ExpectContinuePrecedesUpgrade) {
    reactor ctx;
    ports port(0u);
    auto server = make_websocket_server(ctx, port);
    ASSERT_NE(0u, port.value());

    reactor client_ctx;
    tcp_client socket(client_ctx);
    ASSERT_TRUE(socket.connect("127.0.0.1", port));
    ws_wire wire(socket);
    const string request = "GET /echo HTTP/1.1\r\nHost: 127.0.0.1:" + to_string(port.value()) +
                           "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           "Sec-WebSocket-Key: bmVmb3JjZS13cy10ZXN0IQ==\r\nSec-WebSocket-Version: 13\r\n"
                           "Expect: 100-continue\r\n\r\n";
    socket.send_all(request.view());
    string interim;
    string response;
    ASSERT_TRUE(wire.read_head(interim));
    EXPECT_TRUE(interim.contains(" 100 "));
    ASSERT_TRUE(wire.read_head(response));
    EXPECT_TRUE(response.contains(" 101 "));
    socket.disconnect();
    server->stop();
    this_thread::sleep_for(milliseconds(100));
}

TEST(HttpWebSocketIntegration, FragmentedMessageAndPingPong) {
    reactor ctx;
    ports port(0u);
    auto server = make_websocket_server(ctx, port);
    ASSERT_NE(0u, port.value());

    reactor client_ctx;
    tcp_client socket(client_ctx);
    ASSERT_TRUE(socket.connect("127.0.0.1", port));
    ws_wire wire(socket);
    string response;
    ASSERT_TRUE(wire.handshake(port, "/echo", "", response));
    EXPECT_TRUE(response.contains(" 101 "));

    wire.send_frame(0x1, "hel", false);
    wire.send_frame(0x0, "lo", true);

    uint8_t opcode = 0;
    string payload;
    bool fin = false;
    ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
    EXPECT_EQ(opcode, 0x1);
    EXPECT_EQ(payload, "echo:hello");

    wire.send_frame(0x9, "ping");
    ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
    EXPECT_EQ(opcode, 0xA);
    EXPECT_EQ(payload, "ping");

    wire.send_frame(0x8, string("\x03\xE8", 2));
    ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
    socket.disconnect();
    server->stop();
    this_thread::sleep_for(milliseconds(100));
}

TEST(HttpWebSocketIntegration, InvalidHandshakeAndUnmaskedFrame) {
    reactor ctx;
    ports port(0u);
    auto server = make_websocket_server(ctx, port);
    ASSERT_NE(0u, port.value());

    reactor client_ctx;
    {
        tcp_client socket(client_ctx);
        ASSERT_TRUE(socket.connect("127.0.0.1", port));
        const string request = "GET /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                               "Sec-WebSocket-Version: 13\r\n\r\n";
        socket.send_all(request.view());
        char buffer[512] = {};
        const ssize_t n = socket.receive(buffer, sizeof(buffer));
        ASSERT_GT(n, 0);
        EXPECT_TRUE(string(buffer, static_cast<size_t>(n)).contains(" 400 "));
        socket.disconnect();
    }

    {
        tcp_client socket(client_ctx);
        ASSERT_TRUE(socket.connect("127.0.0.1", port));
        const string request = "GET /echo HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                               "Sec-WebSocket-Key: bmVmb3JjZS13cy10ZXN0IQ==\r\nSec-WebSocket-Version: 8\r\n\r\n";
        socket.send_all(request.view());
        char buffer[512] = {};
        const ssize_t n = socket.receive(buffer, sizeof(buffer));
        ASSERT_GT(n, 0);
        const string response(buffer, static_cast<size_t>(n));
        EXPECT_TRUE(response.contains(" 426 "));
        EXPECT_TRUE(response.contains("Sec-WebSocket-Version: 13"));
        socket.disconnect();
    }

    {
        tcp_client socket(client_ctx);
        ASSERT_TRUE(socket.connect("127.0.0.1", port));
        ws_wire wire(socket);
        string response;
        ASSERT_TRUE(wire.handshake(port, "/echo", "", response));
        wire.send_frame(0x1, "unmasked", true, false);
        uint8_t opcode = 0;
        string payload;
        bool fin = false;
        ASSERT_TRUE(wire.read_frame(opcode, payload, fin));
        EXPECT_EQ(opcode, 0x8);
        ASSERT_GE(payload.size(), 2u);
        const uint16_t code =
                static_cast<uint16_t>((static_cast<uint8_t>(payload[0]) << 8) | static_cast<uint8_t>(payload[1]));
        EXPECT_EQ(code, 1002);
        socket.disconnect();
    }

    server->stop();
    this_thread::sleep_for(milliseconds(100));
}
