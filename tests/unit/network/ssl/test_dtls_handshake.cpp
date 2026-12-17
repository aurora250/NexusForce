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
    dtls_client_result run_dtls12_client(const Script& server_script,
                                         const function<void(ssl_context&)>& configure = {}) {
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
        if (configure) {
            configure(context);
        }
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

    struct dtls13_options {
        bool verify_peer{false};
        bool load_trust{true};
        string sni;
        vector<string> alpn;
        bool require_client_certificate{false};
        bool trust_client{true};
        bool client_certificate{false};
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

        bool start(const bool capture = false, const dtls13_options& options = {}) {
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
            if (options.require_client_certificate) {
                if (options.trust_client &&
                    !server_context.load_verify_locations(resource_path("test-server.crt"), path{})) {
                    return false;
                }
                server_context.require_client_certificate();
            }
            if (!options.alpn.empty()) {
                server_context.set_alpn_protos(options.alpn);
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
            if (options.verify_peer) {
                if (options.load_trust &&
                    !client_context.load_verify_locations(resource_path("test-server.crt"), path{})) {
                    return false;
                }
                client_context.set_verify_mode(ssl_verify::peer);
            } else {
                client_context.set_verify_mode(ssl_verify::none);
            }
            if (options.client_certificate &&
                !client_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                return false;
            }
            if (!options.alpn.empty()) {
                client_context.set_alpn_protos(options.alpn);
            }
            client_stream.reset(new ssl_stream());
            client_stream->reset(client_context);
            client_stream->set_fd(client_socket.native_handle());
            if (!options.sni.empty()) {
                client_stream->set_sni_hostname(options.sni);
            }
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
    struct dtls12_config {
        bool server_requires_client{false};
        bool server_trusts_client{true};
        bool client_loads_certificate{false};
        bool client_verify_peer{true};
        bool client_loads_trust{true};
        string client_sni{"localhost"};
        vector<string> alpn;
    };

    struct dtls12_session {
        udp_socket server_socket;
        udp_socket client_socket;
        unique_ptr<ssl_stream> server_stream;
        unique_ptr<ssl_stream> client_stream;
        thread server_thread;
        bool server_ok{false};
        string server_error;
        bool started{false};

        ~dtls12_session() { finish(); }

        bool start(const dtls12_config& options = {}) {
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
            server_socket.connect(*client_endpoint);
            client_socket.connect(*server_endpoint);

            ssl_context server_context(ssl_method::dtls_server);
            if (!server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                return false;
            }
            if (options.server_requires_client) {
                if (options.server_trusts_client &&
                    !server_context.load_verify_locations(resource_path("test-server.crt"), path{})) {
                    return false;
                }
                server_context.require_client_certificate();
            }
            if (!options.alpn.empty()) {
                server_context.set_alpn_protos(options.alpn);
            }

            ssl_context client_context(ssl_method::dtls_client);
            if (options.client_verify_peer) {
                if (options.client_loads_trust &&
                    !client_context.load_verify_locations(resource_path("test-server.crt"), path{})) {
                    return false;
                }
                client_context.set_verify_mode(ssl_verify::peer);
            } else {
                client_context.set_verify_mode(ssl_verify::none);
            }
            if (options.client_loads_certificate &&
                !client_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
                return false;
            }
            if (!options.alpn.empty()) {
                client_context.set_alpn_protos(options.alpn);
            }

            server_stream.reset(new ssl_stream());
            server_stream->reset(server_context);
            server_stream->set_fd(server_socket.native_handle());
            server_thread = thread([this]() {
                try {
                    server_stream->accept();
                    server_ok = true;
                } catch (...) {
                    server_ok = false;
                    server_error = server_stream->last_error();
                }
            });

            client_stream.reset(new ssl_stream());
            client_stream->reset(client_context);
            client_stream->set_fd(client_socket.native_handle());
            if (!options.client_sni.empty()) {
                client_stream->set_sni_hostname(options.client_sni);
            }
            started = true;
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
        }
    };

    struct server_hello_spec {
        uint16_t version{dtls12_version};
        uint16_t cipher{static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256)};
        byte_t compression{0};
        byte_vector extensions;
        bool include_extensions_length{true};
        byte_vector raw_body;
        bool use_raw_body{false};
    };

    byte_vector dtls_point_formats_extension(const byte_vector& value) {
        return make_extension(extension_ec_point_formats, value);
    }

    byte_vector dtls_server_hello_custom(const server_hello_spec& spec, const uint64_t record_sequence = 0,
                                         const uint16_t message_sequence = 0) {
        byte_vector body;
        if (spec.use_raw_body) {
            body = spec.raw_body;
        } else {
            byte_writer writer(body);
            writer.write_be16(spec.version);
            writer.write_bytes(byte_vector(32, 0x51));
            writer.write_u8(0);
            writer.write_be16(spec.cipher);
            writer.write_u8(spec.compression);
            if (spec.include_extensions_length) {
                writer.write_be16(static_cast<uint16_t>(spec.extensions.size()));
                writer.write_bytes(spec.extensions);
            } else {
                writer.write_bytes(spec.extensions);
            }
        }
        return dtls_record_of(tls_content_type::handshake, record_sequence,
                              dtls_serialize_handshake(handshake_server_hello, message_sequence, body.view()));
    }

    byte_vector dtls_hello_verify_request(const uint64_t record_sequence, const uint16_t message_sequence,
                                          const uint16_t version, const byte_vector& cookie) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(version);
        writer.write_u8(static_cast<uint8_t>(cookie.size()));
        writer.write_bytes(cookie);
        return dtls_record_of(tls_content_type::handshake, record_sequence,
                              dtls_serialize_handshake(handshake_hello_verify_request, message_sequence, body.view()));
    }

    template <typename Script>
    dtls_client_result run_dtls13_client(const Script& server_script) {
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
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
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

    byte_vector dtls13_plain_handshake(const uint8_t type, const uint16_t sequence, const byte_vector& body,
                                       const uint16_t epoch = 0, const uint64_t record_sequence = 0) {
        const byte_vector message = dtls_serialize_handshake(type, sequence, body.view());
        return dtls13_seal_plaintext(tls_content_type::handshake, epoch, record_sequence, message.view());
    }

    byte_vector dtls13_server_hello_body(const uint16_t cipher, const byte_vector& extensions,
                                         const_byte_view random = const_byte_view()) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        if (random.empty()) {
            writer.write_bytes(byte_vector(32, 0x51));
        } else {
            writer.write_bytes(random);
        }
        writer.write_u8(0);
        writer.write_be16(cipher);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector dtls13_hrr_body(const uint16_t cipher, const byte_vector& extensions) {
        return dtls13_server_hello_body(cipher, extensions,
                                        const_byte_view(hello_retry_random, sizeof(hello_retry_random)));
    }

    byte_vector dtls13_plain_alert(const uint8_t level, const uint8_t description) {
        const byte_t alert[2] = {level, description};
        return dtls13_seal_plaintext(tls_content_type::alert, 0, 0, const_byte_view(alert, 2));
    }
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

TEST(DtlsHandshakeTest, Dtls12FullHandshakeWithCertificateVerificationAndAlpn) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls12_config options;
    options.alpn = {"h2", "http/1.1"};
    dtls12_session session;
    ASSERT_TRUE(session.start(options));
    const bool connected = session.handshake();
    const string client_error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << client_error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    ASSERT_TRUE(connected);
    ASSERT_TRUE(session.server_ok);

    EXPECT_TRUE(session.client_stream->is_dtls());
    EXPECT_FALSE(session.client_stream->is_dtls13());
    EXPECT_EQ(session.client_stream->version(), "DTLSv1.2");
    EXPECT_EQ(session.client_stream->protocol_version(), tls_version::tls_1_2);
    EXPECT_TRUE(session.client_stream->verify_peer());
    EXPECT_TRUE(session.client_stream->peer_certificate().is_valid());
    EXPECT_FALSE(session.client_stream->cipher_name().empty());
    EXPECT_EQ(session.client_stream->alpn_negotiated(), "h2");
    EXPECT_EQ(session.server_stream->alpn_negotiated(), "h2");
    EXPECT_TRUE(session.server_stream->verify_peer());
    EXPECT_EQ(session.server_stream->version(), "DTLSv1.2");

    const char request[] = "ping";
    EXPECT_EQ(session.client_stream->write(request, 4), 4);
    char buffer[16] = {};
    EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 4);
    EXPECT_EQ(memcmp(buffer, request, 4), 0);
    const char response[] = "pong";
    EXPECT_EQ(session.server_stream->write(response, 4), 4);
    EXPECT_EQ(session.client_stream->pending(), 0);
    EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 4);
    EXPECT_EQ(memcmp(buffer, response, 4), 0);

    session.server_stream->shutdown();
    EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 0);
    EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 0);
    session.client_stream->shutdown();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls12MutualAuthenticationSucceeds) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls12_config options;
    options.server_requires_client = true;
    options.client_loads_certificate = true;
    options.client_verify_peer = true;
    dtls12_session session;
    ASSERT_TRUE(session.start(options));
    const bool connected = session.handshake();
    const string client_error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << client_error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (connected && session.server_ok) {
        EXPECT_TRUE(session.server_stream->peer_certificate().is_valid());
        EXPECT_TRUE(session.client_stream->peer_certificate().is_valid());
        const char message[] = "mutual";
        EXPECT_EQ(session.server_stream->write(message, 6), 6);
        char buffer[16] = {};
        EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 6);
        EXPECT_EQ(memcmp(buffer, message, 6), 0);
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls12MutualAuthRejectsMissingAndUntrustedClientCertificate) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    {
        dtls12_config options;
        options.server_requires_client = true;
        options.client_loads_certificate = false;
        options.client_verify_peer = false;
        dtls12_session session;
        ASSERT_TRUE(session.start(options));
        const bool connected = session.handshake();
        EXPECT_FALSE(connected);
        EXPECT_FALSE(session.server_ok);
        EXPECT_NE(session.server_error.find("certificate"), string::npos) << session.server_error.data();
        session.finish();
    }
    {
        dtls12_config options;
        options.server_requires_client = true;
        options.server_trusts_client = false;
        options.client_loads_certificate = true;
        options.client_verify_peer = false;
        dtls12_session session;
        ASSERT_TRUE(session.start(options));
        const bool connected = session.handshake();
        EXPECT_FALSE(connected);
        EXPECT_FALSE(session.server_ok);
        EXPECT_NE(session.server_error.find("verification"), string::npos) << session.server_error.data();
        session.finish();
    }
}

