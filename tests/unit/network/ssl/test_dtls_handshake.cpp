#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/dtls_io.hpp"
#include "../../../../src/network/ssl/dtls_record.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/sync/mutex.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;
using neforce::test::resource_path;

namespace {
    byte_vector dtls_record_of(const tls_content_type type, const uint64_t sequence, const byte_vector& payload) {
        byte_vector record;
        record.push_back(static_cast<byte_t>(type));
        record.push_back(0xFE);
        record.push_back(0xFD);
        record.push_back(0x00);
        record.push_back(0x00);
        for (int shift = 40; shift >= 0; shift -= 8) {
            record.push_back(static_cast<byte_t>((sequence >> shift) & 0xFF));
        }
        record.push_back(static_cast<byte_t>((payload.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(payload.size() & 0xFF));
        record.insert(record.end(), payload.begin(), payload.end());
        return record;
    }

    byte_vector dtls_server_hello(const uint64_t record_sequence, const uint16_t message_sequence,
                                  const byte_t point_format) {
        byte_vector body;
        body.push_back(0xFE);
        body.push_back(0xFD);
        const byte_vector random = byte_vector(32, 0x51);
        body.insert(body.end(), random.begin(), random.end());
        body.push_back(0x00);
        body.push_back(0xC0);
        body.push_back(0x2F);
        body.push_back(0x00);
        byte_vector extensions;
        extensions.push_back(0x00);
        extensions.push_back(0x0B);
        extensions.push_back(0x00);
        extensions.push_back(0x02);
        extensions.push_back(0x01);
        extensions.push_back(point_format);
        body.push_back(0x00);
        body.push_back(static_cast<byte_t>(extensions.size()));
        body.insert(body.end(), extensions.begin(), extensions.end());
        return dtls_record_of(tls_content_type::handshake, record_sequence,
                              dtls_serialize_handshake(handshake_server_hello, message_sequence, body.view()));
    }

    byte_vector dtls_hello_request(const uint64_t record_sequence, const uint16_t message_sequence) {
        return dtls_record_of(tls_content_type::handshake, record_sequence,
                              dtls_serialize_handshake(handshake_hello_request, message_sequence, const_byte_view()));
    }

    byte_vector dtls_fatal_alert(const uint64_t record_sequence) {
        byte_vector payload;
        payload.push_back(2);
        payload.push_back(40);
        return dtls_record_of(tls_content_type::alert, record_sequence, payload);
    }

    struct dtls_client_result {
        bool established{false};
        string error;
    };

    template <typename Script>
    dtls_client_result run_dtls12_client(const Script& server_script) {
        dtls_client_result result;
        udp_socket server;
        server.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return result;
        }
        server.bind(*bind_address);
        server.set_receive_timeout(milliseconds(5000));
        const auto endpoint = server.local_endpoint();
        if (!endpoint) {
            return result;
        }
        thread worker([&]() {
            byte_vector buffer(65535);
            try {
                const auto peer =
                        server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                if (peer.first <= 0) {
                    return;
                }
                server_script(server, peer.second);
            } catch (...) {
            }
        });

        ssl_context context(ssl_method::dtls_client);
        udp_socket client;
        client.open(ip_family::inet4);
        const auto client_bind = ip_address::parse("127.0.0.1", ports(0));
        if (!client_bind) {
            worker.join();
            return result;
        }
        client.bind(*client_bind);
        client.connect(*endpoint);
        ssl_stream stream(context);
        stream.set_fd(client.native_handle());
        result.established = stream.connect();
        result.error = stream.last_error();
        worker.join();
        stream.close();
        return result;
    }

    void send_dtls(udp_socket& socket, const ip_address& peer, const byte_vector& datagram) {
        socket.send_to(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()), peer);
    }

    bool parse_ack_numbers(const byte_vector& datagram, vector<dtls13_record_number>& numbers) {
        if (datagram.size() < 13 || datagram[0] != static_cast<byte_t>(dtls13_content_type_ack)) {
            return false;
        }
        byte_reader reader(datagram.view());
        const optional<uint8_t> type = reader.read_u8();
        const optional<uint16_t> version = reader.read_be16();
        const optional<uint16_t> epoch = reader.read_be16();
        const optional<uint64_t> sequence = reader.read_be48();
        const optional<uint16_t> length = reader.read_be16();
        if (!type || !version || !epoch || !sequence || !length) {
            return false;
        }
        const optional<const_byte_view> body = reader.read_bytes(*length);
        if (!body) {
            return false;
        }
        const optional<vector<dtls13_record_number>> parsed = dtls13_record_layer::parse_ack(*body);
        if (!parsed) {
            return false;
        }
        numbers = *parsed;
        return true;
    }

