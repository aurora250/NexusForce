#include "../../../../../src/network/http/websocket/websocket_internal.hpp"
#include <NeForce/core/thread/scope_thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/http/websocket/websocket.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <cerrno>
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::bytes;

namespace {
    byte_vector client_frame(const websocket_opcode opcode, const string_view payload, const bool fin = true,
                             const bool rsv1 = false, const bool masked = true, const uint32_t mask_key = 0x01020304u) {
        byte_vector frame;
        byte_t first = static_cast<byte_t>(static_cast<uint8_t>(opcode) & 0x0F);
        if (rsv1) {
            first = static_cast<byte_t>(first | 0x40);
        }
        if (fin) {
            first = static_cast<byte_t>(first | 0x80);
        }
        frame.push_back(first);

        const size_t length = payload.size();
        const byte_t mask_bit = masked ? 0x80 : 0x00;
        if (length < 126) {
            frame.push_back(static_cast<byte_t>(mask_bit | length));
        } else if (length <= 0xFFFF) {
            frame.push_back(static_cast<byte_t>(mask_bit | 126));
            frame.push_back(static_cast<byte_t>((length >> 8) & 0xFF));
            frame.push_back(static_cast<byte_t>(length & 0xFF));
        } else {
            frame.push_back(static_cast<byte_t>(mask_bit | 127));
            for (int shift = 56; shift >= 0; shift -= 8) {
                frame.push_back(static_cast<byte_t>((static_cast<uint64_t>(length) >> shift) & 0xFF));
            }
        }

        byte_t key[4] = {static_cast<byte_t>(mask_key & 0xFF), static_cast<byte_t>((mask_key >> 8) & 0xFF),
                         static_cast<byte_t>((mask_key >> 16) & 0xFF), static_cast<byte_t>((mask_key >> 24) & 0xFF)};
        if (masked) {
            for (const byte_t value: key) {
                frame.push_back(value);
            }
        }
        for (size_t i = 0; i < length; ++i) {
            const auto value = static_cast<byte_t>(payload[i]);
            frame.push_back(masked ? static_cast<byte_t>(value ^ key[i % 4]) : value);
        }
        return frame;
    }

    struct parse_outcome {
        http::inner::ws_frame_error error = http::inner::ws_frame_error::none;
        http::inner::ws_frame_header_info header;
    };

    parse_outcome parse_bytes(const byte_vector& frame, const bool expect_masked = true,
                              const bool permessage_deflate = false, const byte_size max_message_size = 16_MB) {
        parse_outcome outcome;
        outcome.error = http::inner::parse_frame_header(frame.data(), frame.size(), expect_masked, permessage_deflate,
                                                        max_message_size, outcome.header);
        return outcome;
    }

    http::inner::ws_frame_header_info frame_header(const websocket_opcode opcode, const bool fin,
                                                   const bool rsv1 = false) {
        http::inner::ws_frame_header_info header;
        header.opcode = opcode;
        header.fin = fin;
        header.rsv1 = rsv1;
        header.masked = true;
        return header;
    }
    struct decoded_frame {
        bool ok{false};
        websocket_opcode opcode{websocket_opcode::text};
        bool fin{false};
        bool rsv1{false};
        bool masked{false};
        string payload;
    };

    bool receive_exact_bytes(tcp_socket& socket, char* data, const size_t size) {
        size_t offset = 0;
        while (offset < size) {
            ssize_t received = 0;
            try {
                received = socket.receive(memory_view<char>(data + offset, size - offset));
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

    decoded_frame read_frame(tcp_socket& socket) {
        decoded_frame frame;
        char header[2];
        if (!receive_exact_bytes(socket, header, 2)) {
            return frame;
        }
        const bool masked = (static_cast<uint8_t>(header[1]) & 0x80U) != 0;
        uint64_t length = static_cast<uint8_t>(header[1]) & 0x7FU;
        if (length == 126) {
            char extended[2];
            if (!receive_exact_bytes(socket, extended, 2)) {
                return frame;
            }
            length =
                    (static_cast<uint64_t>(static_cast<uint8_t>(extended[0])) << 8) | static_cast<uint8_t>(extended[1]);
        } else if (length == 127) {
            char extended[8];
            if (!receive_exact_bytes(socket, extended, 8)) {
                return frame;
            }
            length = 0;
            for (const char byte: extended) {
                length = (length << 8) | static_cast<uint8_t>(byte);
            }
        }
        char mask[4]{};
        if (masked && !receive_exact_bytes(socket, mask, 4)) {
            return frame;
        }
        if (length > static_cast<uint64_t>(16UL) * 1024UL * 1024UL) {
            return frame;
        }
        frame.payload.resize(static_cast<size_t>(length));
        if (length > 0 && !receive_exact_bytes(socket, frame.payload.data(), static_cast<size_t>(length))) {
            return frame;
        }
        if (masked) {
            http::inner::apply_mask(reinterpret_cast<byte_t*>(frame.payload.data()), frame.payload.size(),
                                    reinterpret_cast<const byte_t*>(mask));
        }
        frame.opcode = static_cast<websocket_opcode>(header[0] & 0x0F);
        frame.fin = (static_cast<uint8_t>(header[0]) & 0x80U) != 0;
        frame.rsv1 = (static_cast<uint8_t>(header[0]) & 0x40U) != 0;
        frame.masked = masked;
        frame.ok = true;
        return frame;
    }

    bool send_frame_bytes(tcp_socket& socket, const byte_vector& frame) {
        try {
            socket.send_all(memory_view<const char>(reinterpret_cast<const char*>(frame.data()), frame.size()));
            return true;
        } catch (const exception&) {
            return false;
        }
    }

    bool send_client_frame(tcp_socket& socket, const websocket_opcode opcode, const string_view payload,
                           const bool fin = true, const bool rsv1 = false) {
        return send_frame_bytes(socket, client_frame(opcode, payload, fin, rsv1, true));
    }

    string close_payload(const uint16_t code, const string_view reason = {}) {
        string payload;
        payload.push_back(static_cast<char>((code >> 8) & 0xFF));
        payload.push_back(static_cast<char>(code & 0xFF));
        payload.append(reason.data(), reason.size());
        return payload;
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
            static_cast<void>(client.set_receive_timeout(milliseconds(2000)));
            return true;
        } catch (const exception&) {
            return false;
        }
    }

    struct violation_result {
        bool got_close_frame{false};
        bool handler_called{false};
        websocket_status handler_status{websocket_status::normal_closure};
        string handler_reason;
        websocket_status frame_status{websocket_status::normal_closure};
        string frame_reason;
    };

    violation_result run_violation_case(const byte_vector& frame, const byte_size max_message_size = 16_MB,
                                        const bool enable_deflate = false) {
        violation_result result;
        tcp_socket client;
        tcp_socket server_socket;
        if (!make_socket_pair(client, server_socket)) {
            return result;
        }
        websocket_server server;
        atomic<bool> handler_called{false};
        server.route("/ws", [&](websocket_server::session_ptr session) {
            session->set_max_message_size(max_message_size);
#ifdef NEFORCE_SUPPORT_ZLIB
            if (enable_deflate) {
                websocket_deflate::config cfg;
                cfg.active = true;
                cfg.client_max_window_bits = 15;
                cfg.server_max_window_bits = 15;
                cfg.client_no_context_takeover = true;
                cfg.server_no_context_takeover = true;
                session->set_deflate_config(cfg);
            }
#else
            static_cast<void>(enable_deflate);
#endif
            session->set_close_handler([&](const websocket_status status, const string& reason) {
                result.handler_status = status;
                result.handler_reason = reason;
                handler_called.store(true);
            });
        });
        http_request request;
        request.method = http_method::GET();
        request.path = "/ws";
        request.version = "HTTP/1.1";
        if (!server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket)))) {
            return result;
        }
        if (!send_frame_bytes(client, frame)) {
            return result;
        }
        const auto close = read_frame(client);
        if (close.ok && close.opcode == websocket_opcode::close) {
            result.got_close_frame = true;
            const auto info = http::inner::parse_close_payload(close.payload.view());
            if (info.has_status) {
                result.frame_status = info.status;
            }
            result.frame_reason = info.reason;
        }
        for (int attempt = 0; attempt < 400 && !handler_called.load(); ++attempt) {
            this_thread::sleep_for_ms(5);
        }
        result.handler_called = handler_called.load();
        server.sweep_sessions();
        try {
            client.close();
        } catch (const exception&) {
        }
        return result;
    }

    template <typename Predicate>
    bool pump_until(reactor& ctx, const Predicate& predicate, const int attempts = 400) {
        for (int i = 0; i < attempts && !predicate(); ++i) {
            static_cast<void>(ctx.run_one(10));
        }
        return predicate();
    }

    void stop_active_server(websocket_server& server, tcp_socket& client) {
        scope_thread stopper([&server] { server.stop(); });
        const auto close = read_frame(client);
        EXPECT_TRUE(close.ok);
        EXPECT_EQ(close.opcode, websocket_opcode::close);
        try {
            client.close();
        } catch (const exception&) {
        }
        stopper.join();
    }

    class failing_write_socket : public tcp_socket {
    public:
        failing_write_socket() = default;
        explicit failing_write_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        bool fail_send = false;

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            if (fail_send) {
#ifdef NEFORCE_PLATFORM_WINDOWS
                ::WSASetLastError(0);
#else
                errno = EPIPE;
#endif
                throw exception("simulated send failure");
            }
            return tcp_socket::send(data, flags);
        }
    };

    class failing_receive_socket : public tcp_socket {
    public:
        failing_receive_socket() = default;
        explicit failing_receive_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        bool fail_receive = false;

        ssize_t receive(memory_view<char> buffer, int flags = 0) override {
            if (fail_receive) {
                throw exception("simulated receive failure");
            }
            return tcp_socket::receive(buffer, flags);
        }
    };

    class stalling_write_socket : public tcp_socket {
    public:
        stalling_write_socket() = default;
        explicit stalling_write_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        bool stall_next = false;
        atomic<int> send_calls{0};
        atomic<size_t> sent_bytes{0};

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            send_calls.fetch_add(1, memory_order_relaxed);
            if (stall_next) {
                stall_next = false;
                return 0;
            }
            const ssize_t sent = tcp_socket::send(data, flags);
            if (sent > 0) {
                sent_bytes.fetch_add(static_cast<size_t>(sent), memory_order_relaxed);
            }
            return sent;
        }
    };

    class counting_receive_socket : public tcp_socket {
    public:
        counting_receive_socket() = default;
        explicit counting_receive_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        atomic<int> receive_calls{0};

        ssize_t receive(memory_view<char> buffer, int flags = 0) override {
            receive_calls.fetch_add(1, memory_order_relaxed);
            return tcp_socket::receive(buffer, flags);
        }
    };

    class ssl_flag_socket : public tcp_socket {
    public:
        ssl_flag_socket() = default;
        explicit ssl_flag_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        atomic<int> receive_calls{0};

        ssize_t receive(memory_view<char> buffer, int flags = 0) override {
            receive_calls.fetch_add(1, memory_order_relaxed);
            return tcp_socket::receive(buffer, flags);
        }

        bool is_ssl() const noexcept override { return true; }
    };

    class negative_send_socket : public tcp_socket {
    public:
        negative_send_socket() = default;
        explicit negative_send_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            static_cast<void>(data);
            static_cast<void>(flags);
            return -1;
        }
    };

    class partial_write_socket : public tcp_socket {
    public:
        partial_write_socket() = default;
        explicit partial_write_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        atomic<size_t> sent_bytes{0};

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            const size_t chunk = data.size() > 1 ? 1 : data.size();
            const ssize_t sent = tcp_socket::send(memory_view<const char>(data.data(), chunk), flags);
            if (sent > 0) {
                sent_bytes.fetch_add(static_cast<size_t>(sent), memory_order_relaxed);
            }
            return sent;
        }
    };

    class blocking_send_socket : public tcp_socket {
    public:
        blocking_send_socket() = default;
        explicit blocking_send_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        atomic<bool> block_send{true};
        atomic<bool> send_started{false};
        atomic<bool> release{false};

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            if (block_send.load()) {
                send_started.store(true);
                for (int i = 0; i < 4000 && !release.load(); ++i) {
                    this_thread::sleep_for_ms(1);
                }
                block_send.store(false);
            }
            return tcp_socket::send(data, flags);
        }
    };

    struct socket_lifecycle {
        atomic<bool> destroyed{false};
    };

    class tracked_socket : public tcp_socket {
    public:
        explicit tracked_socket(const native_socket_type fd, socket_lifecycle* state) :
        tcp_socket(fd),
        state_(state) {}

        ~tracked_socket() override {
            if (state_ != nullptr) {
                state_->destroyed.store(true);
            }
        }

    private:
        socket_lifecycle* state_;
    };

