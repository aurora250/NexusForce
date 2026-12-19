#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/dtls_io.hpp"
#include "../../../../src/network/ssl/dtls_record.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include <NeForce/core/crypto/curve25519.hpp>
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
        vector<byte_vector> server_to_client;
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
                    {
                        lock<mutex> guard(capture_mutex);
                        if (capture) {
                            client_to_server.push_back(datagram);
                        } else {
                            server_to_client.push_back(datagram);
                        }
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

        vector<byte_vector> captured_reverse() {
            lock<mutex> guard(capture_mutex);
            return server_to_client;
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
        string server_ciphers;
        string client_ciphers;
        shared_ptr<tls_session> client_session;
        bool client_write_early_data{false};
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
        bool client_early_data_sent{false};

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
            if (!options.server_ciphers.empty()) {
                server_context.set_ciphersuites(options.server_ciphers);
            }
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
            if (!options.client_ciphers.empty()) {
                client_context.set_ciphersuites(options.client_ciphers);
            }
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
            if (options.client_session) {
                client_stream->set_session(options.client_session);
            }
            if (options.client_write_early_data) {
                client_early_data_sent = client_stream->write_early_data("early", 5);
            }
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

    template <typename Script>
    dtls_client_result run_dtls13_client_with(const function<void(ssl_context&)>& configure,
                                              const function<void(ssl_stream&)>& prepare, const Script& server_script) {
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
                const byte_vector first(buffer.begin(), buffer.begin() + peer.first);
                server_script(server, peer.second, first);
            } catch (...) {
            }
        });
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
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
        if (prepare) {
            prepare(stream);
        }
        result.established = stream.connect();
        result.error = stream.last_error();
        worker.join();
        stream.close();
        return result;
    }

    struct dtls13_client_hello_info {
        byte_vector random;
        byte_vector cookie;
        byte_vector suites;
        byte_vector extensions;
        byte_vector body;
    };

    dtls13_record_layer dtls13_test_layer(const uint64_t epoch, const tls_cipher_suite suite,
                                          const byte_vector& secret) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t key_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
        const byte_vector key = tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), key_length);
        const byte_vector iv = tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), 12);
        dtls13_record_layer layer;
        layer.init(epoch, suite, secret.view(), key.view(), iv.view());
        return layer;
    }

    bool extract_dtls13_client_hello(const byte_vector& datagram, dtls13_client_hello_info& info) {
        if (datagram.empty() || datagram[0] != static_cast<byte_t>(tls_content_type::handshake)) {
            return false;
        }
        size_t consumed = 0;
        tls_content_type type;
        uint16_t epoch = 0;
        uint64_t sequence = 0;
        byte_vector payload;
        if (!dtls13_open_plaintext(datagram.view(), consumed, type, epoch, sequence, payload)) {
            return false;
        }
        if (type != tls_content_type::handshake || epoch != 0 || payload.size() < 12) {
            return false;
        }
        if (payload[0] != handshake_client_hello) {
            return false;
        }
        const uint32_t length =
                (static_cast<uint32_t>(payload[9]) << 16) | (static_cast<uint32_t>(payload[10]) << 8) | payload[11];
        if (payload.size() < 12 + length) {
            return false;
        }
        byte_reader reader(const_byte_view(payload.data() + 12, length));
        const optional<uint16_t> version = reader.read_be16();
        const optional<const_byte_view> random = reader.read_bytes(32);
        const optional<uint8_t> session_length = reader.read_u8();
        if (!version || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session = reader.read_bytes(*session_length);
        const optional<uint8_t> cookie_length = reader.read_u8();
        if (!session || !cookie_length) {
            return false;
        }
        const optional<const_byte_view> cookie = reader.read_bytes(*cookie_length);
        const optional<uint16_t> suites_length = reader.read_be16();
        if (!cookie || !suites_length) {
            return false;
        }
        const optional<const_byte_view> suites = reader.read_bytes(*suites_length);
        const optional<uint8_t> compression_length = reader.read_u8();
        if (!suites || !compression_length) {
            return false;
        }
        const optional<const_byte_view> compression = reader.read_bytes(*compression_length);
        const optional<uint16_t> extensions_length = reader.read_be16();
        if (!compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = reader.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        info.random.assign(random->begin(), random->end());
        info.cookie.assign(cookie->begin(), cookie->end());
        info.suites.assign(suites->begin(), suites->end());
        info.extensions.assign(extensions->begin(), extensions->end());
        info.body.assign(payload.data() + 12, payload.data() + 12 + length);
        return true;
    }

    bool extract_dtls13_hrr_cookie(const byte_vector& datagram, byte_vector& cookie) {
        if (datagram.empty() || datagram[0] != static_cast<byte_t>(tls_content_type::handshake)) {
            return false;
        }
        size_t consumed = 0;
        tls_content_type type{};
        uint16_t epoch = 0;
        uint64_t sequence = 0;
        byte_vector payload;
        if (!dtls13_open_plaintext(datagram.view(), consumed, type, epoch, sequence, payload)) {
            return false;
        }
        if (type != tls_content_type::handshake || epoch != 0 || payload.size() < 12) {
            return false;
        }
        if (payload[0] != handshake_server_hello) {
            return false;
        }
        const uint32_t length =
                (static_cast<uint32_t>(payload[9]) << 16) | (static_cast<uint32_t>(payload[10]) << 8) | payload[11];
        if (payload.size() < 12 + length) {
            return false;
        }
        byte_reader reader(const_byte_view(payload.data() + 12, length));
        const optional<uint16_t> legacy = reader.read_be16();
        const optional<const_byte_view> random = reader.read_bytes(32);
        const optional<uint8_t> session_length = reader.read_u8();
        if (!legacy || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session = reader.read_bytes(*session_length);
        const optional<uint16_t> cipher = reader.read_be16();
        const optional<uint8_t> compression = reader.read_u8();
        const optional<uint16_t> extensions_length = reader.read_be16();
        if (!session || !cipher || !compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = reader.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        const_byte_view cookie_value{};
        if (!find_extension(*extensions, extension_cookie, cookie_value) || cookie_value.size() < 3) {
            return false;
        }
        const auto cookie_length = static_cast<uint16_t>((cookie_value[0] << 8) | cookie_value[1]);
        if (cookie_value.size() < 2 + cookie_length || cookie_length == 0) {
            return false;
        }
        cookie.assign(cookie_value.data() + 2, cookie_value.data() + 2 + cookie_length);
        return true;
    }

    byte_vector dtls13_test_extensions(const bool include_cookie, const byte_vector& cookie,
                                       const bool include_early_data) {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC}));
        writer.write_bytes(make_extension(extension_supported_groups, byte_vector{0x00, 0x02, 0x00, 0x1D}));
        writer.write_bytes(
                make_extension(extension_signature_algorithms, byte_vector{0x00, 0x04, 0x08, 0x04, 0x04, 0x03}));
        {
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(0x001D);
            share_writer.write_be16(32);
            share_writer.write_bytes(byte_vector(32, 0x42));
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(share.size()));
            data_writer.write_bytes(share);
            writer.write_bytes(make_extension(extension_key_share, data));
        }
        if (include_cookie) {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(cookie.size()));
            data_writer.write_bytes(cookie);
            writer.write_bytes(make_extension(extension_cookie, data));
        }
        if (include_early_data) {
            writer.write_bytes(make_extension(extension_early_data, byte_vector()));
        }
        return extensions;
    }

    byte_vector dtls13_test_client_hello_body(const byte_vector& random, const byte_vector& cookie,
                                              const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(random);
        writer.write_u8(0);
        writer.write_u8(static_cast<uint8_t>(cookie.size()));
        writer.write_bytes(cookie);
        writer.write_be16(4);
        writer.write_be16(0x1301);
        writer.write_be16(0x1302);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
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

TEST(DtlsHandshakeTest, Dtls13ClientHonorsConfiguredCipherSuites) {
    vector<uint16_t> offered;
    dtls13_client_hello_info info;
    const dtls_client_result result = run_dtls13_client_with(
            [](ssl_context& context) {
                context.set_ciphersuites("TLS_AES_256_GCM_SHA384:ECDHE-RSA-AES128-GCM-SHA256");
            },
            function<void(ssl_stream&)>(),
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                if (extract_dtls13_client_hello(first, info)) {
                    for (size_t index = 0; index + 1 < info.suites.size(); index += 2) {
                        offered.push_back(static_cast<uint16_t>((info.suites[index] << 8) | info.suites[index + 1]));
                    }
                }
                send_dtls(server, peer, dtls13_plain_alert(2, 40));
            });
    EXPECT_FALSE(result.established);
    ASSERT_EQ(offered.size(), 1u);
    EXPECT_EQ(offered[0], static_cast<uint16_t>(tls_cipher_suite::tls_aes_256_gcm_sha384));
}