TEST(DtlsHandshakeTest, Dtls12ClientRejectsWrongServerIdentity) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls12_config options;
    options.client_verify_peer = true;
    options.client_loads_trust = true;
    options.client_sni = "wrong.example";
    dtls12_session session;
    ASSERT_TRUE(session.start(options));
    const bool connected = session.handshake();
    const string error = session.client_stream->last_error();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("verification"), string::npos) << error.data();
    session.finish();
}

TEST(DtlsHandshakeTest, ClientRejectsMalformedServerHelloVariants) {
    const byte_vector uncompressed = dtls_point_formats_extension(byte_vector{1, 0});
    struct variant {
        const char* expected;
        server_hello_spec spec;
    };
    server_hello_spec valid;
    valid.extensions = uncompressed;

    server_hello_spec malformed_body;
    malformed_body.use_raw_body = true;
    malformed_body.raw_body = byte_vector{0xFE, 0xFD, 0x01};

    server_hello_spec bad_version;
    bad_version.version = dtls13_version;
    bad_version.extensions = uncompressed;

    server_hello_spec bad_compression;
    bad_compression.compression = 1;
    bad_compression.extensions = uncompressed;

    server_hello_spec bad_cipher;
    bad_cipher.cipher = 0x1301;
    bad_cipher.extensions = uncompressed;

    server_hello_spec extension_overrun;
    extension_overrun.extensions = byte_vector{0x00, 0x0B, 0x00, 0x04};

    server_hello_spec extension_trailing;
    extension_trailing.extensions = uncompressed;
    extension_trailing.extensions.push_back(0xAB);

    server_hello_spec bad_alpn_short;
    bad_alpn_short.extensions = make_extension(extension_alpn, byte_vector{0x00, 0x01});
    bad_alpn_short.extensions.insert(bad_alpn_short.extensions.end(), uncompressed.begin(), uncompressed.end());

    server_hello_spec bad_alpn_length;
    bad_alpn_length.extensions = make_extension(extension_alpn, byte_vector{0x00, 0x02, 5, 'h'});
    bad_alpn_length.extensions.insert(bad_alpn_length.extensions.end(), uncompressed.begin(), uncompressed.end());

    server_hello_spec unoffered_alpn;
    unoffered_alpn.extensions = make_extension(extension_alpn, byte_vector{0x00, 0x03, 2, 'h', '2'});
    unoffered_alpn.extensions.insert(unoffered_alpn.extensions.end(), uncompressed.begin(), uncompressed.end());

    server_hello_spec supported_versions;
    supported_versions.extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
    supported_versions.extensions.insert(supported_versions.extensions.end(), uncompressed.begin(), uncompressed.end());

    server_hello_spec unknown_extension;
    unknown_extension.extensions = make_extension(0x1234, byte_vector());
    unknown_extension.extensions.insert(unknown_extension.extensions.end(), uncompressed.begin(), uncompressed.end());

    server_hello_spec empty_point_formats;
    empty_point_formats.extensions = dtls_point_formats_extension(byte_vector{0, 0});

    const variant variants[] = {{"malformed DTLS ServerHello", malformed_body},
                                {"unsupported DTLS version", bad_version},
                                {"non-null compression", bad_compression},
                                {"unsupported DTLS cipher suite", bad_cipher},
                                {"malformed DTLS ServerHello extensions", extension_overrun},
                                {"malformed DTLS ServerHello extensions", extension_trailing},
                                {"malformed ALPN extension", bad_alpn_short},
                                {"malformed ALPN extension", bad_alpn_length},
                                {"ALPN protocol we did not offer", unoffered_alpn},
                                {"DTLS 1.3 is not supported", supported_versions},
                                {"unsupported extension", unknown_extension},
                                {"ec_point_formats", empty_point_formats}};
    for (const variant& item: variants) {
        SCOPED_TRACE(item.expected);
        const dtls_client_result result = run_dtls12_client([&item](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls_server_hello_custom(item.spec));
            send_dtls(server, peer, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(item.expected), string::npos) << result.error.data();
        EXPECT_EQ(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    }

    const dtls_client_result accepted = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        server_hello_spec spec;
        spec.extensions = make_extension(extension_extended_master_secret, byte_vector());
        const byte_vector ticket = make_extension(extension_session_ticket, byte_vector());
        spec.extensions.insert(spec.extensions.end(), ticket.begin(), ticket.end());
        const byte_vector renegotiation = make_extension(extension_renegotiation_info, byte_vector(1, 0));
        spec.extensions.insert(spec.extensions.end(), renegotiation.begin(), renegotiation.end());
        const byte_vector points = dtls_point_formats_extension(byte_vector{1, 0});
        spec.extensions.insert(spec.extensions.end(), points.begin(), points.end());
        send_dtls(server, peer, dtls_server_hello_custom(spec));
        send_dtls(server, peer, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(accepted.established);
    EXPECT_NE(accepted.error.find("fatal DTLS alert"), string::npos) << accepted.error.data();
}

TEST(DtlsHandshakeTest, ClientRejectsCipherNotOfferedByConfiguration) {
    const byte_vector uncompressed = dtls_point_formats_extension(byte_vector{1, 0});
    const dtls_client_result result = run_dtls12_client(
            [&uncompressed](udp_socket& server, const ip_address& peer) {
                server_hello_spec spec;
                spec.extensions = uncompressed;
                send_dtls(server, peer, dtls_server_hello_custom(spec));
                send_dtls(server, peer, dtls_fatal_alert(1));
            },
            [](ssl_context& context) { context.set_cipher_list("ECDHE-RSA-AES256-GCM-SHA384"); });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("did not offer"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientRejectsUnexpectedFirstHandshakeMessage) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        byte_vector body;
        body.push_back(0x00);
        body.push_back(0x00);
        body.push_back(0x00);
        const byte_vector message = dtls_serialize_handshake(handshake_certificate, 0, body.view());
        send_dtls(server, peer, dtls_record_of(tls_content_type::handshake, 0, message));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("expected ServerHello"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientProcessesHelloVerifyRequestAndRetriesWithCookie) {
    atomic<bool> saw_cookie{false};
    const byte_vector cookie{0xAA, 0xBB, 0xCC, 0xDD};
    const byte_vector uncompressed = dtls_point_formats_extension(byte_vector{1, 0});
    const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, dtls12_version, cookie));
        byte_vector buffer(65535);
        const auto second =
                server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        if (second.first > 0) {
            const byte_vector retry(buffer.begin(), buffer.begin() + second.first);
            for (size_t index = 0; index + cookie.size() <= retry.size(); ++index) {
                bool matches = true;
                for (size_t inner = 0; inner < cookie.size(); ++inner) {
                    if (retry[index + inner] != cookie[inner]) {
                        matches = false;
                        break;
                    }
                }
                if (matches) {
                    saw_cookie = true;
                    break;
                }
            }
            server_hello_spec spec;
            spec.extensions = uncompressed;
            send_dtls(server, second.second, dtls_server_hello_custom(spec, 1, 1));
            send_dtls(server, second.second, dtls_fatal_alert(2));
        }
    });
    EXPECT_FALSE(result.established);
    EXPECT_TRUE(saw_cookie.load());
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientRejectsMalformedAndRepeatedHelloVerifyRequest) {
    const dtls_client_result malformed_short = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        byte_vector body{0xFE};
        send_dtls(server, peer,
                  dtls_record_of(tls_content_type::handshake, 0,
                                 dtls_serialize_handshake(handshake_hello_verify_request, 0,
                                                          const_byte_view(body.data(), body.size()))));
    });
    EXPECT_FALSE(malformed_short.established);
    EXPECT_NE(malformed_short.error.find("malformed HelloVerifyRequest"), string::npos) << malformed_short.error.data();

    const dtls_client_result empty_cookie = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, dtls12_version, byte_vector()));
    });
    EXPECT_FALSE(empty_cookie.established);
    EXPECT_NE(empty_cookie.error.find("malformed HelloVerifyRequest"), string::npos) << empty_cookie.error.data();

    const dtls_client_result bad_version = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, 0x0303, byte_vector{1}));
    });
    EXPECT_FALSE(bad_version.established);
    EXPECT_NE(bad_version.error.find("malformed HelloVerifyRequest"), string::npos) << bad_version.error.data();

    const dtls_client_result repeated = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        const byte_vector cookie{0x01, 0x02, 0x03, 0x04};
        for (uint16_t sequence = 0; sequence < 5; ++sequence) {
            send_dtls(server, peer, dtls_hello_verify_request(sequence, sequence, dtls12_version, cookie));
        }
        byte_vector buffer(65535);
        try {
            server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        } catch (...) {
        }
    });
    EXPECT_FALSE(repeated.established);
    EXPECT_NE(repeated.error.find("cookie verification failed"), string::npos) << repeated.error.data();
}