#ifndef NEFORCE_PLATFORM_WINDOWS
    class would_block_send_socket : public tcp_socket {
    public:
        would_block_send_socket() = default;
        explicit would_block_send_socket(const native_socket_type fd) :
        tcp_socket(fd) {}

        atomic<bool> fail_once{true};
        atomic<size_t> sent_bytes{0};

        ssize_t send(memory_view<const char> data, int flags = 0) override {
            if (fail_once.exchange(false)) {
                errno = EAGAIN;
                throw exception("simulated would-block send");
            }
            const ssize_t sent = tcp_socket::send(data, flags);
            if (sent > 0) {
                sent_bytes.fetch_add(static_cast<size_t>(sent), memory_order_relaxed);
            }
            return sent;
        }
    };
#endif
} // namespace


class WebsocketFrameHeaderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebsocketFrameHeaderTest, HeaderSizeIsTwoBytes) { EXPECT_EQ(sizeof(websocket_frame_header), 2u); }

TEST_F(WebsocketFrameHeaderTest, FinAndOpcodeSetting) {
    websocket_frame_header hdr{};
    hdr.fin = 1;
    hdr.opcode = 0x2;
    EXPECT_EQ(hdr.fin, 1u);
    EXPECT_EQ(hdr.opcode, 0x2u);
}

TEST_F(WebsocketFrameHeaderTest, MaskedBit) {
    websocket_frame_header hdr{};
    hdr.masked = 1;
    EXPECT_EQ(hdr.masked, 1u);
}

TEST_F(WebsocketFrameHeaderTest, PayloadLen7Bits) {
    websocket_frame_header hdr{};
    hdr.payload_len = 125;
    EXPECT_EQ(hdr.payload_len, 125u);
    hdr.payload_len = 126;
    EXPECT_EQ(hdr.payload_len, 126u);
    hdr.payload_len = 127;
    EXPECT_EQ(hdr.payload_len, 127u);
}

TEST_F(WebsocketFrameHeaderTest, ReservedBitsAreSeparate) {
    websocket_frame_header hdr{};
    hdr.rsv1 = 1;
    hdr.rsv2 = 0;
    hdr.rsv3 = 1;
    EXPECT_EQ(hdr.rsv1, 1u);
    EXPECT_EQ(hdr.rsv2, 0u);
    EXPECT_EQ(hdr.rsv3, 1u);
}

TEST_F(WebsocketFrameHeaderTest, DefaultValuesAreZero) {
    websocket_frame_header hdr{};
    EXPECT_EQ(hdr.fin, 0u);
    EXPECT_EQ(hdr.opcode, 0u);
    EXPECT_EQ(hdr.masked, 0u);
    EXPECT_EQ(hdr.payload_len, 0u);
    EXPECT_EQ(hdr.rsv1, 0u);
    EXPECT_EQ(hdr.rsv2, 0u);
    EXPECT_EQ(hdr.rsv3, 0u);
}

class WebsocketServerRoutingTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(WebsocketServerRoutingTest, InitiallyNoSessions) {
    websocket_server server;
    EXPECT_EQ(server.session_count(), 0u);
}

TEST_F(WebsocketServerRoutingTest, RouteRegistersHandler) {
    websocket_server server;
    bool called = false;
    server.route("/chat", [&](websocket_server::session_ptr) { called = true; });
    EXPECT_FALSE(called);
}

TEST_F(WebsocketServerRoutingTest, MultipleRoutesCanBeRegistered) {
    websocket_server server;
    int count = 0;
    server.route("/a", [&](websocket_server::session_ptr) { ++count; });
    server.route("/b", [&](websocket_server::session_ptr) { ++count; });
    server.route("/c", [&](websocket_server::session_ptr) { ++count; });
    EXPECT_EQ(count, 0);
}

TEST(WebSocketFrameParse, AcceptsMaskedClientFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello");
    const auto outcome = parse_bytes(frame);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.header.fin);
    EXPECT_TRUE(outcome.header.masked);
    EXPECT_FALSE(outcome.header.rsv1);
    EXPECT_EQ(outcome.header.opcode, websocket_opcode::text);
    EXPECT_EQ(outcome.header.payload_length, 5u);
    EXPECT_EQ(outcome.header.header_length, 6u);
}

TEST(WebSocketFrameParse, RejectsUnmaskedClientFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello", true, false, false);
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsMaskedServerFrame) {
    const auto frame = client_frame(websocket_opcode::text, "Hello");
    EXPECT_EQ(parse_bytes(frame, false).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, AcceptsUnmaskedServerFrame) {
    const auto frame = client_frame(websocket_opcode::binary, "abc", true, false, false);
    const auto outcome = parse_bytes(frame, false);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.header.masked);
    EXPECT_EQ(outcome.header.payload_length, 3u);
    EXPECT_EQ(outcome.header.header_length, 2u);
}