TEST(DtlsHandshakeTest, Dtls13ClientDefaultsToBothAesSuites) {
    vector<uint16_t> offered;
    dtls13_client_hello_info info;
    const dtls_client_result result = run_dtls13_client_with(
            function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                if (extract_dtls13_client_hello(first, info)) {
                    for (size_t index = 0; index + 1 < info.suites.size(); index += 2) {
                        offered.push_back(static_cast<uint16_t>((info.suites[index] << 8) | info.suites[index + 1]));
                    }
                }
                send_dtls(server, peer, dtls13_plain_alert(2, 40));
            });
    EXPECT_FALSE(result.established);
    ASSERT_EQ(offered.size(), 2u);
    EXPECT_EQ(offered[0], static_cast<uint16_t>(tls_cipher_suite::tls_aes_128_gcm_sha256));
    EXPECT_EQ(offered[1], static_cast<uint16_t>(tls_cipher_suite::tls_aes_256_gcm_sha384));
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsConfigWithoutSupportedSuite) {
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    context.set_cipher_list("ECDHE-RSA-AES128-GCM-SHA256");
    udp_socket socket;
    socket.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    socket.bind(*bind_address);
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("no supported DTLS 1.3 cipher suite configured"), string::npos)
            << stream.last_error().data();
}

TEST(DtlsHandshakeTest, Dtls13ServerSelectsConfiguredCipherSuites) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    {
        dtls13_options options;
        options.server_ciphers = "TLS_AES_128_GCM_SHA256";
        options.client_ciphers = "TLS_AES_256_GCM_SHA384";
        dtls13_session session;
        ASSERT_TRUE(session.start(false, options));
        const bool connected = session.handshake();
        EXPECT_FALSE(connected);
        EXPECT_FALSE(session.server_ok);
        EXPECT_NE(session.server_error.find("no common DTLS 1.3 cipher suite"), string::npos)
                << session.server_error.data();
        session.finish();
    }
    {
        dtls13_options options;
        options.client_ciphers = "TLS_AES_256_GCM_SHA384";
        dtls13_session session;
        ASSERT_TRUE(session.start(false, options));
        const bool connected = session.handshake();
        const string error = session.client_stream->last_error();
        EXPECT_TRUE(connected) << error.data();
        EXPECT_TRUE(session.server_ok) << session.server_error.data();
        if (connected && session.server_ok) {
            EXPECT_EQ(session.client_stream->cipher_name(), string("TLS_AES_256_GCM_SHA384"));
            EXPECT_EQ(session.server_stream->cipher_name(), string("TLS_AES_256_GCM_SHA384"));
        }
        session.finish();
    }
    {
        dtls13_options options;
        options.server_ciphers = "TLS_AES_128_GCM_SHA256";
        dtls13_session session;
        ASSERT_TRUE(session.start(false, options));
        const bool connected = session.handshake();
        const string error = session.client_stream->last_error();
        EXPECT_TRUE(connected) << error.data();
        EXPECT_TRUE(session.server_ok) << session.server_error.data();
        if (connected && session.server_ok) {
            EXPECT_EQ(session.client_stream->cipher_name(), string("TLS_AES_128_GCM_SHA256"));
            EXPECT_EQ(session.server_stream->cipher_name(), string("TLS_AES_128_GCM_SHA256"));
        }
        session.finish();
    }
}