    struct dtls13_relay {
        udp_socket client_facing;
        udp_socket server_facing;
        ip_address client_endpoint;
        ip_address server_endpoint;
        atomic<bool> stop{false};
        mutex capture_mutex;
        vector<byte_vector> client_to_server;
        thread upstream;
        thread downstream;

        bool start(const ip_address& client, const ip_address& server) {
            client_endpoint = client;
            server_endpoint = server;
            client_facing.open(ip_family::inet4);
            server_facing.open(ip_family::inet4);
            const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
            if (!bind_address) {
                return false;
            }
            client_facing.bind(*bind_address);
            server_facing.bind(*bind_address);
            client_facing.set_receive_timeout(milliseconds(20));
            server_facing.set_receive_timeout(milliseconds(20));
            upstream = thread([this]() { pump(client_facing, server_facing, server_endpoint, true); });
            downstream = thread([this]() { pump(server_facing, client_facing, client_endpoint, false); });
            return true;
        }

        void pump(udp_socket& from, udp_socket& to, const ip_address& destination, const bool capture) {
            byte_vector buffer(65535);
            while (!stop.load()) {
                try {
                    const auto peer =
                            from.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (peer.first <= 0) {
                        continue;
                    }
                    const byte_vector datagram(buffer.begin(), buffer.begin() + peer.first);
                    if (capture) {
                        lock<mutex> guard(capture_mutex);
                        client_to_server.push_back(datagram);
                    }
                    to.send_to(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()),
                               destination);
                } catch (...) {
                    continue;
                }
            }
        }

        vector<byte_vector> captured() {
            lock<mutex> guard(capture_mutex);
            return client_to_server;
        }

        void finish() {
            stop.store(true);
            if (upstream.joinable()) {
                upstream.join();
            }
            if (downstream.joinable()) {
                downstream.join();
            }
        }
    };

    struct dtls13_session {
        udp_socket server_socket;
        udp_socket client_socket;
        dtls13_relay relay;
        unique_ptr<ssl_stream> server_stream;
        unique_ptr<ssl_stream> client_stream;
        thread server_thread;
        bool server_ok{false};
        string server_error;

        ~dtls13_session() { finish(); }

        bool start(const bool capture = false) {
            server_socket.open(ip_family::inet4);
            client_socket.open(ip_family::inet4);
            const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
            if (!bind_address) {
                return false;
            }
            server_socket.bind(*bind_address);
            client_socket.bind(*bind_address);
            const auto server_endpoint = server_socket.local_endpoint();
            const auto client_endpoint = client_socket.local_endpoint();
            if (!server_endpoint || !client_endpoint) {
                return false;
            }
            ssl_context server_context(ssl_method::dtls_server);
            server_context.set_max_version(tls_version::tls_1_3);
            if (!server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                return false;
            }
            if (capture && !relay.start(*client_endpoint, *server_endpoint)) {
                return false;
            }
            const auto relay_server = capture ? relay.server_facing.local_endpoint() : client_endpoint;
            const auto relay_client = capture ? relay.client_facing.local_endpoint() : server_endpoint;
            if (!relay_server || !relay_client) {
                return false;
            }
            server_stream.reset(new ssl_stream());
            server_stream->reset(server_context);
            server_stream->set_fd(server_socket.native_handle());
            server_socket.connect(*relay_server);
            server_thread = thread([this]() {
                try {
                    server_stream->accept();
                    server_ok = true;
                } catch (...) {
                    server_ok = false;
                    server_error = server_stream->last_error();
                }
            });

            ssl_context client_context(ssl_method::dtls_client);
            client_context.set_max_version(tls_version::tls_1_3);
            client_context.set_verify_mode(ssl_verify::none);
            client_stream.reset(new ssl_stream());
            client_stream->reset(client_context);
            client_stream->set_fd(client_socket.native_handle());
            client_socket.connect(*relay_client);
            return true;
        }

        bool handshake() {
            const bool connected = client_stream->connect();
            if (server_thread.joinable()) {
                server_thread.join();
            }
            return connected;
        }

        void finish() {
            if (server_thread.joinable()) {
                server_thread.join();
            }
            if (client_stream) {
                client_stream->close();
            }
            if (server_stream) {
                server_stream->close();
            }
            relay.finish();
        }
    };
} // namespace