TEST(WebSocketFrameParse, RejectsHighBitOf64BitLength) {
    auto frame = bytes({0x82, 0xFF, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    for (int i = 0; i < 4; ++i) {
        frame.push_back(0x00);
    }
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsNonMinimal16BitLength) {
    const auto frame = bytes({0x82, 0xFE, 0x00, 0x64, 0x01, 0x02, 0x03, 0x04});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsNonMinimal64BitLength) {
    const auto frame = bytes({0x82, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, AcceptsMinimal64BitLength) {
    const uint64_t length = 70000;
    byte_vector frame = bytes({0x82, 0xFF});
    for (int shift = 56; shift >= 0; shift -= 8) {
        frame.push_back(static_cast<byte_t>((length >> shift) & 0xFF));
    }
    for (int i = 0; i < 4; ++i) {
        frame.push_back(0x00);
    }
    const auto outcome = parse_bytes(frame);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(outcome.header.payload_length, length);
    EXPECT_EQ(outcome.header.header_length, 14u);
}

TEST(WebSocketFrameParse, RejectsControlFrameWithExtendedLength) {
    const auto frame = bytes({0x89, 0xFE, 0x00, 0x7E, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsFragmentedControlFrame) {
    const auto frame = bytes({0x09, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsUnknownOpcode) {
    const auto frame = bytes({0x83, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(frame).error, http::inner::ws_frame_error::protocol_error);
    const auto reserved_opcode = bytes({0x8B, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(reserved_opcode).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsReservedBits) {
    const auto rsv2 = bytes({0xA1, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(rsv2).error, http::inner::ws_frame_error::protocol_error);
    const auto rsv3 = bytes({0x91, 0x80, 1, 2, 3, 4});
    EXPECT_EQ(parse_bytes(rsv3).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, Rsv1RequiresNegotiation) {
    const auto frame = client_frame(websocket_opcode::text, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, false).error, http::inner::ws_frame_error::protocol_error);
    const auto accepted = parse_bytes(frame, true, true);
    ASSERT_EQ(accepted.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(accepted.header.rsv1);
}

TEST(WebSocketFrameParse, RejectsRsv1OnControlFrame) {
    const auto frame = client_frame(websocket_opcode::ping, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, true).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, RejectsRsv1OnContinuationFrame) {
    const auto frame = client_frame(websocket_opcode::continuation, "x", true, true);
    EXPECT_EQ(parse_bytes(frame, true, true).error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketFrameParse, NeedsMoreData) {
    EXPECT_EQ(parse_bytes(bytes({0x81})).error, http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0xFE, 0x00})).error, http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 1, 2})).error,
              http::inner::ws_frame_error::need_more_data);
    EXPECT_EQ(parse_bytes(bytes({0x81, 0x85, 1, 2})).error, http::inner::ws_frame_error::need_more_data);
}

TEST(WebSocketFrameParse, RejectsPayloadOverLimit) {
    const auto frame = client_frame(websocket_opcode::binary, "0123456789");
    EXPECT_EQ(parse_bytes(frame, true, false, 4_B).error, http::inner::ws_frame_error::message_too_big);
}

TEST(WebSocketFrameEncode, ServerFramesAreUnmaskedAndMinimallyEncoded) {
    const auto short_frame = http::inner::encode_frame(websocket_opcode::text, "Hello");
    ASSERT_EQ(short_frame.size(), 7u);
    EXPECT_EQ(static_cast<uint8_t>(short_frame[0]), 0x81u);
    EXPECT_EQ(static_cast<uint8_t>(short_frame[1]), 0x05u);
    const auto short_parsed = parse_bytes(short_frame, false);
    ASSERT_EQ(short_parsed.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(short_parsed.header.masked);
    EXPECT_EQ(short_parsed.header.payload_length, 5u);

    const auto medium_frame = http::inner::encode_frame(websocket_opcode::binary, string(300, 'a').view());
    ASSERT_EQ(medium_frame.size(), 304u);
    EXPECT_EQ(static_cast<uint8_t>(medium_frame[1]), 126u);
    EXPECT_EQ(parse_bytes(medium_frame, false).header.payload_length, 300u);

    const auto large_frame = http::inner::encode_frame(websocket_opcode::text, string(70000, 'b').view());
    ASSERT_EQ(large_frame.size(), 70010u);
    EXPECT_EQ(static_cast<uint8_t>(large_frame[1]), 127u);
    EXPECT_EQ(parse_bytes(large_frame, false).header.payload_length, 70000u);

    const auto fin_and_rsv1 = http::inner::encode_frame(websocket_opcode::text, "x", true, true);
    EXPECT_EQ(static_cast<uint8_t>(fin_and_rsv1[0]), 0xC1u);
}

TEST(WebSocketUtf8, AcceptsValidSequences) {
    EXPECT_TRUE(http::inner::is_valid_utf8(""));
    EXPECT_TRUE(http::inner::is_valid_utf8("plain ascii"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xC3\xA9"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xE2\x82\xAC"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xF0\x9F\x98\x80"));
}

TEST(WebSocketUtf8, RejectsInvalidSequences) {
    EXPECT_FALSE(http::inner::is_valid_utf8("\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xC0\xAF"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xE0\x80\xAF"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xED\xA0\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xF4\x90\x80\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xE2\x82"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xFF"));
}

TEST(WebSocketClose, EmptyPayloadHasNoStatus) {
    const auto info = http::inner::parse_close_payload(string_view{});
    EXPECT_EQ(info.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::no_status_rcvd);
}

TEST(WebSocketClose, OneBytePayloadIsProtocolError) {
    EXPECT_EQ(http::inner::parse_close_payload(string_view("\x03", 1)).error,
              http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketClose, ParsesValidStatusAndReason) {
    const string payload("\x03\xE8"
                         "bye",
                         5);
    const auto info = http::inner::parse_close_payload(payload.view());
    EXPECT_EQ(info.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::normal_closure);
    EXPECT_EQ(info.reason, "bye");
}

TEST(WebSocketClose, RejectsReservedAndUnknownCodes) {
    const uint16_t invalid[] = {0, 999, 1004, 1005, 1006, 1015, 1016, 2000, 2999, 5000};
    for (const uint16_t code: invalid) {
        string payload;
        payload.push_back(static_cast<char>((code >> 8) & 0xFF));
        payload.push_back(static_cast<char>(code & 0xFF));
        const auto info = http::inner::parse_close_payload(payload.view());
        EXPECT_EQ(info.error, http::inner::ws_frame_error::protocol_error) << "code=" << code;
        EXPECT_FALSE(info.has_status) << "code=" << code;
    }
}

TEST(WebSocketClose, AcceptsPrivateUseAndStandardCodes) {
    const uint16_t valid[] = {1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 1012, 1013, 1014, 3000, 4999};
    for (const uint16_t code: valid) {
        string payload;
        payload.push_back(static_cast<char>((code >> 8) & 0xFF));
        payload.push_back(static_cast<char>(code & 0xFF));
        const auto info = http::inner::parse_close_payload(payload.view());
        EXPECT_EQ(info.error, http::inner::ws_frame_error::none) << "code=" << code;
        EXPECT_TRUE(info.has_status) << "code=" << code;
    }
}

TEST(WebSocketClose, RejectsInvalidReasonUtf8) {
    const string payload("\x03\xE8\xC0\xAF", 4);
    EXPECT_EQ(http::inner::parse_close_payload(payload.view()).error, http::inner::ws_frame_error::invalid_utf8);
}

TEST(WebSocketClose, CannotSendReservedCodes) {
    EXPECT_FALSE(http::inner::is_sendable_close_status(1004));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1005));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1006));
    EXPECT_FALSE(http::inner::is_sendable_close_status(1015));
    EXPECT_TRUE(http::inner::is_sendable_close_status(1000));
    EXPECT_TRUE(http::inner::is_sendable_close_status(1014));
    EXPECT_TRUE(http::inner::is_sendable_close_status(3000));
}

TEST(WebSocketClose, EncodesPayload) {
    const string payload = http::inner::encode_close_payload(websocket_status::normal_closure, "bye");
    ASSERT_EQ(payload.size(), 5u);
    EXPECT_EQ(static_cast<uint8_t>(payload[0]), 0x03u);
    EXPECT_EQ(static_cast<uint8_t>(payload[1]), 0xE8u);
    EXPECT_EQ(payload.tail(2), "bye");
}

TEST(WebSocketMessageAssembler, CompletesSingleTextFrame) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), "Hello");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.opcode, websocket_opcode::text);
    EXPECT_EQ(outcome.data, "Hello");
}

TEST(WebSocketMessageAssembler, CompletesFragmentedText) {
    http::inner::message_assembler assembler;
    auto outcome = assembler.push(frame_header(websocket_opcode::text, false), "Hel");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.complete);
    EXPECT_TRUE(assembler.in_progress());

    outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "lo");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "Hello");
    EXPECT_FALSE(assembler.in_progress());
}

TEST(WebSocketMessageAssembler, ValidatesUtf8AcrossFragmentBoundary) {
    http::inner::message_assembler assembler;
    const string first("\xE2\x82", 2);
    const string second("\xAC", 1);
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), first).error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), second);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, string("\xE2\x82\xAC", 3));
}

TEST(WebSocketMessageAssembler, RejectsInvalidUtf8) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), string("\xC0\xAF", 2));
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::invalid_utf8);
    EXPECT_FALSE(outcome.complete);
}

TEST(WebSocketMessageAssembler, BinaryMessagesSkipUtf8Validation) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::binary, true), string("\xFF", 1));
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
}

TEST(WebSocketMessageAssembler, RejectsUnexpectedContinuation) {
    http::inner::message_assembler assembler;
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "x");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketMessageAssembler, RejectsDataFrameDuringFragment) {
    http::inner::message_assembler assembler;
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), "a").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true), "b");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
}

TEST(WebSocketMessageAssembler, RejectsOversizedFragmentTotal) {
    http::inner::message_assembler assembler(10_B);
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::binary, false), "012345").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "678901");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    EXPECT_FALSE(assembler.in_progress());
    EXPECT_EQ(assembler.buffered_size(), 0u);
}

TEST(WebSocketMessageAssembler, RejectsSingleFrameOverLimit) {
    http::inner::message_assembler assembler(4_B);
    const auto outcome = assembler.push(frame_header(websocket_opcode::binary, true), "12345");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
}

#ifdef NEFORCE_SUPPORT_ZLIB

TEST(WebSocketMessageAssembler, DecompressesSingleFrameMessage) {
    websocket_deflate compressor(true, 15, true);
    websocket_deflate decompressor(false, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("compressed hello", true, 0_B, compressed), websocket_deflate::result::ok);

    http::inner::message_assembler assembler;
    assembler.set_decompressor(&decompressor);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true, true), compressed);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "compressed hello");
}

TEST(WebSocketMessageAssembler, DecompressesFragmentedMessage) {
    const string message = "fragmented permessage-deflate payload";
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process(message.view(), true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_GT(compressed.size(), 2u);

    const size_t split = compressed.size() / 2;
    const string first(compressed.data(), split);
    const string second(compressed.data() + split, compressed.size() - split);

    websocket_deflate decompressor(false, 15, true);
    http::inner::message_assembler assembler;
    assembler.set_decompressor(&decompressor);

    auto outcome = assembler.push(frame_header(websocket_opcode::text, false, true), first);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.complete);
    outcome = assembler.push(frame_header(websocket_opcode::continuation, true, false), second);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, message);
}

TEST(WebSocketMessageAssembler, RejectsCompressionBomb) {
    const string bomb = string(1024 * 1024, 'a');
    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process(bomb.view(), true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_LT(compressed.size(), 4096u);

    websocket_deflate decompressor(false, 15, true);
    http::inner::message_assembler assembler(4_KB);
    assembler.set_decompressor(&decompressor);
    const auto outcome = assembler.push(frame_header(websocket_opcode::text, true, true), compressed);
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    EXPECT_FALSE(outcome.complete);
}

#endif // NEFORCE_SUPPORT_ZLIB

TEST_F(WebsocketServerRoutingTest, CanUpgradeTracksRegisteredRoutes) {
    websocket_server server;
    EXPECT_FALSE(server.can_upgrade("/chat"));
    bool called = false;
    server.route("/chat", [&](websocket_server::session_ptr) { called = true; });
    EXPECT_TRUE(server.can_upgrade("/chat"));
    EXPECT_FALSE(server.can_upgrade("/other"));
    EXPECT_FALSE(called);

    server.remove_session(nullptr);
    server.sweep_sessions();
    server.stop();
    server.broadcast("ignored");
    EXPECT_EQ(server.session_count(), 0u);
}

TEST_F(WebsocketServerRoutingTest, SelectSubprotocolParsesTokensAndHonoursSelector) {
    websocket_server server;
    http_request request;
    request.set_header("Sec-WebSocket-Protocol", " chat , superchat,  ");
    EXPECT_TRUE(server.select_subprotocol(request).empty());

    vector<string> seen;
    server.set_subprotocol_selector([&seen](const vector<string>& protocols) {
        seen = protocols;
        return string("chat");
    });
    EXPECT_EQ(server.select_subprotocol(request), "chat");
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0], "chat");
    EXPECT_EQ(seen[1], "superchat");

    http_request tabs;
    tabs.set_header("Sec-WebSocket-Protocol", "\tchat\t");
    EXPECT_EQ(server.select_subprotocol(tabs), "chat");
    seen.clear();
    http_request empty_header;
    empty_header.set_header("Sec-WebSocket-Protocol", " , , ");
    EXPECT_TRUE(server.select_subprotocol(empty_header).empty());
    EXPECT_TRUE(seen.empty());
    http_request no_header;
    EXPECT_TRUE(server.select_subprotocol(no_header).empty());
    EXPECT_TRUE(seen.empty());
}