TEST(DtlsHandshakeTest, Dtls13ClientHelloAfterHelloRetryRequestOmitsEarlyData) {
    const byte_vector psk_secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                psk_secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    const shared_ptr<tls_session> session = make_shared<tls_session>(*created);
    dtls13_client_hello_info first_info;
    dtls13_client_hello_info second_info;
    bool first_parsed = false;
    bool second_parsed = false;
    bool early_offered = false;
    const dtls_client_result result = run_dtls13_client_with(
            function<void(ssl_context&)>(),
            [&](ssl_stream& stream) {
                stream.set_session(session);
                early_offered = stream.write_early_data("early", 5);
            },
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                first_parsed = extract_dtls13_client_hello(first, first_info);
                byte_vector hrr_extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
                {
                    byte_vector cookie_data;
                    byte_writer cookie_writer(cookie_data);
                    cookie_writer.write_be16(4);
                    cookie_writer.write_bytes(byte_vector{0x11, 0x22, 0x33, 0x44});
                    const byte_vector cookie_extension = make_extension(extension_cookie, cookie_data);
                    hrr_extensions.insert(hrr_extensions.end(), cookie_extension.begin(), cookie_extension.end());
                }
                send_dtls(server, peer,
                          dtls13_plain_handshake(handshake_server_hello, 0, dtls13_hrr_body(0x1301, hrr_extensions)));
                server.set_receive_timeout(milliseconds(500));
                byte_vector buffer(65535);
                for (size_t attempt = 0; attempt < 10 && !second_parsed; ++attempt) {
                    const auto incoming = server.receive_from(
                            memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                    if (incoming.first <= 0) {
                        break;
                    }
                    const byte_vector datagram(buffer.begin(), buffer.begin() + incoming.first);
                    dtls13_client_hello_info info;
                    if (extract_dtls13_client_hello(datagram, info)) {
                        second_info = info;
                        second_parsed = true;
                    }
                }
                send_dtls(server, peer, dtls13_plain_alert(2, 40));
            });
    EXPECT_TRUE(early_offered);
    EXPECT_TRUE(first_parsed);
    EXPECT_TRUE(second_parsed);
    const_byte_view first_early{};
    const_byte_view second_early{};
    EXPECT_TRUE(find_extension(first_info.extensions.view(), extension_early_data, first_early));
    EXPECT_FALSE(find_extension(second_info.extensions.view(), extension_early_data, second_early));
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13EarlyDataFallsBackWhenPskIsUnknown) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector psk_secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                psk_secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    dtls13_options options;
    options.client_session = make_shared<tls_session>(*created);
    options.client_write_early_data = true;
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    const string error = session.client_stream->last_error();
    EXPECT_TRUE(session.client_early_data_sent);
    EXPECT_TRUE(connected) << error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    EXPECT_FALSE(session.client_stream->early_data_accepted());
    EXPECT_FALSE(session.server_stream->early_data_accepted());
    EXPECT_FALSE(session.client_stream->session_reused());
    if (connected && session.server_ok) {
        const char request[] = "fallback";
        EXPECT_EQ(session.client_stream->write(request, 8), 8);
        char buffer[16] = {};
        EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 8);
        EXPECT_EQ(memcmp(buffer, request, 8), 0);
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13SessionSuiteMustBeConfiguredForResumption) {
    const byte_vector psk_secret(48, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384, const_byte_view(),
                                psk_secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    udp_socket socket;
    socket.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    socket.bind(*bind_address);
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    stream.set_session(make_shared<tls_session>(*created));
    EXPECT_FALSE(stream.write_early_data("early", 5));
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsEarlyDataAfterHelloRetryRequest) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    udp_socket server_socket;
    udp_socket client_socket;
    server_socket.open(ip_family::inet4);
    client_socket.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    server_socket.bind(*bind_address);
    client_socket.bind(*bind_address);
    const auto server_endpoint = server_socket.local_endpoint();
    const auto client_endpoint = client_socket.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    ASSERT_TRUE(client_endpoint.has_value());
    server_socket.connect(*client_endpoint);
    client_socket.connect(*server_endpoint);
    client_socket.set_receive_timeout(milliseconds(2000));
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ssl_stream server_stream(server_context);
    server_stream.set_fd(server_socket.native_handle());
    string server_error;
    thread worker([&]() {
        try {
            server_stream.accept();
        } catch (...) {
            server_error = server_stream.last_error();
        }
    });
    const byte_vector random(32, 0x11);
    const byte_vector first_extensions = dtls13_test_extensions(false, byte_vector(), false);
    const byte_vector first_body = dtls13_test_client_hello_body(random, byte_vector(), first_extensions);
    const byte_vector first_datagram = dtls13_plain_handshake(handshake_client_hello, 0, first_body);
    ASSERT_EQ(client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(first_datagram.data()),
                                                         first_datagram.size())),
              static_cast<ssize_t>(first_datagram.size()));
    byte_vector buffer(65535);
    const ssize_t received =
            client_socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
    ASSERT_GT(received, 0);
    const byte_vector hrr(buffer.begin(), buffer.begin() + received);
    byte_vector cookie;
    ASSERT_TRUE(extract_dtls13_hrr_cookie(hrr, cookie));
    ASSERT_FALSE(cookie.empty());
    const byte_vector second_extensions = dtls13_test_extensions(true, cookie, true);
    const byte_vector second_body = dtls13_test_client_hello_body(random, cookie, second_extensions);
    const byte_vector second_datagram = dtls13_plain_handshake(handshake_client_hello, 1, second_body);
    ASSERT_EQ(client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(second_datagram.data()),
                                                         second_datagram.size())),
              static_cast<ssize_t>(second_datagram.size()));
    worker.join();
    EXPECT_NE(server_error.find("early_data is not allowed after HelloRetryRequest"), string::npos)
            << server_error.data();
    bool saw_illegal_parameter = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const ssize_t alert_size =
                client_socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        if (alert_size <= 0) {
            break;
        }
        size_t consumed = 0;
        tls_content_type type{};
        uint16_t epoch = 0;
        uint64_t sequence = 0;
        byte_vector payload;
        if (!dtls13_open_plaintext(const_byte_view(buffer.data(), static_cast<size_t>(alert_size)), consumed, type,
                                   epoch, sequence, payload)) {
            continue;
        }
        if (type == tls_content_type::alert && payload.size() == 2 && payload[0] == 2 &&
            payload[1] == static_cast<uint8_t>(tls_alert::illegal_parameter)) {
            saw_illegal_parameter = true;
        }
    }
    EXPECT_TRUE(saw_illegal_parameter);
    server_stream.close();
}