TEST(DtlsHandshakeTest, ClientRejectsServerHelloPointFormatsWithoutUncompressed) {
    const dtls_client_result rejected = run_dtls12_client(
            [](udp_socket& server, const ip_address& peer) { send_dtls(server, peer, dtls_server_hello(0, 0, 1)); });
    EXPECT_FALSE(rejected.established);
    EXPECT_NE(rejected.error.find("ec_point_formats"), string::npos) << rejected.error.data();

    const dtls_client_result accepted = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(accepted.established);
    EXPECT_EQ(accepted.error.find("ec_point_formats"), string::npos) << accepted.error.data();
    EXPECT_NE(accepted.error.find("fatal DTLS alert"), string::npos) << accepted.error.data();
}

TEST(DtlsHandshakeTest, ClientIgnoresOutOfOrderHelloRequest) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_request(1, 1));
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("unexpected"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("invalid DTLS handshake"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientIgnoresInOrderHelloRequest) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_request(0, 0));
        send_dtls(server, peer, dtls_server_hello(1, 1, 0));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("unexpected"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("invalid DTLS handshake"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ReassemblerKeepsEmptyHelloRequest) {
    dtls_handshake_reassembler reassembler;
    const byte_vector message = dtls_serialize_handshake(handshake_hello_request, 0, const_byte_view());
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> received = reassembler.next();
    ASSERT_TRUE(received.has_value());
    EXPECT_EQ(received->type, handshake_hello_request);
    EXPECT_TRUE(received->body.empty());

    const byte_vector invalid = dtls_serialize_handshake(handshake_hello_request, 1, byte_vector(1, 0x5A).view());
    EXPECT_EQ(reassembler.feed(invalid.view()), dtls_handshake_reassembler::feed_result::invalid);
}

TEST(DtlsHandshakeTest, ClientAcknowledgesNewSessionTicket) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_session session;
    ASSERT_TRUE(session.start(true));
    const bool connected = session.handshake();
    const string error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    session.finish();

    size_t non_empty_acks = 0;
    bool application_epoch_acked = false;
    for (const byte_vector& datagram: session.relay.captured()) {
        vector<dtls13_record_number> numbers;
        if (!parse_ack_numbers(datagram, numbers)) {
            continue;
        }
        EXPECT_LE(numbers.size(), 64u);
        if (numbers.empty()) {
            continue;
        }
        ++non_empty_acks;
        for (const dtls13_record_number& number: numbers) {
            if (number.epoch == 3) {
                application_epoch_acked = true;
            }
        }
    }
    EXPECT_GE(non_empty_acks, 1u) << "client never sent an ACK with record numbers";
    EXPECT_TRUE(application_epoch_acked) << "client did not acknowledge the NewSessionTicket record";
}

TEST(DtlsHandshakeTest, ClientIgnoresPlaintextAlertAfterHandshake) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_session session;
    ASSERT_TRUE(session.start());
    const bool connected = session.handshake();
    const string error = session.client_stream->last_error();
    ASSERT_TRUE(connected) << error.data();
    ASSERT_TRUE(session.server_ok) << session.server_error.data();

    const auto alert = dtls_fatal_alert(0);
    ASSERT_EQ(session.server_socket.send(
                      memory_view<const char>(reinterpret_cast<const char*>(alert.data()), alert.size())),
              static_cast<ssize_t>(alert.size()));
    const char message[] = "hello";
    ASSERT_EQ(session.server_stream->write(message, 5), 5);
    char buffer[16] = {};
    const ssize_t count = session.client_stream->read(buffer, sizeof(buffer));
    EXPECT_EQ(count, 5) << session.client_stream->last_error().data();
    EXPECT_EQ(memcmp(buffer, message, 5), 0);
    session.finish();
}

TEST(DtlsHandshakeTest, TransientDatagramErrorsAreRetryable) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(is_transient_datagram_error(WSAECONNRESET));
    EXPECT_TRUE(is_transient_datagram_error(WSAECONNREFUSED));
    EXPECT_TRUE(is_transient_datagram_error(WSAEMSGSIZE));
    EXPECT_TRUE(is_transient_datagram_error(WSAENETUNREACH));
    EXPECT_TRUE(is_transient_datagram_error(WSAEHOSTUNREACH));
    EXPECT_FALSE(is_transient_datagram_error(WSAEINVAL));
#else
    EXPECT_TRUE(is_transient_datagram_error(ECONNREFUSED));
    EXPECT_TRUE(is_transient_datagram_error(EMSGSIZE));
    EXPECT_TRUE(is_transient_datagram_error(ENETUNREACH));
    EXPECT_TRUE(is_transient_datagram_error(EHOSTUNREACH));
    EXPECT_FALSE(is_transient_datagram_error(EBADF));
#endif
}