TEST(WebSocketFrameParse, NullDataAndDeflateLimitOverflow) {
    http::inner::ws_frame_header_info header;
    EXPECT_EQ(http::inner::parse_frame_header(nullptr, 0, true, false, 16_MB, header),
              http::inner::ws_frame_error::need_more_data);
    const auto frame = client_frame(websocket_opcode::text, "hello");
    const byte_size max_size(-1);
    const auto outcome = parse_bytes(frame, true, true, max_size);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(outcome.header.payload_length, 5u);
}

TEST(WebSocketUtf8, RejectsAdditionalInvalidSequences) {
    EXPECT_FALSE(http::inner::is_valid_utf8(string_view("\xF5\x80\x80\x80", 4)));
    EXPECT_FALSE(http::inner::is_valid_utf8(string_view("\xF0\x80\x80\x80", 4)));
    EXPECT_FALSE(http::inner::is_valid_utf8(string_view("\xC2\x41", 2)));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xF4\x8F\xBF\xBF"));
}

TEST(WebSocketClose, EncodesPayloadWithoutReason) {
    const string payload = http::inner::encode_close_payload(websocket_status::normal_closure, "");
    ASSERT_EQ(payload.size(), 2u);
    EXPECT_EQ(static_cast<uint8_t>(payload[0]), 0x03u);
    EXPECT_EQ(static_cast<uint8_t>(payload[1]), 0xE8u);
}

TEST(WebSocketMessageAssembler, MaxMessageSizeUpdatesAndLimits) {
    http::inner::message_assembler assembler(4_B);
    assembler.set_max_message_size(0_B);
    auto outcome = assembler.push(frame_header(websocket_opcode::binary, true), "12345");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    assembler.set_max_message_size(8_B);
    outcome = assembler.push(frame_header(websocket_opcode::binary, true), "12345678");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
}

TEST(WebSocketMessageAssembler, FirstFragmentOverLimitResets) {
    http::inner::message_assembler assembler(5_B);
    const auto outcome = assembler.push(frame_header(websocket_opcode::binary, false), "123456");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::message_too_big);
    EXPECT_FALSE(assembler.in_progress());
    EXPECT_EQ(assembler.buffered_size(), 0u);
}

TEST(WebSocketMessageAssembler, RejectsContinuationWithRsv1) {
    http::inner::message_assembler assembler;
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), "a").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true, true), "b");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
    EXPECT_FALSE(assembler.in_progress());
}

TEST(WebSocketMessageAssembler, RejectsControlOpcodesAndMissingDecompressor) {
    http::inner::message_assembler assembler;
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::ping, true), "x").error,
              http::inner::ws_frame_error::protocol_error);
    http::inner::message_assembler compressed;
    const auto outcome = compressed.push(frame_header(websocket_opcode::text, true, true), "x");
    EXPECT_EQ(outcome.error, http::inner::ws_frame_error::protocol_error);
#ifdef NEFORCE_SUPPORT_ZLIB
    websocket_deflate decompressor(false, 15, true);
    http::inner::message_assembler invalid;
    invalid.set_decompressor(&decompressor);
    const string garbage("\xFF\xFF\xFF\xFF", 4);
    const auto invalid_outcome = invalid.push(frame_header(websocket_opcode::text, true, true), garbage);
    EXPECT_EQ(invalid_outcome.error, http::inner::ws_frame_error::invalid_payload);
#endif
}

TEST(WebsocketSessionIoTest, ServerDeliversFramesPingPongAndCloseHandshake) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    websocket_server server;
    weak_ptr<websocket_session> created;
    mutex state_mutex;
    string last_text;
    string last_binary;
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([&, weak](const string& data, const websocket_opcode opcode) {
            {
                lock<mutex> lk(state_mutex);
                if (opcode == websocket_opcode::text) {
                    last_text = data;
                } else {
                    last_binary = data;
                }
            }
            if (const auto current = weak.lock()) {
                string reply = "echo:";
                reply += data;
                current->send(reply, opcode);
            }
        });
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            lock<mutex> lk(state_mutex);
            close_status = status;
            close_reason = reason;
            close_called.store(true);
        });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    EXPECT_EQ(server.session_count(), 1u);
    const auto session = created.lock();
    ASSERT_TRUE(session != nullptr);
    EXPECT_TRUE(session->is_open());
    EXPECT_FALSE(session->is_closing());
    ASSERT_TRUE(session->send("welcome"));
    auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_TRUE(frame.fin);
    EXPECT_FALSE(frame.masked);
    EXPECT_EQ(frame.payload, "welcome");

    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "hello"));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "echo:hello");
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(last_text, "hello");
    }

    const string binary("\x01\x02", 2);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::binary, binary.view()));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::binary);
    string expected_binary = "echo:";
    expected_binary += binary;
    EXPECT_EQ(frame.payload, expected_binary);
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(last_binary, binary);
    }

    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "Hel", false));
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::continuation, "lo", true));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "echo:Hello");
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(last_text, "Hello");
    }

    ASSERT_TRUE(send_client_frame(client, websocket_opcode::ping, "probe"));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::pong);
    EXPECT_EQ(frame.payload, "probe");

    ASSERT_TRUE(send_client_frame(client, websocket_opcode::pong, "ignored"));
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "after"));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "echo:after");

    const string close_data = close_payload(1000, "bye");
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, close_data.view()));
    frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(frame.payload.view());
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::normal_closure);
    EXPECT_TRUE(info.reason.empty());
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(close_called.load());
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(close_status, websocket_status::normal_closure);
        EXPECT_EQ(close_reason, "bye");
    }
    EXPECT_FALSE(session->is_open());
    for (int attempt = 0; attempt < 400 && server.session_count() > 0; ++attempt) {
        server.sweep_sessions();
        this_thread::sleep_for_ms(2);
    }
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, ServerBroadcastAndUnregisteredRouteHandling) {
    {
        tcp_socket client1;
        tcp_socket server1;
        tcp_socket client2;
        tcp_socket server2;
        ASSERT_TRUE(make_socket_pair(client1, server1));
        ASSERT_TRUE(make_socket_pair(client2, server2));
        websocket_server server;
        vector<weak_ptr<websocket_session>> created;
        server.route("/ws", [&](websocket_server::session_ptr session) { created.push_back(session); });
        http_request request;
        request.method = http_method::GET();
        request.path = "/ws";
        request.version = "HTTP/1.1";
        ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server1))));
        ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server2))));
        EXPECT_EQ(server.session_count(), 2u);
        server.broadcast("hello");
        auto first = read_frame(client1);
        auto second = read_frame(client2);
        ASSERT_TRUE(first.ok);
        ASSERT_TRUE(second.ok);
        EXPECT_EQ(first.opcode, websocket_opcode::text);
        EXPECT_EQ(first.payload, "hello");
        EXPECT_EQ(second.payload, "hello");

        const string binary("\x01\x02", 2);
        server.broadcast(binary, websocket_opcode::binary);
        first = read_frame(client1);
        second = read_frame(client2);
        ASSERT_TRUE(first.ok);
        ASSERT_TRUE(second.ok);
        EXPECT_EQ(first.opcode, websocket_opcode::binary);
        EXPECT_EQ(first.payload, binary);
        EXPECT_EQ(second.payload, binary);
        scope_thread stopper([&server] { server.stop(); });
        const auto close1 = read_frame(client1);
        EXPECT_TRUE(close1.ok);
        EXPECT_EQ(close1.opcode, websocket_opcode::close);
        if (close1.ok) {
            const auto info = http::inner::parse_close_payload(close1.payload.view());
            EXPECT_TRUE(info.has_status);
            EXPECT_EQ(info.status, websocket_status::going_away);
            EXPECT_EQ(info.reason, "Session stopped");
        }
        try {
            client1.close();
        } catch (const exception&) {
        }
        const auto close2 = read_frame(client2);
        EXPECT_TRUE(close2.ok);
        EXPECT_EQ(close2.opcode, websocket_opcode::close);
        try {
            client2.close();
        } catch (const exception&) {
        }
        stopper.join();
        EXPECT_EQ(server.session_count(), 0u);
    }
    {
        tcp_socket client;
        tcp_socket server_socket;
        ASSERT_TRUE(make_socket_pair(client, server_socket));
        websocket_server server;
        http_request request;
        request.method = http_method::GET();
        request.path = "/missing";
        request.version = "HTTP/1.1";
        EXPECT_FALSE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
        try {
            client.close();
        } catch (const exception&) {
        }
    }
    {
        tcp_socket client;
        tcp_socket server_socket;
        ASSERT_TRUE(make_socket_pair(client, server_socket));
        websocket_server server;
        server.route("/empty", websocket_server::session_handler{});
        http_request request;
        request.method = http_method::GET();
        request.path = "/empty";
        request.version = "HTTP/1.1";
        ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
        EXPECT_EQ(server.session_count(), 1u);
        scope_thread stopper([&server] { server.stop(); });
        const auto close = read_frame(client);
        EXPECT_TRUE(close.ok);
        EXPECT_EQ(close.opcode, websocket_opcode::close);
        try {
            client.close();
        } catch (const exception&) {
        }
        stopper.join();
        EXPECT_EQ(server.session_count(), 0u);
    }
}