TEST(DtlsHandshakeTest, Dtls13HandshakeWithAlpnSniAndCertificateVerification) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_options options;
    options.verify_peer = true;
    options.load_trust = true;
    options.sni = "localhost";
    options.alpn = {"h2", "http/1.1"};
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    const string client_error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << client_error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (!connected || !session.server_ok) {
        session.finish();
        return;
    }
    EXPECT_TRUE(session.client_stream->is_dtls());
    EXPECT_TRUE(session.client_stream->is_dtls13());
    EXPECT_EQ(session.client_stream->version(), "DTLSv1.3");
    EXPECT_EQ(session.client_stream->protocol_version(), tls_version::tls_1_3);
    EXPECT_TRUE(session.client_stream->verify_peer());
    EXPECT_TRUE(session.client_stream->peer_certificate().is_valid());
    EXPECT_FALSE(session.client_stream->cipher_name().empty());
    EXPECT_EQ(session.client_stream->alpn_negotiated(), "h2");
    EXPECT_EQ(session.server_stream->alpn_negotiated(), "h2");
    EXPECT_FALSE(session.client_stream->write_early_data("x", 1));
    EXPECT_FALSE(session.server_stream->write_early_data("x", 1));
    EXPECT_FALSE(session.client_stream->early_data_accepted());

    const char request[] = "ping13";
    EXPECT_EQ(session.client_stream->write(request, 6), 6);
    char buffer[16] = {};
    EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 6);
    EXPECT_EQ(memcmp(buffer, request, 6), 0);
    const char response[] = "pong13";
    EXPECT_EQ(session.server_stream->write(response, 6), 6);
    EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 6);
    EXPECT_EQ(memcmp(buffer, response, 6), 0);

    session.client_stream->shutdown();
    EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 0);
    EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 0);
    session.server_stream->shutdown();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13MutualAuthenticationSucceeds) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_options options;
    options.verify_peer = true;
    options.load_trust = true;
    options.sni = "localhost";
    options.require_client_certificate = true;
    options.trust_client = true;
    options.client_certificate = true;
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    const string client_error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << client_error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (connected && session.server_ok) {
        EXPECT_TRUE(session.server_stream->peer_certificate().is_valid());
        EXPECT_TRUE(session.client_stream->peer_certificate().is_valid());
        const char message[] = "mutual13";
        EXPECT_EQ(session.server_stream->write(message, 8), 8);
        char buffer[16] = {};
        EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), 8);
        EXPECT_EQ(memcmp(buffer, message, 8), 0);
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13RejectsMissingClientCertificateAndWrongServerIdentity) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    {
        dtls13_options options;
        options.verify_peer = false;
        options.require_client_certificate = true;
        options.client_certificate = false;
        dtls13_session session;
        ASSERT_TRUE(session.start(false, options));
        const bool connected = session.handshake();
        static_cast<void>(connected);
        EXPECT_FALSE(session.server_ok);
        EXPECT_NE(session.server_error.find("certificate"), string::npos) << session.server_error.data();
        session.finish();
    }
    {
        dtls13_options options;
        options.verify_peer = true;
        options.load_trust = true;
        options.sni = "wrong.example";
        dtls13_session session;
        ASSERT_TRUE(session.start(false, options));
        const bool connected = session.handshake();
        const string error = session.client_stream->last_error();
        EXPECT_FALSE(connected);
        EXPECT_NE(error.find("verification"), string::npos) << error.data();
        EXPECT_FALSE(session.server_ok);
        session.finish();
    }
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsMalformedHandshakeRecords) {
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector payload(5, 0);
            send_dtls(server, peer, dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, payload.view()));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed DTLS 1.3 handshake record"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body(5, 0x11);
            byte_vector message = dtls_serialize_handshake(handshake_certificate, 0, body.view());
            message.resize(message.size() - 2);
            send_dtls(server, peer, dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, message.view()));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("truncated DTLS 1.3 fragment"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body(1, 0x22);
            const byte_vector message = dtls_serialize_handshake(30, 0, body.view());
            send_dtls(server, peer, dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, message.view()));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("invalid DTLS 1.3 handshake fragment"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body{0, 0, 0};
            send_dtls(server, peer, dtls13_plain_handshake(handshake_certificate, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("expected DTLS 1.3 ServerHello"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body{0xFE, 0xFD, 0x00};
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed ServerHello"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body = dtls13_server_hello_body(0x1303, byte_vector());
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unsupported DTLS 1.3 cipher suite"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector body = dtls13_server_hello_body(0x1301, byte_vector());
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("did not select DTLS 1.3"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
            const byte_vector body = dtls13_server_hello_body(0x1301, extensions);
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unsupported server key share"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
            const byte_vector body = dtls13_hrr_body(0x1301, extensions);
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("missing a cookie"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
            const byte_vector cookie = make_extension(extension_cookie, byte_vector{0, 0, 0});
            extensions.insert(extensions.end(), cookie.begin(), cookie.end());
            const byte_vector body = dtls13_hrr_body(0x1301, extensions);
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed HelloRetryRequest cookie"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            const byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
            const byte_vector body = dtls13_hrr_body(0x1303, extensions);
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unsupported DTLS 1.3 cipher suite"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
            byte_vector body;
            byte_writer writer(body);
            writer.write_be16(dtls13_legacy_version);
            writer.write_bytes(hello_retry_random);
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed HelloRetryRequest"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client(
                [](udp_socket& server, const ip_address& peer) { send_dtls(server, peer, dtls13_plain_alert(2, 40)); });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, Dtls13ClientSkipsUnknownAndUnprotectedRecords) {
    const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, byte_vector{26, 0});
        const byte_vector message = dtls_serialize_handshake(handshake_certificate, 0, byte_vector{0, 0, 0}.view());
        send_dtls(server, peer, dtls13_seal_plaintext(tls_content_type::handshake, 1, 0, message.view()));
        send_dtls(server, peer, byte_vector{0x20, 0x01, 0x02});
        send_dtls(server, peer, byte_vector{0x24, 0x01, 0x00, 0x02, 0xAA, 0xBB});
        send_dtls(server, peer, byte_vector{0x24, 0x01, 0x00});
        send_dtls(server, peer, dtls13_plain_alert(2, 40));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsMalformedClientRecords) {
    const auto run_server = [](const byte_vector& datagram) -> string {
        udp_socket server;
        server.open(ip_family::inet4);
        const auto bind = ip_address::parse("127.0.0.1", ports(0));
        if (!bind) {
            return {};
        }
        server.bind(*bind);
        const auto endpoint = server.local_endpoint();
        if (!endpoint) {
            return {};
        }
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        if (!context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return {};
        }
        ssl_stream stream(context);
        stream.set_fd(server.native_handle());
        udp_socket client;
        client.open(ip_family::inet4);
        const auto client_bind = ip_address::parse("127.0.0.1", ports(0));
        if (!client_bind) {
            return {};
        }
        client.bind(*client_bind);
        const auto client_endpoint = client.local_endpoint();
        if (!client_endpoint) {
            return {};
        }
        server.connect(*client_endpoint);
        string error;
        thread worker([&]() {
            try {
                stream.accept();
            } catch (...) {
                error = stream.last_error();
            }
        });
        client.connect(*endpoint);
        ::send(client.native_handle(), reinterpret_cast<const char*>(datagram.data()),
               static_cast<int>(datagram.size()), 0);
        worker.join();
        stream.close();
        return error;
    };
    {
        const byte_vector payload(5, 0);
        const byte_vector datagram = dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, payload.view());
        const string error = run_server(datagram);
        EXPECT_NE(error.find("malformed DTLS 1.3 handshake record"), string::npos) << error.data();
    }
    {
        const byte_vector body{0, 0, 3};
        const byte_vector datagram = dtls13_plain_handshake(handshake_certificate, 0, body);
        const string error = run_server(datagram);
        EXPECT_NE(error.find("expected ClientHello"), string::npos) << error.data();
    }
    {
        const byte_vector body{0xFE, 0xFD, 0x00};
        const byte_vector datagram = dtls13_plain_handshake(handshake_client_hello, 0, body);
        const string error = run_server(datagram);
        EXPECT_NE(error.find("malformed ClientHello"), string::npos) << error.data();
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(byte_vector(32, 0x11));
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_be16(2);
        writer.write_be16(0x1301);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(0);
        const byte_vector datagram = dtls13_plain_handshake(handshake_client_hello, 0, body);
        const string error = run_server(datagram);
        EXPECT_NE(error.find("unsupported DTLS version"), string::npos) << error.data();
    }
}