TEST(DtlsHandshakeTest, Dtls13KeyUpdateRekeysApplicationTraffic) {
    udp_socket server_socket;
    udp_socket client_socket;
    server_socket.open(ip_family::inet4);
    client_socket.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    server_socket.bind(*bind_address);
    client_socket.bind(*bind_address);
    const auto server_endpoint = server_socket.local_endpoint();
    const auto client_endpoint = client_socket.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    ASSERT_TRUE(client_endpoint.has_value());
    server_socket.connect(*client_endpoint);
    client_socket.connect(*server_endpoint);
    server_socket.set_receive_timeout(milliseconds(2000));
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    const byte_vector psk_secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, suite, const_byte_view(), psk_secret.view(), ticket.view(),
                                system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    ssl_stream stream(context);
    stream.set_fd(client_socket.native_handle());
    stream.set_session(make_shared<tls_session>(*created));
    bool server_ok = false;
    bool response_ok = false;
    bool after_ok = false;
    byte_vector after_payload;
    string server_error;
    thread server_thread([&]() {
        try {
            const auto send_server = [&](const byte_vector& datagram) {
                server_socket.send(
                        memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
            };
            const auto fail_server = [&](const char* message) {
                server_error = message;
                try {
                    send_server(dtls13_plain_alert(2, 40));
                } catch (...) {
                }
            };
            byte_vector buffer(65535);
            const ssize_t received =
                    server_socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            if (received <= 0) {
                fail_server("missing ClientHello");
                return;
            }
            dtls13_client_hello_info hello;
            if (!extract_dtls13_client_hello(byte_vector(buffer.begin(), buffer.begin() + received), hello)) {
                fail_server("malformed ClientHello");
                return;
            }
            const_byte_view share{};
            if (!find_extension(hello.extensions.view(), extension_key_share, share) || share.size() < 38) {
                fail_server("missing key share");
                return;
            }
            x25519_public_key client_public{};
            for (size_t index = 0; index < 32; ++index) {
                client_public[index] = share[6 + index];
            }
            const x25519_private_key server_private = x25519::generate_private();
            const x25519_public_key server_public = x25519::public_from_private(server_private);
            const x25519_public_key shared = x25519::exchange(server_private, client_public);
            const byte_vector pre_master(shared.begin(), shared.end());
            const byte_vector server_public_bytes(server_public.begin(), server_public.end());
            const tls_hash hash = tls_hash::sha256;
            const size_t hash_length = tls_hash_size(hash);
            const byte_vector zeros(hash_length, 0);
            byte_vector server_hello_body;
            {
                byte_writer writer(server_hello_body);
                writer.write_be16(dtls13_legacy_version);
                writer.write_bytes(byte_vector(32, 0x22));
                writer.write_u8(0);
                writer.write_be16(static_cast<uint16_t>(suite));
                writer.write_u8(0);
                byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
                {
                    byte_vector share_data;
                    byte_writer share_writer(share_data);
                    share_writer.write_be16(0x001D);
                    share_writer.write_be16(32);
                    share_writer.write_bytes(server_public_bytes);
                    const byte_vector key_share_extension = make_extension(extension_key_share, share_data);
                    extensions.insert(extensions.end(), key_share_extension.begin(), key_share_extension.end());
                }
                {
                    const byte_vector psk_extension = make_extension(extension_pre_shared_key, byte_vector{0x00, 0x00});
                    extensions.insert(extensions.end(), psk_extension.begin(), psk_extension.end());
                }
                writer.write_be16(static_cast<uint16_t>(extensions.size()));
                writer.write_bytes(extensions);
            }
            byte_vector transcript;
            const auto append_message = [&transcript](const uint8_t type, const byte_vector& body) {
                byte_writer writer(transcript);
                writer.write_u8(type);
                writer.write_be24(static_cast<uint32_t>(body.size()));
                writer.write_bytes(body);
            };
            append_message(handshake_client_hello, hello.body);
            append_message(handshake_server_hello, server_hello_body);
            const byte_vector early_secret = tls_hkdf_extract(hash, zeros.view(), psk_secret.view());
            const byte_vector derived =
                    tls_hkdf_expand_label(hash, early_secret.view(), "derived", const_byte_view(), hash_length);
            const byte_vector handshake_secret = tls_hkdf_extract(hash, derived.view(), pre_master.view());
            const byte_vector server_hs =
                    tls13_derive_secret(hash, handshake_secret.view(), "s hs traffic", transcript.view());
            const byte_vector server_hello_record = dtls13_seal_plaintext(
                    tls_content_type::handshake, 0, 0,
                    dtls_serialize_handshake(handshake_server_hello, 0, server_hello_body.view()).view());
            send_server(server_hello_record);
            dtls13_record_layer server_handshake = dtls13_test_layer(2, suite, server_hs);
            const byte_vector extensions_body{0x00, 0x00};
            append_message(handshake_encrypted_extensions, extensions_body);
            const byte_vector extensions_message =
                    dtls_serialize_handshake(handshake_encrypted_extensions, 1, extensions_body.view());
            send_server(server_handshake.seal(tls_content_type::handshake, extensions_message.view()));
            const byte_vector finished_key =
                    tls_hkdf_expand_label(hash, server_hs.view(), "finished", const_byte_view(), hash_length);
            const byte_vector server_hash = tls_hash_digest(hash, transcript.view());
            const byte_vector server_verify = tls_hmac(hash, finished_key.view(), server_hash.view());
            append_message(handshake_finished, server_verify);
            const byte_vector finished_message = dtls_serialize_handshake(handshake_finished, 2, server_verify.view());
            send_server(server_handshake.seal(tls_content_type::handshake, finished_message.view()));
            const byte_vector derived_two =
                    tls_hkdf_expand_label(hash, handshake_secret.view(), "derived", const_byte_view(), hash_length);
            const byte_vector master = tls_hkdf_extract(hash, derived_two.view(), zeros.view());
            const byte_vector client_application =
                    tls13_derive_secret(hash, master.view(), "c ap traffic", transcript.view());
            const byte_vector server_application =
                    tls13_derive_secret(hash, master.view(), "s ap traffic", transcript.view());
            dtls13_record_layer server_writer = dtls13_test_layer(3, suite, server_application);
            const byte_vector update_requested{1};
            const byte_vector update_message =
                    dtls_serialize_handshake(handshake_key_update, 3, update_requested.view());
            send_server(server_writer.seal(tls_content_type::handshake, update_message.view()));
            const byte_vector next_server_secret = dtls13_update_traffic_secret(suite, server_application.view());
            if (next_server_secret.empty() || !server_writer.rekey(next_server_secret.view())) {
                fail_server("failed to rekey server writer");
                return;
            }
            const byte_t updated[] = {'u', 'p', 'd', 'a', 't', 'e', 'd'};
            send_server(
                    server_writer.seal(tls_content_type::application_data, const_byte_view(updated, sizeof(updated))));
            dtls13_record_layer client_reader = dtls13_test_layer(3, suite, client_application);
            const byte_vector next_client_secret = dtls13_update_traffic_secret(suite, client_application.view());
            server_socket.set_receive_timeout(milliseconds(500));
            bool awaiting_response = true;
            for (size_t attempt = 0; attempt < 12 && (!response_ok || !after_ok); ++attempt) {
                const ssize_t bytes =
                        server_socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                if (bytes <= 0) {
                    continue;
                }
                const byte_vector datagram(buffer.begin(), buffer.begin() + bytes);
                size_t consumed = 0;
                tls_content_type inner_type{};
                const optional<byte_vector> opened = client_reader.open(datagram.view(), consumed, inner_type);
                if (!opened) {
                    continue;
                }
                if (awaiting_response) {
                    if (inner_type != tls_content_type::handshake || opened->size() < 13 ||
                        (*opened)[0] != handshake_key_update || (*opened)[12] != 0) {
                        continue;
                    }
                    response_ok = true;
                    awaiting_response = false;
                    if (next_client_secret.empty() || !client_reader.rekey(next_client_secret.view())) {
                        fail_server("failed to rekey client reader");
                        return;
                    }
                    continue;
                }
                if (inner_type == tls_content_type::application_data) {
                    after_payload = *opened;
                    after_ok = true;
                }
            }
            if (!response_ok || !after_ok) {
                fail_server("missing KeyUpdate response or updated record");
                return;
            }
            server_ok = true;
        } catch (...) {
            server_error = "server thread failed";
            try {
                const byte_vector alert = dtls13_plain_alert(2, 40);
                server_socket.send(memory_view<const char>(reinterpret_cast<const char*>(alert.data()), alert.size()));
            } catch (...) {
            }
        }
    });
    const bool connected = stream.connect();
    const string connect_error = stream.last_error();
    EXPECT_TRUE(connected) << connect_error.data();
    char buffer[32] = {};
    ssize_t count = -1;
    if (connected) {
        count = stream.read(buffer, sizeof(buffer));
    }
    const string read_error = stream.last_error();
    EXPECT_EQ(count, 7) << read_error.data();
    if (count == 7) {
        EXPECT_EQ(memcmp(buffer, "updated", 7), 0);
    }
    if (connected) {
        EXPECT_EQ(stream.write("after", 5), 5);
    }
    server_thread.join();
    EXPECT_TRUE(server_ok) << server_error.data();
    EXPECT_TRUE(response_ok);
    EXPECT_TRUE(after_ok);
    ASSERT_EQ(after_payload.size(), 5u);
    EXPECT_EQ(memcmp(after_payload.data(), "after", 5), 0);
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls13AcksNeverEmptyAndServerAcknowledgesClientFlight) {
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
    const vector<byte_vector> client_datagrams = session.relay.captured();
    const vector<byte_vector> server_datagrams = session.relay.captured_reverse();
    size_t client_non_empty = 0;
    size_t server_non_empty = 0;
    size_t empty_acks = 0;
    bool server_epoch2_acked = false;
    for (const byte_vector& datagram: client_datagrams) {
        vector<dtls13_record_number> numbers;
        if (!parse_ack_numbers(datagram, numbers)) {
            continue;
        }
        if (numbers.empty()) {
            ++empty_acks;
            continue;
        }
        ++client_non_empty;
    }
    for (const byte_vector& datagram: server_datagrams) {
        vector<dtls13_record_number> numbers;
        if (!parse_ack_numbers(datagram, numbers)) {
            continue;
        }
        if (numbers.empty()) {
            ++empty_acks;
            continue;
        }
        ++server_non_empty;
        for (const dtls13_record_number& number: numbers) {
            if (number.epoch == 2) {
                server_epoch2_acked = true;
            }
        }
    }
    EXPECT_GE(client_non_empty, 1u);
    EXPECT_GE(server_non_empty, 1u);
    EXPECT_TRUE(server_epoch2_acked);
    EXPECT_EQ(empty_acks, 0u);
}

TEST(DtlsHandshakeTest, Dtls13HandshakeSurvivesIcmpPortUnreachable) {
    udp_socket reserved;
    reserved.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    reserved.bind(*bind_address);
    const auto server_endpoint = reserved.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    udp_socket client;
    client.open(ip_family::inet4);
    client.bind(*bind_address);
    const auto client_endpoint = client.local_endpoint();
    ASSERT_TRUE(client_endpoint.has_value());
    client.connect(*server_endpoint);
    reserved.close();
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    stream.set_fd(client.native_handle());
    thread server_thread([&]() {
        this_thread::sleep_for(milliseconds(100));
        udp_socket server;
        server.open(ip_family::inet4);
        const auto server_bind = ip_address::parse("127.0.0.1", server_endpoint->port());
        if (!server_bind) {
            return;
        }
        server.bind(*server_bind);
        send_dtls(server, *client_endpoint, dtls13_plain_alert(2, 40));
    });
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS 1.3 alert"), string::npos) << error.data();
    EXPECT_EQ(error.find("recv failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("select failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("send failed"), string::npos) << error.data();
    stream.close();
}