TEST(WebsocketSessionIoTest, ReportsProtocolViolationsWithCloseFrames) {
    const auto unmasked = run_violation_case(client_frame(websocket_opcode::text, "hello", true, false, false));
    EXPECT_TRUE(unmasked.got_close_frame);
    EXPECT_EQ(unmasked.handler_status, websocket_status::protocol_error);
    EXPECT_EQ(unmasked.handler_reason, "WebSocket protocol error");
    EXPECT_EQ(unmasked.frame_status, websocket_status::protocol_error);
    EXPECT_EQ(unmasked.frame_reason, "WebSocket protocol error");

    const string invalid_utf8("\xC0\xAF", 2);
    const auto utf8 = run_violation_case(client_frame(websocket_opcode::text, invalid_utf8.view()));
    EXPECT_EQ(utf8.handler_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(utf8.handler_reason, "Invalid UTF-8 text message");
    EXPECT_EQ(utf8.frame_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(utf8.frame_reason, "Invalid UTF-8 text message");

    const auto too_big = run_violation_case(client_frame(websocket_opcode::text, "12345"), 4_B);
    EXPECT_EQ(too_big.handler_status, websocket_status::message_too_big);
    EXPECT_EQ(too_big.handler_reason, "Message exceeds size limit");
    EXPECT_EQ(too_big.frame_status, websocket_status::message_too_big);
    EXPECT_EQ(too_big.frame_reason, "Message exceeds size limit");

    const auto continuation = run_violation_case(client_frame(websocket_opcode::continuation, "x"));
    EXPECT_EQ(continuation.handler_status, websocket_status::protocol_error);
    EXPECT_EQ(continuation.frame_status, websocket_status::protocol_error);

    const auto short_close = run_violation_case(client_frame(websocket_opcode::close, string_view("\x03", 1)));
    EXPECT_EQ(short_close.handler_status, websocket_status::protocol_error);
    EXPECT_EQ(short_close.handler_reason, "Invalid close frame");
    EXPECT_EQ(short_close.frame_status, websocket_status::protocol_error);
    EXPECT_EQ(short_close.frame_reason, "Invalid close frame");

    const string invalid_close_reason("\x03\xE8\xC0\xAF", 4);
    const auto bad_close = run_violation_case(client_frame(websocket_opcode::close, invalid_close_reason.view()));
    EXPECT_EQ(bad_close.handler_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(bad_close.handler_reason, "Invalid close reason");
    EXPECT_EQ(bad_close.frame_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(bad_close.frame_reason, "Invalid close reason");

    const auto rsv1 = run_violation_case(client_frame(websocket_opcode::text, "x", true, true));
    EXPECT_EQ(rsv1.handler_status, websocket_status::protocol_error);
    EXPECT_TRUE(rsv1.got_close_frame);
}

TEST(WebsocketSessionIoTest, LifecycleAndSendQueueLimits) {
    {
        tcp_socket client;
        tcp_socket server_socket;
        ASSERT_TRUE(make_socket_pair(client, server_socket));
        auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
        EXPECT_FALSE(session->is_open());
        EXPECT_FALSE(session->is_closing());
        EXPECT_FALSE(session->send("x"));
        EXPECT_FALSE(session->send_binary("x"));
        session->close();
        session->set_max_message_size(0_B);
        EXPECT_EQ(session->max_message_size().bytes(), byte_size{16_MB}.bytes());
        session->set_max_message_size(64_B);
        EXPECT_EQ(session->max_message_size().bytes(), 64u);
        session->set_max_pending_bytes(128_B);
        EXPECT_EQ(session->max_pending_bytes().bytes(), 128u);
        websocket_deflate::config inactive;
        session->set_deflate_config(inactive);
        EXPECT_FALSE(session->has_deflate_config());
        EXPECT_FALSE(session->deflate_config().active);
        session->set_subprotocol("chat");
        EXPECT_EQ(session->subprotocol(), "chat");
        EXPECT_EQ(session->ssl_socket_ptr(), nullptr);
        session->start();
        EXPECT_TRUE(session->is_open());
        session->start();
        EXPECT_TRUE(session->is_open());
        EXPECT_TRUE(session->send("hi"));
        auto frame = read_frame(client);
        ASSERT_TRUE(frame.ok);
        EXPECT_EQ(frame.opcode, websocket_opcode::text);
        EXPECT_EQ(frame.payload, "hi");
        EXPECT_FALSE(session->send("hi", websocket_opcode::ping));
        scope_thread stopper([session] { session->stop(); });
        const auto close = read_frame(client);
        EXPECT_TRUE(close.ok);
        EXPECT_EQ(close.opcode, websocket_opcode::close);
        const auto info = http::inner::parse_close_payload(close.payload.view());
        EXPECT_TRUE(info.has_status);
        EXPECT_EQ(info.status, websocket_status::going_away);
        EXPECT_EQ(info.reason, "Session stopped");
        EXPECT_FALSE(session->is_open());
        EXPECT_TRUE(session->is_closing());
        try {
            client.close();
        } catch (const exception&) {
        }
        stopper.join();
        session->stop();
        EXPECT_FALSE(session->send("after"));
    }
    {
        tcp_socket client;
        tcp_socket server_socket;
        ASSERT_TRUE(make_socket_pair(client, server_socket));
        auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
        session->set_max_pending_bytes(8_B);
        bool close_called = false;
        websocket_status close_status = websocket_status::normal_closure;
        string close_reason;
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            close_called = true;
            close_status = status;
            close_reason = reason;
        });
        session->start();
        bool send_result = true;
        scope_thread sender([&] { send_result = session->send("123456789"); });
        const auto close = read_frame(client);
        EXPECT_TRUE(close.ok);
        EXPECT_EQ(close.opcode, websocket_opcode::close);
        const auto info = http::inner::parse_close_payload(close.payload.view());
        EXPECT_TRUE(info.has_status);
        EXPECT_EQ(info.status, websocket_status::message_too_big);
        EXPECT_EQ(info.reason, "Send queue limit exceeded");
        try {
            client.close();
        } catch (const exception&) {
        }
        sender.join();
        EXPECT_FALSE(send_result);
        for (int attempt = 0; attempt < 400 && !close_called; ++attempt) {
            this_thread::sleep_for_ms(5);
        }
        EXPECT_TRUE(close_called);
        EXPECT_EQ(close_status, websocket_status::message_too_big);
        EXPECT_EQ(close_reason, "Send queue limit exceeded");
        EXPECT_FALSE(session->is_open());
    }
}

TEST(WebsocketSessionIoTest, SanitisesRequestedCloseStatusAndReason) {
    auto verify_close = [](const websocket_status requested, const string& reason,
                           const websocket_status expected_status, const string& expected_reason) -> bool {
        tcp_socket client;
        tcp_socket server_socket;
        if (!make_socket_pair(client, server_socket)) {
            return false;
        }
        auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
        atomic<bool> closed{false};
        session->set_close_handler([&](const websocket_status, const string&) { closed.store(true); });
        session->start();
        scope_thread closer([session, requested, reason] { session->close(requested, reason); });
        const auto frame = read_frame(client);
        bool valid = frame.ok && frame.opcode == websocket_opcode::close;
        if (valid) {
            const auto info = http::inner::parse_close_payload(frame.payload.view());
            valid = info.has_status && info.status == expected_status && info.reason == expected_reason;
            if (valid) {
                EXPECT_EQ(info.status, expected_status);
                EXPECT_EQ(info.reason, expected_reason);
            }
        }
        EXPECT_TRUE(valid);
        if (valid) {
            const string peer_close = close_payload(1000);
            static_cast<void>(send_client_frame(client, websocket_opcode::close, peer_close.view()));
        } else {
            try {
                client.close();
            } catch (const exception&) {
            }
            session->stop();
        }
        for (int attempt = 0; attempt < 400 && !closed.load(); ++attempt) {
            this_thread::sleep_for_ms(5);
        }
        if (!closed.load()) {
            try {
                client.close();
            } catch (const exception&) {
            }
        }
        closer.join();
        closed = closed.load() || session->is_closing();
        const bool open = session->is_open();
        EXPECT_FALSE(open);
        try {
            client.close();
        } catch (const exception&) {
        }
        return valid && !open;
    };
    EXPECT_TRUE(
            verify_close(static_cast<websocket_status>(1005), "reason", websocket_status::normal_closure, "reason"));
    EXPECT_TRUE(verify_close(websocket_status::normal_closure, string(200, 'a'), websocket_status::normal_closure,
                             string(123, 'a')));
    EXPECT_TRUE(
            verify_close(websocket_status::normal_closure, string("\xFF", 1), websocket_status::normal_closure, ""));
}

TEST(WebsocketSessionIoTest, CloseFromMessageHandlerCompletesHandshake) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    websocket_server server;
    atomic<bool> close_called{false};
    server.route("/ws", [&](websocket_server::session_ptr session) {
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([weak](const string& data, const websocket_opcode) {
            if (data == "close-me") {
                if (const auto current = weak.lock()) {
                    current->close(websocket_status::normal_closure, "server-close");
                }
            }
        });
        session->set_close_handler([&](const websocket_status, const string&) { close_called.store(true); });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "close-me"));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::normal_closure);
    EXPECT_EQ(info.reason, "server-close");
    const string peer_close = close_payload(1000);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, peer_close.view()));
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(close_called.load());
    for (int attempt = 0; attempt < 400 && server.session_count() > 0; ++attempt) {
        server.sweep_sessions();
        this_thread::sleep_for_ms(2);
    }
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, HandlerExceptionsInvokeErrorHandler) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<int> error_count{0};
    string error_message;
    mutex state_mutex;
    session->set_message_handler([](const string&, const websocket_opcode) { throw exception("handler failed"); });
    session->set_error_handler([&](const exception& error) {
        lock<mutex> lk(state_mutex);
        error_count.fetch_add(1, memory_order_relaxed);
        error_message = error.what();
    });
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "boom"));
    for (int attempt = 0; attempt < 400 && error_count.load(memory_order_relaxed) < 1; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(session->is_open());
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "again"));
    for (int attempt = 0; attempt < 400 && error_count.load(memory_order_relaxed) < 2; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(error_count.load(memory_order_relaxed), 2);
        EXPECT_EQ(error_message, "handler failed");
    }
    try {
        client.close();
    } catch (const exception&) {
    }
    session->stop();
}

TEST(WebsocketSessionIoTest, DetectsPeerDisconnectAndReportsAbnormalClosure) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        close_called.store(true);
    });
    session->start();
    try {
        client.close();
    } catch (const exception&) {
    }
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(close_called.load());
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Connection lost");
    EXPECT_FALSE(session->is_open());
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(WebsocketSessionIoTest, CompressesAndDecompressesNegotiatedMessages) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    string received;
    atomic<bool> got_message{false};
    mutex state_mutex;
    session->set_message_handler([&](const string& data, const websocket_opcode) {
        lock<mutex> lk(state_mutex);
        received = data;
        got_message.store(true, memory_order_relaxed);
    });
    websocket_deflate::config cfg;
    cfg.active = true;
    cfg.client_max_window_bits = 15;
    cfg.server_max_window_bits = 15;
    cfg.client_no_context_takeover = true;
    cfg.server_no_context_takeover = true;
    session->set_deflate_config(cfg);
    EXPECT_TRUE(session->has_deflate_config());
    session->start();

    websocket_deflate compressor(true, 15, true);
    string compressed;
    ASSERT_EQ(compressor.process("compressed in", true, 0_B, compressed), websocket_deflate::result::ok);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, compressed.view(), true, true));
    for (int attempt = 0; attempt < 400 && !got_message.load(memory_order_relaxed); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    {
        lock<mutex> lk(state_mutex);
        EXPECT_TRUE(got_message.load(memory_order_relaxed));
        EXPECT_EQ(received, "compressed in");
    }

    ASSERT_TRUE(session->send("compressed out"));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_TRUE(frame.rsv1);
    EXPECT_FALSE(frame.masked);
    websocket_deflate decompressor(false, 15, true);
    string decoded;
    ASSERT_EQ(decompressor.process(frame.payload.view(), true, 0_B, decoded), websocket_deflate::result::ok);
    EXPECT_EQ(decoded, "compressed out");
    try {
        client.close();
    } catch (const exception&) {
    }
    session->stop();
}
#endif

TEST(WebSocketFrameParse, NeedsFullExtendedLengthField) {
    EXPECT_EQ(parse_bytes(bytes({0x82, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00})).error,
              http::inner::ws_frame_error::need_more_data);
    const byte_vector minimal = bytes({0x82, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00});
    const auto outcome = parse_bytes(minimal, false);
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(outcome.header.payload_length, 0x10000u);
    EXPECT_EQ(outcome.header.header_length, 10u);
}

TEST(WebSocketMessageAssembler, HandlesDefaultMaximumAndCompressedAccumulationLimit) {
    http::inner::message_assembler zero(0_B);
    auto outcome = zero.push(frame_header(websocket_opcode::binary, true), "ok");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);

    http::inner::message_assembler unlimited(byte_size(-1));
    outcome = unlimited.push(frame_header(websocket_opcode::text, false, true), "x");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_FALSE(outcome.complete);
    EXPECT_TRUE(unlimited.in_progress());
}

TEST(WebSocketMessageAssembler, AcceptsEmptyContinuationFragment) {
    http::inner::message_assembler assembler;
    EXPECT_EQ(assembler.push(frame_header(websocket_opcode::text, false), "a").error,
              http::inner::ws_frame_error::none);
    const auto outcome = assembler.push(frame_header(websocket_opcode::continuation, true), "");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "a");
}

TEST_F(WebsocketServerRoutingTest, HandleUpgradeAppliesSelectedSubprotocol) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    websocket_server server;
    websocket_server::session_ptr created;
    server.route("/ws", [&](websocket_server::session_ptr session) { created = session; });
    server.set_subprotocol_selector(
            [](const vector<string>& protocols) { return protocols.empty() ? string{} : protocols.front(); });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    request.set_header("Sec-WebSocket-Protocol", " chat , superchat");
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    EXPECT_EQ(created->subprotocol(), "chat");
    stop_active_server(server, client);
    EXPECT_EQ(server.session_count(), 0u);
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST_F(WebsocketServerRoutingTest, HandleUpgradeNegotiatesPermessageDeflate) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    websocket_server server;
    websocket_server::session_ptr created;
    server.route("/ws", [&](websocket_server::session_ptr session) { created = session; });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    request.set_header("Sec-WebSocket-Extensions", "permessage-deflate; client_max_window_bits=12");
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    EXPECT_TRUE(created->has_deflate_config());
    EXPECT_EQ(created->deflate_config().client_max_window_bits, 12);
    EXPECT_EQ(created->deflate_config().server_max_window_bits, 15);
    stop_active_server(server, client);
    EXPECT_EQ(server.session_count(), 0u);
}

TEST_F(WebsocketServerRoutingTest, HandleUpgradeIgnoresUnsupportedExtensions) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    websocket_server server;
    websocket_server::session_ptr created;
    server.route("/ws", [&](websocket_server::session_ptr session) { created = session; });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    request.set_header("Sec-WebSocket-Extensions", "x-unknown");
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    EXPECT_FALSE(created->has_deflate_config());
    stop_active_server(server, client);
}
#endif

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(WebsocketSessionIoTest, ReportsInvalidCompressedPayloadWithCloseFrame) {
    const string garbage("\xFF\xFF\xFF\xFF", 4);
    const auto result =
            run_violation_case(client_frame(websocket_opcode::text, garbage.view(), true, true), 16_MB, true);
    EXPECT_TRUE(result.got_close_frame);
    EXPECT_TRUE(result.handler_called);
    EXPECT_EQ(result.handler_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(result.handler_reason, "Invalid compressed payload");
    EXPECT_EQ(result.frame_status, websocket_status::invalid_frame_payload_data);
    EXPECT_EQ(result.frame_reason, "Invalid compressed payload");
}
#endif

TEST(WebsocketEventDrivenTest, DeliversMessagesAndCloseHandshakeThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    websocket_server server;
    server.set_reactor(ctx);
    websocket_server::session_ptr created;
    atomic<bool> got_message{false};
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    string received;
    mutex state_mutex;
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        const weak_ptr<websocket_session> weak = session;
        session->set_message_handler([&, weak](const string& data, const websocket_opcode) {
            {
                lock<mutex> lk(state_mutex);
                received = data;
                got_message.store(true);
            }
            if (const auto current = weak.lock()) {
                current->send("echo:" + data);
            }
        });
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            {
                lock<mutex> lk(state_mutex);
                close_status = status;
                close_reason = reason;
            }
            close_called.store(true);
        });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "hello"));
    ASSERT_TRUE(pump_until(ctx, [&] { return got_message.load(); }));
    static_cast<void>(ctx.run_one(50));
    const auto reply = read_frame(client);
    ASSERT_TRUE(reply.ok);
    EXPECT_EQ(reply.opcode, websocket_opcode::text);
    EXPECT_EQ(reply.payload, "echo:hello");
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(received, "hello");
    }
    this_thread::sleep_for_ms(600);
    static_cast<void>(ctx.run_one(20));
    const string close_data = close_payload(1000, "done");
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, close_data.view()));
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    {
        lock<mutex> lk(state_mutex);
        EXPECT_EQ(close_status, websocket_status::normal_closure);
        EXPECT_EQ(close_reason, "done");
    }
    ASSERT_TRUE(created != nullptr);
    EXPECT_FALSE(created->is_open());
    created->start();
    EXPECT_FALSE(created->is_open());
    server.sweep_sessions();
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, ServerInitiatedCloseHandshakeCompletesThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    websocket_server server;
    server.set_reactor(ctx);
    websocket_server::session_ptr created;
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            close_status = status;
            close_reason = reason;
            close_called.store(true);
        });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    created->close(websocket_status::going_away, "server-close");
    EXPECT_TRUE(created->is_closing());
    EXPECT_FALSE(created->is_open());
    static_cast<void>(ctx.run_one(50));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::going_away);
    EXPECT_EQ(info.reason, "server-close");
    const string peer_close = close_payload(1001);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, peer_close.view()));
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    EXPECT_EQ(close_status, websocket_status::going_away);
    EXPECT_EQ(close_reason, "server-close");
    server.sweep_sessions();
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, PeerDisconnectStopsSessionThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    websocket_server server;
    server.set_reactor(ctx);
    websocket_server::session_ptr created;
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            close_status = status;
            close_reason = reason;
            close_called.store(true);
        });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    try {
        client.close();
    } catch (const exception&) {
    }
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Connection lost");
    EXPECT_FALSE(created->is_open());
    server.sweep_sessions();
    EXPECT_EQ(server.session_count(), 0u);
}

TEST(WebsocketEventDrivenTest, ControlQueueOverflowClosesWithMessageTooBig) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    websocket_server server;
    server.set_reactor(ctx);
    websocket_server::session_ptr created;
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        session->set_close_handler([&](const websocket_status status, const string& reason) {
            close_status = status;
            close_reason = reason;
            close_called.store(true);
        });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    const string payload(125, 'p');
    byte_vector pings;
    for (int i = 0; i < 4; ++i) {
        const auto frame = client_frame(websocket_opcode::ping, payload.view(), true, false, true);
        pings.insert(pings.end(), frame.begin(), frame.end());
    }
    ASSERT_TRUE(send_frame_bytes(client, pings));
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    int pongs = 0;
    bool got_close = false;
    websocket_status frame_status = websocket_status::normal_closure;
    string frame_reason;
    for (int i = 0; i < 5; ++i) {
        const auto frame = read_frame(client);
        if (!frame.ok) {
            break;
        }
        if (frame.opcode == websocket_opcode::pong) {
            ++pongs;
        } else if (frame.opcode == websocket_opcode::close) {
            got_close = true;
            const auto info = http::inner::parse_close_payload(frame.payload.view());
            if (info.has_status) {
                frame_status = info.status;
            }
            frame_reason = info.reason;
            break;
        }
    }
    EXPECT_EQ(pongs, 2);
    ASSERT_TRUE(got_close);
    EXPECT_EQ(frame_status, websocket_status::message_too_big);
    EXPECT_EQ(frame_reason, "Control queue overflow");
    EXPECT_EQ(close_status, websocket_status::message_too_big);
    EXPECT_EQ(close_reason, "Control queue overflow");
    server.sweep_sessions();
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, ResumesStalledWriteWhenSocketBecomesWritable) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<stalling_write_socket>(server_socket.release());
    stalling_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> close_called{false};
    session->set_close_handler([&](const websocket_status, const string&) { close_called.store(true); });
    session->set_reactor(ctx);
    raw->stall_next = true;
    session->start();
    ASSERT_TRUE(session->send("stalled"));
    static_cast<void>(ctx.run_one(20));
    static_cast<void>(ctx.run_one(50));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "stalled");
    session->stop();
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    EXPECT_TRUE(close_called.load());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, QueueLimitFailureDropsQueuedDataAndSendsClose) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_max_pending_bytes(8_B);
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        close_called.store(true);
    });
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("a"));
    EXPECT_FALSE(session->send("bcde"));
    static_cast<void>(ctx.run_one(20));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::message_too_big);
    EXPECT_EQ(info.reason, "Send queue limit exceeded");
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    EXPECT_EQ(close_status, websocket_status::message_too_big);
    EXPECT_EQ(close_reason, "Send queue limit exceeded");
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, WriteFailureInvokesErrorHandlerAndStopsSession) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto sock = make_unique<failing_write_socket>(server_socket.release());
    failing_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<int> error_count{0};
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_error_handler([&](const exception&) {
        error_count.fetch_add(1);
        throw exception("error handler failed");
    });
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        close_called.store(true);
    });
    raw->fail_send = true;
    session->start();
    ASSERT_TRUE(session->send("payload"));
    for (int attempt = 0; attempt < 400 && error_count.load() == 0; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_GE(error_count.load(), 1);
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(close_called.load());
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Send failed");
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
    this_thread::sleep_for_ms(20);
}

TEST(WebsocketSessionIoTest, ReadFailureInvokesErrorHandlerAndStopsSession) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto sock = make_unique<failing_receive_socket>(server_socket.release());
    failing_receive_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<int> error_count{0};
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_error_handler([&](const exception&) {
        error_count.fetch_add(1);
        throw exception("error handler failed");
    });
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        close_called.store(true);
    });
    raw->fail_receive = true;
    session->start();
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_GE(error_count.load(), 1);
    EXPECT_TRUE(close_called.load());
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Connection lost");
    EXPECT_FALSE(session->is_open());
    this_thread::sleep_for_ms(20);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, HandlerAndErrorHandlerExceptionsAreContained) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<int> error_count{0};
    session->set_message_handler([](const string&, const websocket_opcode) { throw exception("handler failed"); });
    session->set_error_handler([&](const exception&) {
        error_count.fetch_add(1);
        throw exception("error handler failed");
    });
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "boom"));
    for (int attempt = 0; attempt < 400 && error_count.load() < 1; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(session->is_open());
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "again"));
    for (int attempt = 0; attempt < 400 && error_count.load() < 2; ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_EQ(error_count.load(), 2);
    EXPECT_TRUE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
    session->stop();
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(WebsocketSessionIoTest, CompressedSendQueueLimitReportsClose) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    websocket_deflate::config cfg;
    cfg.active = true;
    cfg.client_max_window_bits = 15;
    cfg.server_max_window_bits = 15;
    cfg.client_no_context_takeover = true;
    cfg.server_no_context_takeover = true;
    session->set_deflate_config(cfg);
    session->set_max_pending_bytes(1_B);
    atomic<bool> close_called{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        close_called.store(true);
    });
    session->start();
    bool send_result = true;
    scope_thread sender([&] { send_result = session->send("payload payload payload"); });
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    EXPECT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::message_too_big);
    EXPECT_EQ(info.reason, "Send queue limit exceeded");
    try {
        client.close();
    } catch (const exception&) {
    }
    sender.join();
    EXPECT_FALSE(send_result);
    for (int attempt = 0; attempt < 400 && !close_called.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(close_called.load());
    EXPECT_EQ(close_status, websocket_status::message_too_big);
    EXPECT_EQ(close_reason, "Send queue limit exceeded");
}

TEST(WebsocketSessionIoTest, DeflateFailureFallsBackToUncompressedFrame) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    websocket_deflate::config cfg;
    cfg.active = true;
    cfg.client_max_window_bits = 15;
    cfg.server_max_window_bits = 8;
    session->set_deflate_config(cfg);
    EXPECT_TRUE(session->has_deflate_config());
    session->start();
    ASSERT_TRUE(session->send("fallback"));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_FALSE(frame.rsv1);
    EXPECT_EQ(frame.payload, "fallback");
    try {
        client.close();
    } catch (const exception&) {
    }
    session->stop();
}
#endif

TEST(WebsocketSessionIoTest, ConstAccessorsExposeSocketAndNullSslPointer) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    const websocket_session& view = *session;
    EXPECT_EQ(&view.socket(), &session->socket());
    EXPECT_EQ(view.ssl_socket_ptr(), nullptr);
    EXPECT_EQ(session->ssl_socket_ptr(), nullptr);
    EXPECT_EQ(view.max_message_size().bytes(), byte_size{16_MB}.bytes());
    EXPECT_EQ(view.max_pending_bytes().bytes(), byte_size{8_MB}.bytes());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebSocketClose, EmptyCloseFrameRepliesEmptyAndReportsNoStatus) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<bool> closed{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        closed.store(true);
    });
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, string_view{}));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::close);
    EXPECT_TRUE(frame.payload.empty());
    for (int attempt = 0; attempt < 400 && !closed.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(closed.load());
    EXPECT_EQ(close_status, websocket_status::no_status_rcvd);
    EXPECT_TRUE(close_reason.empty());
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, CloseFromHandlerTwiceKeepsFirstRequest) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    atomic<bool> closed{false};
    session->set_message_handler(
            [weak = weak_ptr<websocket_session>(session)](const string& data, const websocket_opcode) {
                if (data == "close-twice") {
                    if (const auto current = weak.lock()) {
                        current->close(websocket_status::normal_closure, "first");
                        current->close(websocket_status::going_away, "second");
                    }
                }
            });
    session->set_close_handler([&](const websocket_status, const string&) { closed.store(true); });
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "close-twice"));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    ASSERT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::normal_closure);
    EXPECT_EQ(info.reason, "first");
    const string peer_close = close_payload(1000);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, peer_close.view()));
    for (int attempt = 0; attempt < 400 && !closed.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(closed.load());
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, CloseHandlerExceptionIsContained) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    session->set_close_handler([](const websocket_status, const string&) { throw exception("close handler failed"); });
    session->start();
    ASSERT_NO_THROW(session->stop());
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, StackSessionRunsThreadsWithoutSharedOwner) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    {
        websocket_session session(make_unique<tcp_socket>(move(server_socket)), nullptr);
        session.start();
        ASSERT_TRUE(session.is_open());
        ASSERT_TRUE(session.send("stack"));
        const auto message = read_frame(client);
        ASSERT_TRUE(message.ok);
        EXPECT_EQ(message.opcode, websocket_opcode::text);
        EXPECT_EQ(message.payload, "stack");
        scope_thread stopper([&session] { session.stop(); });
        const auto close = read_frame(client);
        ASSERT_TRUE(close.ok);
        EXPECT_EQ(close.opcode, websocket_opcode::close);
        const auto info = http::inner::parse_close_payload(close.payload.view());
        ASSERT_TRUE(info.has_status);
        EXPECT_EQ(info.status, websocket_status::going_away);
        EXPECT_EQ(info.reason, "Session stopped");
        try {
            client.close();
        } catch (const exception&) {
        }
        stopper.join();
        EXPECT_FALSE(session.is_open());
    }
}

TEST(WebsocketEventDrivenTest, PartialFramesAreBufferedUntilComplete) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<counting_receive_socket>(server_socket.release());
    counting_receive_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    mutex state_mutex;
    vector<string> received;
    atomic<int> message_count{0};
    session->set_message_handler([&](const string& data, const websocket_opcode) {
        lock<mutex> lk(state_mutex);
        received.push_back(data);
        message_count.fetch_add(1);
    });
    session->set_reactor(ctx);
    session->start();

    const auto first = client_frame(websocket_opcode::text, "hello");
    client.send_all(memory_view<const char>(reinterpret_cast<const char*>(first.data()), 1));
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->receive_calls.load(memory_order_relaxed) >= 2; }));
    EXPECT_EQ(message_count.load(), 0);
    client.send_all(memory_view<const char>(reinterpret_cast<const char*>(first.data()) + 1, first.size() - 1));
    ASSERT_TRUE(pump_until(ctx, [&] { return message_count.load() >= 1; }));
    {
        lock<mutex> lk(state_mutex);
        ASSERT_EQ(received.size(), 1u);
        EXPECT_EQ(received[0], "hello");
    }

    const auto second = client_frame(websocket_opcode::binary, "payload");
    client.send_all(memory_view<const char>(reinterpret_cast<const char*>(second.data()), 8));
    const int baseline = raw->receive_calls.load(memory_order_relaxed);
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->receive_calls.load(memory_order_relaxed) >= baseline + 2; }));
    EXPECT_EQ(message_count.load(), 1);
    client.send_all(memory_view<const char>(reinterpret_cast<const char*>(second.data()) + 8, second.size() - 8));
    ASSERT_TRUE(pump_until(ctx, [&] { return message_count.load() >= 2; }));
    {
        lock<mutex> lk(state_mutex);
        ASSERT_EQ(received.size(), 2u);
        EXPECT_EQ(received[1], "payload");
    }

    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, SendExceptionStopsSessionThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<failing_write_socket>(server_socket.release());
    failing_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> closed{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        closed.store(true);
    });
    raw->fail_send = true;
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("payload"));
    ASSERT_TRUE(pump_until(ctx, [&] { return closed.load(); }));
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Send failed");
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, NegativeSendStopsSessionThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<negative_send_socket>(server_socket.release());
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> closed{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        closed.store(true);
    });
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("payload"));
    ASSERT_TRUE(pump_until(ctx, [&] { return closed.load(); }));
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Send failed");
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST(WebsocketEventDrivenTest, WouldBlockSendRetriesThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<would_block_send_socket>(server_socket.release());
    would_block_send_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    bool close_called = false;
    session->set_close_handler([&](const websocket_status, const string&) { close_called = true; });
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("retry"));
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->sent_bytes.load(memory_order_relaxed) >= 7u; }));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "retry");
    EXPECT_FALSE(close_called);
    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}
#endif

TEST(WebsocketEventDrivenTest, PartialWritesCompleteThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<partial_write_socket>(server_socket.release());
    partial_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("segmented"));
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->sent_bytes.load(memory_order_relaxed) >= 11u; }));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::text);
    EXPECT_EQ(frame.payload, "segmented");
    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, SslPeerCloseDoesNotStopSession) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<ssl_flag_socket>(server_socket.release());
    ssl_flag_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> closed{false};
    session->set_close_handler([&](const websocket_status, const string&) { closed.store(true); });
    session->set_reactor(ctx);
    session->start();
    try {
        client.close();
    } catch (const exception&) {
    }
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->receive_calls.load(memory_order_relaxed) >= 1; }));
    EXPECT_FALSE(closed.load());
    EXPECT_TRUE(session->is_open());
    session->stop();
}

TEST(WebsocketSessionIoTest, DestructorDetachesEventDrivenSocket) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    socket_lifecycle state;
    auto session =
            make_shared<websocket_session>(make_unique<tracked_socket>(server_socket.release(), &state), nullptr);
    session->set_reactor(ctx);
    EXPECT_FALSE(session->is_open());
    session.reset();
    EXPECT_TRUE(state.destroyed.load());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, BroadcastSkipsClosingSessionsThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    websocket_server server;
    server.set_reactor(ctx);
    websocket_server::session_ptr created;
    atomic<bool> close_called{false};
    server.route("/ws", [&](websocket_server::session_ptr session) {
        created = session;
        session->set_close_handler([&](const websocket_status, const string&) { close_called.store(true); });
    });
    http_request request;
    request.method = http_method::GET();
    request.path = "/ws";
    request.version = "HTTP/1.1";
    ASSERT_TRUE(server.handle_upgrade(request, make_unique<tcp_socket>(move(server_socket))));
    ASSERT_TRUE(created != nullptr);
    created->close(websocket_status::going_away, "closing");
    EXPECT_FALSE(created->is_open());
    server.broadcast("ignored");
    static_cast<void>(ctx.run_one(50));
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    ASSERT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::going_away);
    EXPECT_EQ(info.reason, "closing");
    const string peer_close = close_payload(1001);
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::close, peer_close.view()));
    ASSERT_TRUE(pump_until(ctx, [&] { return close_called.load(); }));
    server.sweep_sessions();
    EXPECT_EQ(server.session_count(), 0u);
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, AbortingWriteQueueDropsPendingMessages) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto sock = make_unique<blocking_send_socket>(server_socket.release());
    blocking_send_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> closed{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        closed.store(true);
    });
    session->start();
    ASSERT_TRUE(session->send("first"));
    for (int attempt = 0; attempt < 400 && !raw->send_started.load(); ++attempt) {
        this_thread::sleep_for_ms(1);
    }
    ASSERT_TRUE(raw->send_started.load());
    ASSERT_TRUE(session->send("second"));
    ASSERT_TRUE(send_frame_bytes(client, client_frame(websocket_opcode::text, "bad", true, false, false)));
    for (int attempt = 0; attempt < 400 && !session->is_closing(); ++attempt) {
        this_thread::sleep_for_ms(1);
    }
    ASSERT_TRUE(session->is_closing());
    raw->release.store(true);
    for (int attempt = 0; attempt < 400 && !closed.load(); ++attempt) {
        this_thread::sleep_for_ms(5);
    }
    EXPECT_TRUE(closed.load());
    EXPECT_EQ(close_status, websocket_status::protocol_error);
    EXPECT_EQ(close_reason, "WebSocket protocol error");
    const auto first = read_frame(client);
    ASSERT_TRUE(first.ok);
    EXPECT_EQ(first.opcode, websocket_opcode::text);
    EXPECT_EQ(first.payload, "first");
    const auto close = read_frame(client);
    ASSERT_TRUE(close.ok);
    EXPECT_EQ(close.opcode, websocket_opcode::close);
    const auto info = http::inner::parse_close_payload(close.payload.view());
    ASSERT_TRUE(info.has_status);
    EXPECT_EQ(info.status, websocket_status::protocol_error);
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, ReceiveExceptionStopsSessionThroughReactor) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<failing_receive_socket>(server_socket.release());
    failing_receive_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    atomic<bool> closed{false};
    websocket_status close_status = websocket_status::normal_closure;
    string close_reason;
    session->set_close_handler([&](const websocket_status status, const string& reason) {
        close_status = status;
        close_reason = reason;
        closed.store(true);
    });
    raw->fail_receive = true;
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::text, "payload"));
    ASSERT_TRUE(pump_until(ctx, [&] { return closed.load(); }));
    EXPECT_EQ(close_status, websocket_status::abnormal_closure);
    EXPECT_EQ(close_reason, "Receive failed");
    EXPECT_FALSE(session->is_open());
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebSocketFrameEncode, LengthBoundariesUseMinimalEncoding) {
    const string payload126(126, 'a');
    const auto at126 = http::inner::encode_frame(websocket_opcode::text, payload126.view());
    ASSERT_EQ(at126.size(), 130u);
    EXPECT_EQ(static_cast<uint8_t>(at126[1]), 126u);
    const auto parsed126 = parse_bytes(at126, false);
    ASSERT_EQ(parsed126.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(parsed126.header.payload_length, 126u);
    EXPECT_EQ(parsed126.header.header_length, 4u);

    const string payload65535(65535, 'b');
    const auto at65535 = http::inner::encode_frame(websocket_opcode::text, payload65535.view());
    ASSERT_EQ(at65535.size(), 65539u);
    EXPECT_EQ(static_cast<uint8_t>(at65535[1]), 126u);
    const auto parsed65535 = parse_bytes(at65535, false);
    ASSERT_EQ(parsed65535.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(parsed65535.header.payload_length, 65535u);
    EXPECT_EQ(parsed65535.header.header_length, 4u);
}

TEST(WebSocketUtf8, CodePointBoundarySequences) {
    EXPECT_TRUE(http::inner::is_valid_utf8("\xC2\x80"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xE0\xA0\x80"));
    EXPECT_TRUE(http::inner::is_valid_utf8("\xF0\x90\x80\x80"));
    EXPECT_FALSE(http::inner::is_valid_utf8("\xED\xBF\xBF"));

    const string backing("\x41\x80", 2);
    EXPECT_TRUE(http::inner::is_valid_utf8(string_view(backing.data(), 1)));
}

TEST(WebSocketFrameParse, BoundaryLengthsAndControlFrameLimits) {
    const auto two_byte = parse_bytes(bytes({0x89, 0x00}), false);
    ASSERT_EQ(two_byte.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(two_byte.header.header_length, 2u);
    EXPECT_EQ(two_byte.header.payload_length, 0u);

    const auto fragmented_close = parse_bytes(bytes({0x08, 0x80, 1, 2, 3, 4}));
    EXPECT_EQ(fragmented_close.error, http::inner::ws_frame_error::protocol_error);

    const auto control125 = parse_bytes(client_frame(websocket_opcode::ping, string(125, 'p').view()));
    ASSERT_EQ(control125.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(control125.header.payload_length, 125u);

    const auto minimal16 = parse_bytes(bytes({0x82, 0x7E, 0x00, 0x7E}), false);
    ASSERT_EQ(minimal16.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(minimal16.header.payload_length, 126u);

    const auto nonminimal64 = parse_bytes(bytes({0x82, 0xFF, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF}), false);
    EXPECT_EQ(nonminimal64.error, http::inner::ws_frame_error::protocol_error);

    const auto exact_limit = parse_bytes(client_frame(websocket_opcode::binary, "1234"), true, false, 4_B);
    ASSERT_EQ(exact_limit.error, http::inner::ws_frame_error::none);
    EXPECT_EQ(exact_limit.header.payload_length, 4u);
}

TEST(WebSocketFrameParse, ApplyMaskWithZeroLengthLeavesDataUnchanged) {
    byte_t data[2] = {0x11, 0x22};
    const byte_t key[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    http::inner::apply_mask(data, 0, key);
    EXPECT_EQ(data[0], 0x11);
    EXPECT_EQ(data[1], 0x22);
}

TEST(WebSocketMessageAssembler, AcceptsFragmentsAtExactAccumulationLimit) {
    http::inner::message_assembler single(5_B);
    auto outcome = single.push(frame_header(websocket_opcode::binary, false), "12345");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(single.in_progress());
    EXPECT_EQ(single.buffered_size(), 5u);

    http::inner::message_assembler continued(5_B);
    ASSERT_EQ(continued.push(frame_header(websocket_opcode::binary, false), "123").error,
              http::inner::ws_frame_error::none);
    outcome = continued.push(frame_header(websocket_opcode::continuation, true), "45");
    ASSERT_EQ(outcome.error, http::inner::ws_frame_error::none);
    EXPECT_TRUE(outcome.complete);
    EXPECT_EQ(outcome.data, "12345");
}

TEST(WebsocketEventDrivenTest, StalledWriteYieldsToReactorBeforeRetry) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<stalling_write_socket>(server_socket.release());
    stalling_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    session->set_reactor(ctx);
    session->start();
    raw->stall_next = true;
    ASSERT_TRUE(session->send("stall"));
    static_cast<void>(ctx.run_one(20));
    EXPECT_EQ(raw->send_calls.load(memory_order_relaxed), 1);
    EXPECT_EQ(raw->sent_bytes.load(memory_order_relaxed), 0u);
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->sent_bytes.load(memory_order_relaxed) >= 7u; }));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.payload, "stall");
    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketEventDrivenTest, FinishedFramesReleaseCurrentWriteBuffer) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    reactor ctx;
    auto sock = make_unique<partial_write_socket>(server_socket.release());
    partial_write_socket* raw = sock.get();
    auto session = make_shared<websocket_session>(move(sock), nullptr);
    session->set_reactor(ctx);
    session->start();
    ASSERT_TRUE(session->send("first"));
    ASSERT_TRUE(session->send("second"));
    ASSERT_TRUE(pump_until(ctx, [&] { return raw->sent_bytes.load(memory_order_relaxed) >= 15u; }));
    const auto first = read_frame(client);
    ASSERT_TRUE(first.ok);
    EXPECT_EQ(first.payload, "first");
    const auto second = read_frame(client);
    ASSERT_TRUE(second.ok);
    EXPECT_EQ(second.payload, "second");
    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}

TEST(WebsocketSessionIoTest, EmptyPingFrameAtTwoByteHeaderIsAnswered) {
    tcp_socket client;
    tcp_socket server_socket;
    ASSERT_TRUE(make_socket_pair(client, server_socket));
    auto session = make_shared<websocket_session>(make_unique<tcp_socket>(move(server_socket)), nullptr);
    session->start();
    ASSERT_TRUE(send_client_frame(client, websocket_opcode::ping, string_view{}));
    const auto frame = read_frame(client);
    ASSERT_TRUE(frame.ok);
    EXPECT_EQ(frame.opcode, websocket_opcode::pong);
    EXPECT_TRUE(frame.payload.empty());
    session->stop();
    try {
        client.close();
    } catch (const exception&) {
    }
}
