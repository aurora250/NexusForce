#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/dtls_io.hpp"
#include "../../../../src/network/ssl/dtls_record.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/file/file.hpp>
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
        stream.set_peer_identity("localhost");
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
        string server_certificate{"test-server.crt"};
        string server_key{"test-server.key"};
        string client_certificate_file{"test-server.crt"};
        string client_key_file{"test-server.key"};
        string client_trust_file{"test-server.crt"};
        vector<string> server_alpn;
        vector<string> client_alpn;
        ssl_revocation_policy revocation_policy{ssl_revocation_policy::required};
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
            server_context.set_revocation_policy(options.revocation_policy);
            if (!options.server_ciphers.empty()) {
                server_context.set_ciphersuites(options.server_ciphers);
            }
            if (!server_context.load_certificate(resource_path(options.server_certificate),
                                                 resource_path(options.server_key))) {
                return false;
            }
            if (options.require_client_certificate) {
                if (options.trust_client &&
                    !server_context.load_verify_locations(resource_path(options.client_trust_file), path{})) {
                    return false;
                }
                server_context.require_client_certificate();
            }
            const vector<string>& server_alpn = !options.server_alpn.empty() ? options.server_alpn : options.alpn;
            if (!server_alpn.empty()) {
                server_context.set_alpn_protos(server_alpn);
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
            client_context.set_revocation_policy(options.revocation_policy);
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
                !client_context.load_certificate(resource_path(options.client_certificate_file),
                                                 resource_path(options.client_key_file))) {
                return false;
            }
            const vector<string>& client_alpn = !options.client_alpn.empty() ? options.client_alpn : options.alpn;
            if (!client_alpn.empty()) {
                client_context.set_alpn_protos(client_alpn);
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
                client_context.enable_early_data();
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

    byte_vector dtls_test_certificate_body() {
        file input;
        if (!input.open(resource_path("test-server.crt"), false, file_access::read)) {
            return {};
        }
        const string pem = input.read_binary();
        const optional<x509_cert> certificate = x509_cert::parse_pem(pem.view());
        if (!certificate) {
            return {};
        }
        vector<x509_cert> chain;
        chain.push_back(*certificate);
        return make_certificate12(chain);
    }

    byte_vector dtls_test_handshake_record(const uint8_t type, const uint64_t record_sequence,
                                           const uint16_t message_sequence, const const_byte_view body) {
        return dtls_record_of(tls_content_type::handshake, record_sequence,
                              dtls_serialize_handshake(type, message_sequence, body));
    }

    byte_vector dtls_test_client_hello_body(const byte_vector& extensions = byte_vector(),
                                            const uint16_t version = dtls12_version, const byte_t compression = 0,
                                            const byte_vector& cookie = byte_vector(),
                                            const byte_vector& session_id = byte_vector(),
                                            const byte_vector& suites = byte_vector{0xC0, 0x2F, 0xC0, 0x30}) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(version);
        writer.write_bytes(byte_vector(32, 0x33));
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_u8(static_cast<uint8_t>(cookie.size()));
        writer.write_bytes(cookie);
        writer.write_be16(static_cast<uint16_t>(suites.size()));
        writer.write_bytes(suites);
        writer.write_u8(1);
        writer.write_u8(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    void dtls_test_send_connected(udp_socket& socket, const byte_vector& datagram) {
        (void) socket.send(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
    }

    bool dtls_test_receive(udp_socket& socket, byte_vector& datagram, const unsigned int timeout_ms = 300) {
        socket.set_receive_timeout(milliseconds(timeout_ms));
        byte_vector buffer(65535);
        const ssize_t count = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        if (count <= 0) {
            return false;
        }
        datagram.assign(buffer.begin(), buffer.begin() + count);
        return true;
    }

    bool dtls_test_extract_cookie(const byte_vector& datagram, byte_vector& cookie) {
        const size_t header = 13 + 12;
        if (datagram.size() < header + 3 || datagram[0] != static_cast<byte_t>(tls_content_type::handshake) ||
            datagram[13] != handshake_hello_verify_request) {
            return false;
        }
        const size_t fragment_length = (static_cast<size_t>(datagram[13 + 9]) << 16) |
                                       (static_cast<size_t>(datagram[13 + 10]) << 8) | datagram[13 + 11];
        const size_t cookie_length = datagram[header + 2];
        if (fragment_length < 3 || datagram.size() < header + 3 + cookie_length) {
            return false;
        }
        cookie.assign(datagram.begin() + static_cast<byte_vector::difference_type>(header + 3),
                      datagram.begin() + static_cast<byte_vector::difference_type>(header + 3 + cookie_length));
        return true;
    }

    bool dtls_test_cookie_exchange(udp_socket& client, const byte_vector& hello_body, byte_vector& cookie) {
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, hello_body.view()));
        byte_vector datagram;
        for (int attempt = 0; attempt < 4; ++attempt) {
            if (!dtls_test_receive(client, datagram)) {
                return false;
            }
            if (dtls_test_extract_cookie(datagram, cookie)) {
                return true;
            }
        }
        return false;
    }

    bool dtls_test_send_cookie_hello(udp_socket& client, const byte_vector& extensions, const byte_t compression = 0,
                                     const byte_vector& session_id = byte_vector(),
                                     const byte_vector& suites = byte_vector{0xC0, 0x2F, 0xC0, 0x30}) {
        byte_vector cookie;
        const byte_vector initial =
                dtls_test_client_hello_body(extensions, dtls12_version, compression, byte_vector(), session_id, suites);
        if (!dtls_test_cookie_exchange(client, initial, cookie)) {
            return false;
        }
        const byte_vector retry =
                dtls_test_client_hello_body(extensions, dtls12_version, compression, cookie, session_id, suites);
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 1, 1, retry.view()));
        return true;
    }

    bool dtls_test_reach_server_flight(udp_socket& client) {
        if (!dtls_test_send_cookie_hello(client, byte_vector())) {
            return false;
        }
        byte_vector datagram;
        int received = 0;
        while (dtls_test_receive(client, datagram, 1500)) {
            ++received;
            if (datagram.size() > 13 && datagram[13] == handshake_server_hello_done) {
                break;
            }
        }
        return received > 0;
    }

    struct dtls_test_server_result {
        bool accepted{false};
        string error;
    };

    template <typename Script>
    dtls_test_server_result run_dtls12_server(const Script& client_script,
                                              const function<void(ssl_context&)>& configure = {},
                                              const bool load_certificate = true) {
        dtls_test_server_result result;
        udp_socket server;
        udp_socket client;
        server.open(ip_family::inet4);
        client.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return result;
        }
        server.bind(*bind_address);
        client.bind(*bind_address);
        const auto server_endpoint = server.local_endpoint();
        const auto client_endpoint = client.local_endpoint();
        if (!server_endpoint || !client_endpoint) {
            return result;
        }
        server.connect(*client_endpoint);
        client.connect(*server_endpoint);
        ssl_context context(ssl_method::dtls_server);
        if (load_certificate &&
            !context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return result;
        }
        if (configure) {
            configure(context);
        }
        ssl_stream stream(context);
        stream.set_fd(server.native_handle());
        thread worker([&]() {
            try {
                stream.accept();
                result.accepted = true;
            } catch (...) {
                result.error = stream.last_error();
            }
        });
        client_script(client);
        if (worker.joinable()) {
            worker.join();
        }
        stream.close();
        return result;
    }

    template <typename Script>
    dtls_test_server_result run_dtls13_server(const Script& client_script,
                                              const function<void(ssl_context&)>& configure = {},
                                              const bool load_certificate = true) {
        dtls_test_server_result result;
        udp_socket server;
        udp_socket client;
        server.open(ip_family::inet4);
        client.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return result;
        }
        server.bind(*bind_address);
        client.bind(*bind_address);
        const auto server_endpoint = server.local_endpoint();
        const auto client_endpoint = client.local_endpoint();
        if (!server_endpoint || !client_endpoint) {
            return result;
        }
        server.connect(*client_endpoint);
        client.connect(*server_endpoint);
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        if (load_certificate &&
            !context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return result;
        }
        if (configure) {
            configure(context);
        }
        ssl_stream stream(context);
        stream.set_fd(server.native_handle());
        thread worker([&]() {
            try {
                stream.accept();
                result.accepted = true;
            } catch (...) {
                result.error = stream.last_error();
            }
        });
        client_script(client);
        if (worker.joinable()) {
            worker.join();
        }
        stream.close();
        return result;
    }

    struct dtls_identity_result {
        bool client_connected{false};
        bool server_accepted{false};
        string client_error;
        string server_error;
    };

    dtls_identity_result run_dtls_identity_case(const char* identity, const char* sni, const bool dtls13) {
        dtls_identity_result result;
        udp_socket server_socket;
        udp_socket client_socket;
        server_socket.open(ip_family::inet4);
        client_socket.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return result;
        }
        server_socket.bind(*bind_address);
        client_socket.bind(*bind_address);
        const auto server_endpoint = server_socket.local_endpoint();
        const auto client_endpoint = client_socket.local_endpoint();
        if (!server_endpoint || !client_endpoint) {
            return result;
        }
        server_socket.connect(*client_endpoint);
        client_socket.connect(*server_endpoint);
        server_socket.set_receive_timeout(milliseconds(500));
        client_socket.set_receive_timeout(milliseconds(500));

        ssl_context server_context(ssl_method::dtls_server);
        if (dtls13) {
            server_context.set_max_version(tls_version::tls_1_3);
        }
        if (!server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return result;
        }
        ssl_context client_context(ssl_method::dtls_client);
        if (dtls13) {
            client_context.set_max_version(tls_version::tls_1_3);
        }
        client_context.set_verify_mode(ssl_verify::peer);
        if (!client_context.load_verify_locations(resource_path("test-server.crt"), path())) {
            return result;
        }
        if ((identity == nullptr || identity[0] == '\0') && (sni == nullptr || sni[0] == '\0')) {
            ssl_stream client_stream(client_context);
            client_stream.set_fd(client_socket.native_handle());
            result.client_connected = client_stream.connect();
            result.client_error = client_stream.last_error();
            client_stream.close();
            server_socket.close();
            return result;
        }

        ssl_stream server_stream(server_context);
        server_stream.set_fd(server_socket.native_handle());
        thread worker([&]() {
            try {
                server_stream.accept();
                result.server_accepted = true;
            } catch (...) {
                result.server_error = server_stream.last_error();
            }
        });
        ssl_stream client_stream(client_context);
        client_stream.set_fd(client_socket.native_handle());
        if (identity != nullptr && identity[0] != '\0') {
            client_stream.set_peer_identity(string(identity));
        }
        if (sni != nullptr && sni[0] != '\0') {
            client_stream.set_sni_hostname(string(sni));
        }
        result.client_connected = client_stream.connect();
        result.client_error = client_stream.last_error();
        client_stream.close();
        if (worker.joinable()) {
            worker.join();
        }
        server_stream.close();
        return result;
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

TEST(DtlsHandshakeTest, DtlsClientRequiresAndValidatesPeerIdentity) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    for (const bool dtls13: {false, true}) {
        SCOPED_TRACE(dtls13 ? "DTLS 1.3" : "DTLS 1.2");
        const dtls_identity_result sni_fallback = run_dtls_identity_case("", "localhost", dtls13);
        EXPECT_TRUE(sni_fallback.client_connected) << sni_fallback.client_error.data();
        EXPECT_TRUE(sni_fallback.server_accepted) << sni_fallback.server_error.data();

        const dtls_identity_result explicit_identity = run_dtls_identity_case("localhost", "wrong.example", dtls13);
        EXPECT_TRUE(explicit_identity.client_connected) << explicit_identity.client_error.data();
        EXPECT_TRUE(explicit_identity.server_accepted) << explicit_identity.server_error.data();

        const dtls_identity_result wrong_identity = run_dtls_identity_case("wrong.example", "localhost", dtls13);
        EXPECT_FALSE(wrong_identity.client_connected);
        EXPECT_NE(wrong_identity.client_error.find("verification"), string::npos) << wrong_identity.client_error.data();

        const dtls_identity_result missing_identity = run_dtls_identity_case("", "", dtls13);
        EXPECT_FALSE(missing_identity.client_connected);
        EXPECT_NE(missing_identity.client_error.find("identity is required"), string::npos)
                << missing_identity.client_error.data();

        const dtls_identity_result loopback = run_dtls_identity_case("127.0.0.1", "", dtls13);
        EXPECT_TRUE(loopback.client_connected) << loopback.client_error.data();
        EXPECT_TRUE(loopback.server_accepted) << loopback.server_error.data();

        const dtls_identity_result wrong_ip = run_dtls_identity_case("127.0.0.2", "", dtls13);
        EXPECT_FALSE(wrong_ip.client_connected);
        EXPECT_NE(wrong_ip.client_error.find("verification"), string::npos) << wrong_ip.client_error.data();
    }
}

TEST(DtlsHandshakeTest, Dtls12PendingSecureRecordsAreBounded) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        byte_vector datagram = dtls_server_hello(0, 0, 0);
        for (size_t index = 0; index <= dtls_max_pending_records; ++index) {
            byte_vector record = dtls_record_of(tls_content_type::handshake, index + 1, byte_vector{0x00});
            record[3] = 0x00;
            record[4] = 0x01;
            datagram.insert(datagram.end(), record.begin(), record.end());
        }
        send_dtls(server, peer, datagram);
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("pending record limit exceeded"), string::npos) << result.error.data();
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

TEST(DtlsHandshakeTest, Dtls12ClientFallsBackToDefaultSuitesWhenConfiguredListHasNoDtlsSuite) {
    const dtls_client_result result = run_dtls12_client(
            [](udp_socket& server, const ip_address& peer) { send_dtls(server, peer, dtls_fatal_alert(0)); },
            [](ssl_context& context) { context.set_cipher_list("TLS_AES_128_GCM_SHA256"); });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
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
            [](ssl_context& context) { context.enable_early_data(); },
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
    context.enable_early_data();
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
    server_context.enable_early_data();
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

TEST(DtlsHandshakeTest, Dtls12ServerDoesNotEmitEmptyHandshakeFragments) {
    bool second_datagram = false;
    const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
        const byte_vector hello = dtls_test_client_hello_body();
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, hello.view()));
        byte_vector datagram;
        byte_vector cookie;
        if (!dtls_test_receive(client, datagram, 500) || !dtls_test_extract_cookie(datagram, cookie)) {
            dtls_test_send_connected(client, dtls_fatal_alert(2));
            return;
        }
        second_datagram = dtls_test_receive(client, datagram, 200);
        dtls_test_send_connected(client, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(second_datagram);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientRejectsZeroLengthChangeCipherSpecRecord) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_record_of(tls_content_type::change_cipher_spec, 0, byte_vector()));
        send_dtls(server, peer, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("invalid ChangeCipherSpec"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientValidatesServerHelloExtensionBoundaries) {
    const auto reject = [](const byte_vector& extensions, const char* expected) {
        server_hello_spec spec;
        spec.extensions = extensions;
        const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls_server_hello_custom(spec));
            send_dtls(server, peer, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    reject(make_extension(extension_alpn, byte_vector()), "malformed ALPN extension");
    reject(make_extension(extension_alpn, byte_vector{0x00, 0x01, 0x00}), "server selected an ALPN protocol");
}

TEST(DtlsHandshakeTest, ClientAllowsFourthHelloVerifyRequest) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        for (uint64_t index = 0; index < 4; ++index) {
            send_dtls(server, peer,
                      dtls_hello_verify_request(index, static_cast<uint16_t>(index), dtls12_version,
                                                byte_vector{1, 2, 3, 4}));
        }
        send_dtls(server, peer, dtls_fatal_alert(4));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("DTLS cookie verification failed"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerAllowsMaximumLengthSessionId) {
    const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
        if (!dtls_test_send_cookie_hello(client, byte_vector(), 0, byte_vector(32, 0x5A))) {
            dtls_test_send_connected(client, dtls_fatal_alert(3));
            return;
        }
        dtls_test_send_connected(client, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("session id is too long"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12RetransmitBackoffDoublesAfterFirstRetransmission) {
    int retransmissions = 0;
    const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        const auto start = steady_clock::now_milliseconds();
        while (true) {
            const auto elapsed = steady_clock::now_milliseconds() - start;
            if (elapsed.count() >= 3600) {
                break;
            }
            server.set_receive_timeout(milliseconds(3600 - elapsed.count()));
            byte_vector buffer(65535);
            const auto received =
                    server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            if (received.first <= 0) {
                break;
            }
            ++retransmissions;
        }
        send_dtls(server, peer, dtls_fatal_alert(1));
    });
    EXPECT_GE(retransmissions, 2);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientRejectsTruncatedServerHelloHeadFields) {
    byte_vector head;
    {
        byte_writer writer(head);
        writer.write_be16(dtls12_version);
        writer.write_bytes(byte_vector(32, 0x51));
    }
    vector<byte_vector> bodies;
    bodies.push_back(head);
    {
        byte_vector body = head;
        body.push_back(0);
        bodies.push_back(body);
        byte_writer writer(body);
        writer.write_be16(0xC02F);
        bodies.push_back(body);
        byte_writer more(body);
        more.write_u8(0);
        bodies.push_back(body);
        more.write_be16(4);
        more.write_bytes(byte_vector{0x00, 0x0B});
        bodies.push_back(body);
    }
    {
        byte_vector body = head;
        byte_writer writer(body);
        writer.write_u8(5);
        writer.write_bytes(byte_vector{0x01, 0x02});
        bodies.push_back(body);
    }
    for (const byte_vector& body: bodies) {
        server_hello_spec spec;
        spec.use_raw_body = true;
        spec.raw_body = body;
        const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls_server_hello_custom(spec));
            send_dtls(server, peer, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed DTLS ServerHello"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ClientRejectsMalformedServerKeyExchangeVariants) {
    const byte_vector certificate_body = dtls_test_certificate_body();
    ASSERT_FALSE(certificate_body.empty());
    byte_vector base;
    {
        byte_writer writer(base);
        writer.write_u8(3);
        writer.write_be16(0x001d);
        writer.write_u8(32);
        writer.write_bytes(byte_vector(32, 0x44));
        writer.write_be16(0x0401);
        writer.write_be16(4);
        writer.write_bytes(byte_vector(4, 0xAA));
    }
    struct ske_variant {
        const char* expected;
        byte_vector body;
    };
    vector<ske_variant> variants;
    variants.push_back({"malformed ServerKeyExchange", byte_vector()});
    variants.push_back({"malformed ServerKeyExchange", byte_vector{3}});
    variants.push_back({"malformed ServerKeyExchange", byte_vector(base.begin(), base.begin() + 3)});
    variants.push_back({"malformed ServerKeyExchange", byte_vector(base.begin(), base.begin() + 4)});
    variants.push_back({"malformed ServerKeyExchange", byte_vector(base.begin(), base.begin() + 36)});
    variants.push_back({"malformed ServerKeyExchange", byte_vector(base.begin(), base.begin() + 38)});
    variants.push_back({"malformed ServerKeyExchange", byte_vector(base.begin(), base.begin() + 40)});
    {
        byte_vector body = base;
        body[0] = 4;
        variants.push_back({"unsupported DTLS ECDHE group", body});
    }
    {
        byte_vector body = base;
        body[1] = 0x00;
        body[2] = 0x18;
        variants.push_back({"unsupported DTLS ECDHE group", body});
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(3);
        writer.write_be16(0x001d);
        writer.write_u8(31);
        writer.write_bytes(byte_vector(31, 0x44));
        writer.write_be16(0x0401);
        writer.write_be16(4);
        writer.write_bytes(byte_vector(4, 0xAA));
        variants.push_back({"unsupported DTLS ECDHE group", body});
    }
    {
        byte_vector body = base;
        body[36] = 0x99;
        body[37] = 0x99;
        variants.push_back({"unsupported ServerKeyExchange signature algorithm", body});
    }
    variants.push_back({"ServerKeyExchange signature verification failed", base});
    for (const ske_variant& variant: variants) {
        SCOPED_TRACE(variant.expected);
        const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls_server_hello(0, 0, 0));
            send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 1, 1, certificate_body.view()));
            send_dtls(server, peer,
                      dtls_test_handshake_record(handshake_server_key_exchange, 2, 2, variant.body.view()));
            send_dtls(server, peer, dtls_test_handshake_record(handshake_server_hello_done, 3, 3, const_byte_view()));
            send_dtls(server, peer, dtls_fatal_alert(4));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(variant.expected), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ClientRejectsDuplicateCertificateAndIncompleteServerFlights) {
    const byte_vector certificate_body = dtls_test_certificate_body();
    ASSERT_FALSE(certificate_body.empty());
    const dtls_client_result duplicate = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 1, 1, certificate_body.view()));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 2, 2, certificate_body.view()));
        send_dtls(server, peer, dtls_fatal_alert(3));
    });
    EXPECT_FALSE(duplicate.established);
    EXPECT_NE(duplicate.error.find("duplicate DTLS Certificate"), string::npos) << duplicate.error.data();

    const dtls_client_result empty_flight = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_server_hello_done, 1, 1, const_byte_view()));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(empty_flight.established);
    EXPECT_NE(empty_flight.error.find("incomplete DTLS server flight"), string::npos) << empty_flight.error.data();

    const dtls_client_result no_key_exchange = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 1, 1, certificate_body.view()));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_server_hello_done, 2, 2, const_byte_view()));
        send_dtls(server, peer, dtls_fatal_alert(3));
    });
    EXPECT_FALSE(no_key_exchange.established);
    EXPECT_NE(no_key_exchange.error.find("incomplete DTLS server flight"), string::npos)
            << no_key_exchange.error.data();

    const dtls_client_result unexpected = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 1, 1, certificate_body.view()));
        send_dtls(server, peer, dtls_test_handshake_record(handshake_finished, 2, 2, byte_vector(12, 0x77).view()));
        send_dtls(server, peer, dtls_fatal_alert(3));
    });
    EXPECT_FALSE(unexpected.established);
    EXPECT_NE(unexpected.error.find("unexpected DTLS handshake message"), string::npos) << unexpected.error.data();
}

TEST(DtlsHandshakeTest, ClientIgnoresOrRejectsOutOfScopePlaintextRecords) {
    auto record_case = [](const byte_vector& datagram, const char* expected) {
        const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, datagram);
            send_dtls(server, peer, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    record_case(byte_vector{1, 2, 3, 4, 5}, "fatal DTLS alert");
    {
        byte_vector truncated = dtls_server_hello(0, 0, 0);
        truncated[12] = static_cast<byte_t>(truncated[12] + 8);
        record_case(truncated, "fatal DTLS alert");
    }
    {
        byte_vector bad_version = dtls_server_hello(0, 0, 0);
        bad_version[1] = 0x03;
        bad_version[2] = 0x03;
        record_case(bad_version, "unsupported DTLS version");
    }
    {
#ifdef NEFORCE_PLATFORM_BSD_LIKE
        // FreeBSD and macOS default net.inet.udp.maxdgram (9216) cannot carry a full 16 KiB record;
        // keep the oversized header so the client still has to ignore it before the alert.
        byte_vector oversized(dtls_record_header_size + 256, 0);
#else
        byte_vector oversized(dtls_record_header_size + 16409, 0);
#endif
        oversized[0] = static_cast<byte_t>(tls_content_type::handshake);
        oversized[1] = 0xFE;
        oversized[2] = 0xFD;
        oversized[11] = 0x40;
        oversized[12] = 0x19;
        record_case(oversized, "fatal DTLS alert");
    }
    {
        byte_vector epoch_two = dtls_server_hello(0, 0, 0);
        epoch_two[3] = 0;
        epoch_two[4] = 2;
        record_case(epoch_two, "fatal DTLS alert");
    }
    {
        byte_vector epoch_one = dtls_server_hello(0, 0, 0);
        epoch_one[3] = 0;
        epoch_one[4] = 1;
        record_case(epoch_one, "fatal DTLS alert");
    }
    record_case(dtls_record_of(tls_content_type::change_cipher_spec, 0, byte_vector{2}), "invalid ChangeCipherSpec");
    record_case(dtls_record_of(tls_content_type::change_cipher_spec, 0, byte_vector{1}), "fatal DTLS alert");
    record_case(dtls_record_of(tls_content_type::alert, 0, byte_vector{2}), "fatal DTLS alert");
    record_case(dtls_record_of(tls_content_type::alert, 0, byte_vector{1, 10}), "fatal DTLS alert");
    record_case(dtls_record_of(tls_content_type::alert, 0, byte_vector{1, 0}), "fatal DTLS alert");
    record_case(dtls_record_of(tls_content_type::application_data, 0, byte_vector{9, 9, 9}), "fatal DTLS alert");
    record_case(dtls_record_of(static_cast<tls_content_type>(99), 0, byte_vector{1}), "fatal DTLS alert");
    record_case(dtls_record_of(tls_content_type::handshake, 0, byte_vector{1, 2, 3}),
                "malformed DTLS handshake record");
    {
        byte_vector truncated_fragment =
                dtls_serialize_handshake(handshake_certificate, 0, byte_vector{1, 2, 3}.view());
        truncated_fragment.resize(12);
        record_case(dtls_record_of(tls_content_type::handshake, 0, truncated_fragment),
                    "truncated DTLS handshake fragment");
    }
    record_case(dtls_record_of(tls_content_type::handshake, 0, dtls_serialize_handshake(25, 0, byte_vector{1}.view())),
                "invalid DTLS handshake fragment");
}


TEST(DtlsHandshakeTest, ServerRejectsTruncatedClientHelloBodies) {
    const byte_vector plain = dtls_test_client_hello_body();
    const size_t cuts[] = {0, 1, 3, 34, 35, 36, 38, 40, 42, 43, 44, 45};
    for (const size_t cut: cuts) {
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0,
                                                                        const_byte_view(plain.data(), cut)));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted) << cut;
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << cut << ": " << result.error.data();
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls12_version);
        writer.write_bytes(byte_vector(32, 0x33));
        writer.write_u8(5);
        writer.write_bytes(byte_vector{1, 2});
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls12_version);
        writer.write_bytes(byte_vector(32, 0x33));
        writer.write_u8(0);
        writer.write_u8(3);
        writer.write_u8(1);
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    const byte_vector with_extension =
            dtls_test_client_hello_body(make_extension(extension_ec_point_formats, byte_vector{1, 0}));
    const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0,
                                                                    const_byte_view(with_extension.data(), 46)));
        dtls_test_send_connected(client, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerRejectsUnsupportedClientHelloVersionsAndTailFields) {
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            const byte_vector body = dtls_test_client_hello_body(byte_vector(), 0x0303);
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported DTLS version"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            const byte_vector body = dtls_test_client_hello_body(byte_vector(), dtls10_version);
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported DTLS version"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            const byte_vector body =
                    dtls_test_client_hello_body(make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC}));
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(1));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 is not supported"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerValidatesCookieVerifiedClientHelloFields) {
    {
        const byte_vector session_id(33, 0x41);
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (!dtls_test_send_cookie_hello(client, byte_vector(), 0, session_id)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("client session id is too long"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (!dtls_test_send_cookie_hello(client, byte_vector(), 1)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("client does not offer null compression"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerParsesMalformedSniAndAlpnExtensions) {
    vector<byte_vector> sni_values;
    sni_values.push_back(byte_vector{0x00});
    sni_values.push_back(byte_vector{0x00, 0x05, 0x00, 0x00, 0x03, 'a', 'b'});
    sni_values.push_back(byte_vector{0x00, 0x08, 0x01, 0x00, 0x03, 'a', 'b', 'c'});
    sni_values.push_back(byte_vector{0x00, 0x05, 0x00, 0x00, 0x00});
    sni_values.push_back(byte_vector{0x00, 0x08, 0x00, 0x00, 0x05, 'h', 'o', 's', 't', 's'});
    sni_values.push_back(byte_vector{0x00, 0x01, 0x00});
    sni_values.push_back(byte_vector{0x00, 0x02, 0x00, 0x00});
    sni_values.push_back(byte_vector{0x00, 0x00});
    for (const byte_vector& value: sni_values) {
        const byte_vector extension = make_extension(extension_server_name, value);
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (!dtls_test_send_cookie_hello(client, extension)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    }
    vector<byte_vector> alpn_values;
    alpn_values.push_back(byte_vector{0x00});
    alpn_values.push_back(byte_vector{0x00, 0x05, 0x03, 'h', '2'});
    alpn_values.push_back(byte_vector{0x00, 0x03, 0x05, 'h', '2'});
    alpn_values.push_back(byte_vector{0x00, 0x03, 0x02, 'x', 'x'});
    alpn_values.push_back(byte_vector{0x00, 0x03, 0x02, 'h', '2'});
    for (const byte_vector& value: alpn_values) {
        const byte_vector extension = make_extension(extension_alpn, value);
        const dtls_test_server_result result = run_dtls12_server(
                [&](udp_socket& client) {
                    if (!dtls_test_send_cookie_hello(client, extension)) {
                        dtls_test_send_connected(client, dtls_fatal_alert(3));
                        return;
                    }
                    dtls_test_send_connected(client, dtls_fatal_alert(2));
                },
                [](ssl_context& context) { context.set_alpn_protos({string("h2")}); });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerHonorsCipherListAndRejectsNoCommonSuiteOrMissingCertificate) {
    {
        const dtls_test_server_result result = run_dtls12_server(
                [](udp_socket& client) {
                    if (!dtls_test_send_cookie_hello(client, byte_vector())) {
                        dtls_test_send_connected(client, dtls_fatal_alert(3));
                        return;
                    }
                    dtls_test_send_connected(client, dtls_fatal_alert(2));
                },
                [](ssl_context& context) { context.set_cipher_list("ECDHE-RSA-AES256-GCM-SHA384"); });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            if (!dtls_test_send_cookie_hello(client, byte_vector(), 0, byte_vector(), byte_vector{0x00, 0x2F})) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("no common DTLS 1.2 cipher suite"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server(
                [](udp_socket& client) {
                    if (!dtls_test_send_cookie_hello(client, byte_vector())) {
                        dtls_test_send_connected(client, dtls_fatal_alert(3));
                        return;
                    }
                    dtls_test_send_connected(client, dtls_fatal_alert(2));
                },
                function<void(ssl_context&)>(), false);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("server certificate is not configured"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerRejectsUnexpectedClientFlightMessages) {
    const byte_vector certificate_body = dtls_test_certificate_body();
    ASSERT_FALSE(certificate_body.empty());
    {
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (dtls_test_reach_server_flight(client)) {
                dtls_test_send_connected(client,
                                         dtls_test_handshake_record(handshake_hello_request, 2, 2, const_byte_view()));
            }
            dtls_test_send_connected(client, dtls_fatal_alert(3));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unexpected client handshake message"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (dtls_test_reach_server_flight(client)) {
                dtls_test_send_connected(
                        client, dtls_test_handshake_record(handshake_certificate, 2, 2, certificate_body.view()));
            }
            dtls_test_send_connected(client, dtls_fatal_alert(3));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unexpected client Certificate"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerRejectsMalformedClientKeyExchange) {
    for (int variant = 0; variant < 3; ++variant) {
        const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
            if (dtls_test_reach_server_flight(client)) {
                byte_vector body;
                if (variant == 1) {
                    body.push_back(31);
                    body.resize(32, 0x55);
                } else if (variant == 2) {
                    body.push_back(32);
                    body.resize(5, 0x55);
                }
                dtls_test_send_connected(client,
                                         dtls_test_handshake_record(handshake_client_key_exchange, 2, 2, body.view()));
            }
            dtls_test_send_connected(client, dtls_fatal_alert(3));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientKeyExchange"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerRequiresClientCertificateInDtls12) {
    const dtls_test_server_result result = run_dtls12_server(
            [](udp_socket& client) {
                if (dtls_test_reach_server_flight(client)) {
                    byte_vector body;
                    body.push_back(32);
                    body.resize(33, 0x55);
                    dtls_test_send_connected(
                            client, dtls_test_handshake_record(handshake_client_key_exchange, 2, 2, body.view()));
                }
                dtls_test_send_connected(client, dtls_fatal_alert(3));
            },
            [](ssl_context& context) { context.require_client_certificate(); });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("client certificate is required"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerRejectsMalformedClientCertificateVerify) {
    const byte_vector certificate_body = dtls_test_certificate_body();
    ASSERT_FALSE(certificate_body.empty());
    byte_vector key_exchange;
    key_exchange.push_back(32);
    key_exchange.resize(33, 0x55);
    struct verify_variant {
        const char* expected;
        uint8_t type;
        byte_vector body;
    };
    vector<verify_variant> variants;
    variants.push_back({"expected client CertificateVerify", handshake_hello_request, byte_vector()});
    variants.push_back({"malformed client CertificateVerify", handshake_certificate_verify, byte_vector()});
    variants.push_back({"malformed client CertificateVerify", handshake_certificate_verify, byte_vector{0x04, 0x01}});
    variants.push_back({"malformed client CertificateVerify", handshake_certificate_verify,
                        byte_vector{0x04, 0x01, 0x00, 0x04, 0x00}});
    variants.push_back({"unsupported client CertificateVerify algorithm", handshake_certificate_verify,
                        byte_vector{0x99, 0x99, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00}});
    variants.push_back({"client CertificateVerify signature verification failed", handshake_certificate_verify,
                        byte_vector{0x04, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00}});
    for (const verify_variant& variant: variants) {
        const dtls_test_server_result result = run_dtls12_server(
                [&](udp_socket& client) {
                    if (dtls_test_reach_server_flight(client)) {
                        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_certificate, 2, 2,
                                                                                    certificate_body.view()));
                        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_key_exchange, 3, 3,
                                                                                    key_exchange.view()));
                        dtls_test_send_connected(client,
                                                 dtls_test_handshake_record(variant.type, 4, 4, variant.body.view()));
                    }
                    dtls_test_send_connected(client, dtls_fatal_alert(5));
                },
                [](ssl_context& context) {
                    context.require_client_certificate();
                    context.load_verify_locations(resource_path("test-server.crt"), path{});
                });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find(variant.expected), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ServerRejectsMalformedCookieRetries) {
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            byte_vector cookie;
            if (!dtls_test_cookie_exchange(client, dtls_test_client_hello_body(), cookie)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            dtls_test_send_connected(client,
                                     dtls_test_handshake_record(handshake_hello_request, 1, 1, const_byte_view()));
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("expected ClientHello with cookie"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            byte_vector cookie;
            if (!dtls_test_cookie_exchange(client, dtls_test_client_hello_body(), cookie)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            const byte_vector malformed{1};
            dtls_test_send_connected(client,
                                     dtls_test_handshake_record(handshake_client_hello, 1, 1, malformed.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            byte_vector cookie;
            if (!dtls_test_cookie_exchange(client, dtls_test_client_hello_body(), cookie)) {
                dtls_test_send_connected(client, dtls_fatal_alert(3));
                return;
            }
            const byte_vector retry = dtls_test_client_hello_body(byte_vector(), 0x0303, 0, cookie);
            dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 1, 1, retry.view()));
            dtls_test_send_connected(client, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported DTLS version"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
            const byte_vector wrong_cookie{0x09, 0x09, 0x09, 0x09};
            for (uint16_t sequence = 0; sequence < 4; ++sequence) {
                const byte_vector body = dtls_test_client_hello_body(byte_vector(), dtls12_version, 0,
                                                                     sequence == 0 ? byte_vector() : wrong_cookie);
                dtls_test_send_connected(
                        client, dtls_test_handshake_record(handshake_client_hello, sequence, sequence, body.view()));
            }
            dtls_test_send_connected(client, dtls_fatal_alert(5));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS cookie verification failed"), string::npos) << result.error.data();
    }
}


namespace {
    string ssl_internal_read_text(const string& relative) {
        file input;
        if (!input.open(resource_path(relative), false, file_access::read)) {
            return {};
        }
        return input.read_binary();
    }

    byte_vector ssl_internal_sni_list(const byte_vector& entries) {
        byte_vector out;
        out.push_back(static_cast<byte_t>((entries.size() >> 8) & 0xFF));
        out.push_back(static_cast<byte_t>(entries.size() & 0xFF));
        out.insert(out.end(), entries.begin(), entries.end());
        return out;
    }
} // namespace

TEST(SslInternalHelpersTest, SniHostnameAndServerNameList) {
    EXPECT_TRUE(is_valid_sni_hostname("example.com"));
    EXPECT_TRUE(is_valid_sni_hostname("example.com."));
    EXPECT_TRUE(is_valid_sni_hostname("a.b.c.d"));
    EXPECT_TRUE(is_valid_sni_hostname("1.2.3.a"));
    EXPECT_TRUE(is_valid_sni_hostname("123.45.67.abc"));
    EXPECT_FALSE(is_valid_sni_hostname(""));
    EXPECT_FALSE(is_valid_sni_hostname("."));
    EXPECT_FALSE(is_valid_sni_hostname("-bad.com"));
    EXPECT_FALSE(is_valid_sni_hostname("bad-.com"));
    EXPECT_FALSE(is_valid_sni_hostname("a..b"));
    EXPECT_FALSE(is_valid_sni_hostname("a_b.com"));
    EXPECT_FALSE(is_valid_sni_hostname("1.2.3.4"));
    EXPECT_FALSE(is_valid_sni_hostname("123.45.67.89"));
    EXPECT_FALSE(is_valid_sni_hostname((string(64, 'a') + ".com").view()));
    EXPECT_FALSE(is_valid_sni_hostname(string(256, 'a').view()));
    const string long_label = string(64, 'a');
    EXPECT_FALSE(is_valid_sni_hostname(long_label.view()));

    string hostname;
    bool present = true;
    EXPECT_FALSE(parse_sni_server_name_list(const_byte_view(), hostname, present));
    EXPECT_FALSE(present);
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{}.view(), hostname, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0, 0}.view(), hostname, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0, 5, 0, 0, 1, 'a'}.view(), hostname, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0, 1, 0}.view(), hostname, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0, 4, 0, 0, 5, 'a'}.view(), hostname, present));
    EXPECT_FALSE(parse_sni_server_name_list(byte_vector{0, 3, 0, 0, 0}.view(), hostname, present));
    byte_vector entries;
    entries.push_back(0);
    entries.push_back(0);
    entries.push_back(11);
    const char host[] = "example.com";
    entries.insert(entries.end(), host, host + 11);
    byte_vector list = ssl_internal_sni_list(entries);
    EXPECT_TRUE(parse_sni_server_name_list(list.view(), hostname, present));
    EXPECT_TRUE(present);
    EXPECT_EQ(hostname, "example.com");
    byte_vector duplicate = entries;
    duplicate.insert(duplicate.end(), entries.begin(), entries.end());
    byte_vector duplicate_list = ssl_internal_sni_list(duplicate);
    EXPECT_FALSE(parse_sni_server_name_list(duplicate_list.view(), hostname, present));
    byte_vector unknown_type;
    unknown_type.push_back(1);
    unknown_type.push_back(0);
    unknown_type.push_back(0);
    const byte_vector unknown_list = ssl_internal_sni_list(unknown_type);
    EXPECT_TRUE(parse_sni_server_name_list(unknown_list.view(), hostname, present));
    EXPECT_FALSE(present);
    byte_vector invalid_name;
    invalid_name.push_back(0);
    invalid_name.push_back(0);
    invalid_name.push_back(3);
    invalid_name.push_back('a');
    invalid_name.push_back('_');
    invalid_name.push_back('b');
    const byte_vector invalid_list = ssl_internal_sni_list(invalid_name);
    EXPECT_FALSE(parse_sni_server_name_list(invalid_list.view(), hostname, present));
}

TEST(SslInternalHelpersTest, AlpnSelectionAndPointFormats) {
    string selected;
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0, 1}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0, 1, 2, 'a'}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0, 3, 1, 'a'}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0, 3, 0, 'a', 'b'}.view(), selected));
    EXPECT_FALSE(parse_alpn_selection(byte_vector{0, 4, 2, 'a', 'b', 0}.view(), selected));
    EXPECT_TRUE(parse_alpn_selection(byte_vector{0, 2, 1, 'a'}.view(), selected));
    EXPECT_EQ(selected, "a");
    EXPECT_TRUE(parse_alpn_selection(byte_vector{0, 3, 2, 'h', '2'}.view(), selected));
    EXPECT_EQ(selected, "h2");
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(const_byte_view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{1}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{0, 0}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{2, 1, 2}.view()));
    EXPECT_FALSE(ec_point_formats_allow_uncompressed(byte_vector{1, 0, 0}.view()));
    EXPECT_TRUE(ec_point_formats_allow_uncompressed(byte_vector{2, 1, 0}.view()));
    EXPECT_TRUE(padding_extension_is_valid(const_byte_view()));
    EXPECT_TRUE(padding_extension_is_valid(byte_vector{0, 0, 0}.view()));
    EXPECT_FALSE(padding_extension_is_valid(byte_vector{0, 1}.view()));
}

TEST(SslInternalHelpersTest, CertificateAuthoritiesAndOidFilters) {
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{1}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 0}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 2, 0, 0}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 4, 0, 3, 'a'}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 4, 0, 1, 'a', 0}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 3, 0, 0, 0}.view()));
    EXPECT_FALSE(validate_certificate_authorities(byte_vector{0, 4, 0, 5, 'a', 'b'}.view()));
    EXPECT_TRUE(validate_certificate_authorities(byte_vector{0, 5, 0, 3, 'a', 'b', 'c'}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{1}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0, 5, 0, 0, 0, 0}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0, 3, 5, 'a', 'b'}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0, 2, 1, 0x2A}.view()));
    EXPECT_FALSE(validate_oid_filters(byte_vector{0, 5, 1, 0x2A, 0, 5}.view()));
    EXPECT_TRUE(validate_oid_filters(byte_vector{0, 4, 1, 0x2A, 0, 0}.view()));
}

TEST(SslInternalHelpersTest, DowngradeSentinelsAndMalformedExtensions) {
    byte_vector short_random{1, 2};
    apply_tls12_downgrade_sentinel(short_random);
    EXPECT_EQ(short_random.size(), 2u);
    EXPECT_FALSE(has_tls12_downgrade_sentinel(short_random.view()));
    EXPECT_FALSE(has_tls12_downgrade_sentinel(const_byte_view()));
    byte_vector random(32, 0x11);
    EXPECT_FALSE(has_tls12_downgrade_sentinel(random.view()));
    apply_tls12_downgrade_sentinel(random);
    EXPECT_TRUE(has_tls12_downgrade_sentinel(random.view()));
    EXPECT_EQ(random[24], 0x44);
    random[31] = static_cast<byte_t>(random[31] ^ 0x01);
    EXPECT_FALSE(has_tls12_downgrade_sentinel(random.view()));
    const_byte_view value{};
    EXPECT_FALSE(find_extension(const_byte_view(), 10, value));
    EXPECT_FALSE(find_extension(byte_vector{0}.view(), 10, value));
    EXPECT_FALSE(find_extension(byte_vector{0, 10, 0}.view(), 10, value));
    EXPECT_FALSE(find_extension(byte_vector{0, 10, 0, 5, 1, 2}.view(), 10, value));
    const byte_vector extension = make_extension(10, byte_vector{1, 2, 3});
    EXPECT_TRUE(find_extension(extension.view(), 10, value));
    EXPECT_EQ(value.size(), 3u);
    EXPECT_FALSE(find_extension(extension.view(), 11, value));
    EXPECT_TRUE(has_extension(extension.view(), 10));
    EXPECT_FALSE(has_extension(extension.view(), 11));
    EXPECT_TRUE(contains_suite(vector<tls_cipher_suite>{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256},
                               tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
    EXPECT_FALSE(contains_suite(vector<tls_cipher_suite>{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256},
                                tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384));
    EXPECT_FALSE(contains_suite(vector<tls_cipher_suite>(), tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
    EXPECT_TRUE(is_dtls_suite(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384));
    EXPECT_FALSE(is_dtls_suite(tls_cipher_suite::tls_aes_128_gcm_sha256));
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384), tls_hash::sha384);
    EXPECT_EQ(hash_for_suite(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256), tls_hash::sha256);
}

TEST(SslInternalHelpersTest, SignatureSchemeTables) {
    EXPECT_EQ(*signature_from_code(0x0401), signature_algorithm::rsa_pkcs1_sha256);
    EXPECT_EQ(*signature_from_code(0x0501), signature_algorithm::rsa_pkcs1_sha384);
    EXPECT_EQ(*signature_from_code(0x0601), signature_algorithm::rsa_pkcs1_sha512);
    EXPECT_EQ(*signature_from_code(0x0403), signature_algorithm::ecdsa_secp256r1_sha256);
    EXPECT_EQ(*signature_from_code(0x0503), signature_algorithm::ecdsa_secp384r1_sha384);
    EXPECT_EQ(*signature_from_code(0x0603), signature_algorithm::ecdsa_secp521r1_sha512);
    EXPECT_EQ(*signature_from_code(0x0804), signature_algorithm::rsa_pss_rsae_sha256);
    EXPECT_EQ(*signature_from_code(0x0805), signature_algorithm::rsa_pss_rsae_sha384);
    EXPECT_EQ(*signature_from_code(0x0806), signature_algorithm::rsa_pss_rsae_sha512);
    EXPECT_EQ(*signature_from_code(0x0807), signature_algorithm::ed25519);
    EXPECT_FALSE(signature_from_code(0x0000).has_value());
    vector<uint16_t> schemes;
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0, 0}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0, 1, 0}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0, 3, 0, 1}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0, 4, 0, 1}.view(), schemes));
    EXPECT_FALSE(parse_signature_algorithms_extension(byte_vector{0, 4, 0, 1, 0, 1}.view(), schemes));
    EXPECT_TRUE(parse_signature_algorithms_extension(byte_vector{0, 4, 0, 1, 0, 2}.view(), schemes));
    ASSERT_EQ(schemes.size(), 2u);
    EXPECT_EQ(schemes[0], 0x0001);
    EXPECT_EQ(schemes[1], 0x0002);
    EXPECT_TRUE(contains_signature_scheme(schemes, 0x0002));
    EXPECT_FALSE(contains_signature_scheme(schemes, 0x0003));
}

TEST(SslInternalHelpersTest, SignatureSchemeKeyCompatibility) {
    const string rsa_pem = ssl_internal_read_text("test-server.key");
    const optional<private_key> rsa = private_key::parse_pem(rsa_pem.view());
    ASSERT_TRUE(rsa.has_value());
    EXPECT_EQ(preferred_signature_code(*rsa), 0x0804);
    EXPECT_EQ(preferred_tls12_signature_code(*rsa), 0x0401);
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0804, false));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0806, true));
    EXPECT_TRUE(signature_scheme_matches_key(*rsa, 0x0401, false));
    EXPECT_FALSE(signature_scheme_matches_key(*rsa, 0x0401, true));
    EXPECT_FALSE(signature_scheme_matches_key(*rsa, 0x0403, false));
    const string p256_pem = ssl_internal_read_text("crypto/ecc-dtls/server-ec.key");
    const optional<private_key> p256 = private_key::parse_pem(p256_pem.view());
    ASSERT_TRUE(p256.has_value());
    EXPECT_EQ(preferred_signature_code(*p256), 0x0403);
    EXPECT_EQ(preferred_tls12_signature_code(*p256), 0x0403);
    EXPECT_TRUE(signature_scheme_matches_key(*p256, 0x0403, true));
    EXPECT_FALSE(signature_scheme_matches_key(*p256, 0x0503, true));
    EXPECT_FALSE(signature_scheme_matches_key(*p256, 0x0804, false));
    const string p384_pem = ssl_internal_read_text("crypto/ecc-dtls/server-ec384.key");
    const optional<private_key> p384 = private_key::parse_pem(p384_pem.view());
    ASSERT_TRUE(p384.has_value());
    EXPECT_EQ(preferred_signature_code(*p384), 0x0503);
    EXPECT_EQ(preferred_tls12_signature_code(*p384), 0x0503);
    EXPECT_TRUE(signature_scheme_matches_key(*p384, 0x0503, true));
    EXPECT_FALSE(signature_scheme_matches_key(*p384, 0x0403, false));
    const optional<x509_cert> certificate = x509_cert::parse_pem(ssl_internal_read_text("test-server.crt").view());
    ASSERT_TRUE(certificate.has_value());
    vector<x509_cert> chain;
    chain.push_back(*certificate);
    vector<uint16_t> empty_schemes;
    const vector<x509_cert> empty_chain;
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(empty_chain, empty_schemes));
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(chain, empty_schemes));
    const optional<signature_algorithm> certificate_algorithm = certificate->certificate_signature_algorithm();
    ASSERT_TRUE(certificate_algorithm.has_value());
    vector<uint16_t> matching;
    matching.push_back(static_cast<uint16_t>(*certificate_algorithm));
    EXPECT_TRUE(certificate_chain_supports_signature_schemes(chain, matching));
    vector<uint16_t> unrelated;
    unrelated.push_back(0x0000);
    EXPECT_FALSE(certificate_chain_supports_signature_schemes(chain, unrelated));
}

TEST(SslInternalHelpersTest, StatusRequestAndCertificateStatusParsing) {
    bool requested = true;
    EXPECT_FALSE(parse_status_request_client_extension(const_byte_view(), requested));
    EXPECT_FALSE(requested);
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{1}.view(), requested));
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{1, 0, 5, 1}.view(), requested));
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{1, 0, 0, 0, 5, 1}.view(), requested));
    EXPECT_FALSE(parse_status_request_client_extension(byte_vector{1, 0, 0, 0, 0, 9}.view(), requested));
    EXPECT_TRUE(parse_status_request_client_extension(byte_vector{1, 0, 0, 0, 0}.view(), requested));
    EXPECT_TRUE(requested);
    EXPECT_TRUE(parse_status_request_client_extension(byte_vector{2, 0, 0, 0, 0}.view(), requested));
    EXPECT_FALSE(requested);
    const_byte_view response{};
    EXPECT_FALSE(parse_certificate_status(const_byte_view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{2, 0, 0, 1, 0xAA}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{1}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{1, 0, 0}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{1, 0, 0, 4, 1}.view(), response));
    EXPECT_FALSE(parse_certificate_status(byte_vector{1, 0, 0, 1, 0xAA, 0xBB}.view(), response));
    const byte_vector one_byte_status{1, 0, 0, 1, 0xAA};
    EXPECT_TRUE(parse_certificate_status(one_byte_status.view(), response));
    EXPECT_EQ(response.size(), 1u);
    EXPECT_EQ(response[0], 0xAA);
    const byte_vector body = make_certificate_status_body(byte_vector{1, 2, 3}.view());
    EXPECT_TRUE(parse_certificate_status(body.view(), response));
    EXPECT_EQ(response.size(), 3u);
    const byte_vector content = make_certificate_verify_content("server", byte_vector(32, 0x22).view());
    ASSERT_EQ(content.size(), 64u + 10u + 6u + 17u + 1u + 32u);
    EXPECT_EQ(content[64], 'T');
    EXPECT_EQ(content[content.size() - 1], 0x22);
}


TEST(DtlsHandshakeTest, ClientRejectsMalformedCertificateMessages) {
    struct certificate_variant {
        const char* expected;
        byte_vector body;
    };
    vector<certificate_variant> variants;
    variants.push_back({"malformed DTLS Certificate message", byte_vector()});
    variants.push_back({"malformed DTLS Certificate message", byte_vector{0, 0, 5, 1}});
    variants.push_back({"malformed DTLS certificate list", byte_vector{0, 0, 2, 0, 0}});
    variants.push_back({"malformed DTLS certificate list", byte_vector{0, 0, 8, 0, 0, 10, 1, 2, 3, 4, 5}});
    variants.push_back({"failed to parse peer certificate", byte_vector{0, 0, 7, 0, 0, 4, 1, 2, 3, 4}});
    variants.push_back({"peer certificate list is empty", byte_vector{0, 0, 0}});
    for (const certificate_variant& variant: variants) {
        SCOPED_TRACE(variant.expected);
        const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls_server_hello(0, 0, 0));
            send_dtls(server, peer, dtls_test_handshake_record(handshake_certificate, 1, 1, variant.body.view()));
            send_dtls(server, peer, dtls_fatal_alert(2));
        });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(variant.expected), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, ClientRejectsMalformedHelloVerifyRequestFields) {
    const dtls_client_result missing_length = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        const byte_vector body{0xFE, 0xFD};
        send_dtls(server, peer,
                  dtls_record_of(tls_content_type::handshake, 0,
                                 dtls_serialize_handshake(handshake_hello_verify_request, 0, body.view())));
    });
    EXPECT_FALSE(missing_length.established);
    EXPECT_NE(missing_length.error.find("malformed HelloVerifyRequest"), string::npos) << missing_length.error.data();
    const dtls_client_result truncated_cookie = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        const byte_vector body{0xFE, 0xFD, 3, 1};
        send_dtls(server, peer,
                  dtls_record_of(tls_content_type::handshake, 0,
                                 dtls_serialize_handshake(handshake_hello_verify_request, 0, body.view())));
    });
    EXPECT_FALSE(truncated_cookie.established);
    EXPECT_NE(truncated_cookie.error.find("malformed HelloVerifyRequest"), string::npos)
            << truncated_cookie.error.data();
    const dtls_client_result zero_cookie = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        const byte_vector body{0xFE, 0xFD, 0};
        send_dtls(server, peer,
                  dtls_record_of(tls_content_type::handshake, 0,
                                 dtls_serialize_handshake(handshake_hello_verify_request, 0, body.view())));
    });
    EXPECT_FALSE(zero_cookie.established);
    EXPECT_NE(zero_cookie.error.find("malformed HelloVerifyRequest"), string::npos) << zero_cookie.error.data();
    const dtls_client_result dtls10 = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, dtls10_version, byte_vector{1, 2, 3, 4}));
        send_dtls(server, peer, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(dtls10.established);
    EXPECT_NE(dtls10.error.find("fatal DTLS alert"), string::npos) << dtls10.error.data();
}

TEST(DtlsHandshakeTest, ClientHandlesDuplicateHelloVerifyAndServerHello) {
    const byte_vector cookie{1, 2, 3, 4};
    const dtls_client_result duplicate_hvr = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, dtls12_version, cookie));
        byte_vector buffer(65535);
        try {
            server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        } catch (...) {
        }
        send_dtls(server, peer, dtls_hello_verify_request(1, 0, dtls12_version, cookie));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(duplicate_hvr.established);
    EXPECT_NE(duplicate_hvr.error.find("fatal DTLS alert"), string::npos) << duplicate_hvr.error.data();

    const dtls_client_result duplicate_sh = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_server_hello(0, 0, 0));
        send_dtls(server, peer, dtls_server_hello(1, 0, 0));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(duplicate_sh.established);
    EXPECT_NE(duplicate_sh.error.find("fatal DTLS alert"), string::npos) << duplicate_sh.error.data();
}

TEST(DtlsHandshakeTest, ClientRearmsFlightAfterHelloRequestDuringCookieFlight) {
    const byte_vector cookie{1, 2, 3, 4};
    const dtls_client_result result = run_dtls12_client([&](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, dtls_hello_verify_request(0, 0, dtls12_version, cookie));
        byte_vector buffer(65535);
        try {
            server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        } catch (...) {
        }
        send_dtls(server, peer, dtls_hello_request(1, 1));
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ClientRetransmitsFlightAfterTimeout) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        byte_vector buffer(65535);
        try {
            server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
        } catch (...) {
        }
        this_thread::sleep_for(milliseconds(1200));
        send_dtls(server, peer, dtls_fatal_alert(0));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12StreamHandlesInvalidArgumentsAndLargeWrites) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls12_session session;
    ASSERT_TRUE(session.start());
    ASSERT_TRUE(session.handshake());
    ASSERT_TRUE(session.server_ok) << session.server_error.data();
    char small[4] = {1, 2, 3, 4};
    EXPECT_EQ(session.client_stream->read(nullptr, 4), -1);
    EXPECT_EQ(session.client_stream->read(small, 0), 0);
    EXPECT_EQ(session.client_stream->write(nullptr, 4), -1);
    EXPECT_EQ(session.client_stream->write(small, 0), 0);
    byte_vector large(20000, 0x5A);
    EXPECT_EQ(session.client_stream->write(large.data(), large.size()), static_cast<ssize_t>(large.size()));
    session.client_stream->shutdown();
    session.client_stream->shutdown();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls12StreamClosedDescriptorErrors) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    {
        dtls12_session session;
        ASSERT_TRUE(session.start());
        ASSERT_TRUE(session.handshake());
        ASSERT_TRUE(session.server_ok) << session.server_error.data();
        session.client_socket.close();
        char byte = 0;
        EXPECT_EQ(session.client_stream->read(&byte, 1), -1);
        EXPECT_NE(session.client_stream->last_error().find("select failed"), string::npos)
                << session.client_stream->last_error().data();
        session.finish();
    }
    {
        dtls12_session session;
        ASSERT_TRUE(session.start());
        ASSERT_TRUE(session.handshake());
        ASSERT_TRUE(session.server_ok) << session.server_error.data();
        session.client_socket.close();
        const char byte = 'x';
        EXPECT_EQ(session.client_stream->write(&byte, 1), -1);
        EXPECT_NE(session.client_stream->last_error().find("send failed"), string::npos)
                << session.client_stream->last_error().data();
        session.finish();
    }
    {
        ssl_context client_context(ssl_method::dtls_client);
        client_context.set_verify_mode(ssl_verify::none);
        udp_socket socket;
        socket.open(ip_family::inet4);
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        socket.close();
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find("send failed"), string::npos) << stream.last_error().data();
        stream.close();
    }
    {
        ssl_context server_context(ssl_method::dtls_server);
        ASSERT_TRUE(
                server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        udp_socket socket;
        socket.open(ip_family::inet4);
        ssl_stream stream(server_context);
        stream.set_fd(socket.native_handle());
        socket.close();
        EXPECT_THROW(stream.accept(), ssl_exception);
        EXPECT_NE(stream.last_error().find("select failed"), string::npos) << stream.last_error().data();
        stream.close();
    }
}

TEST(DtlsHandshakeTest, ServerRejectsNonClientHelloFirstMessage) {
    const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_hello_request, 0, 0, const_byte_view()));
        dtls_test_send_connected(client, dtls_fatal_alert(1));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("expected ClientHello"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerHandshakeWithEcdsaCertificate) {
    if (!resource_path("crypto/ecc-dtls/server-ec.crt").exists() ||
        !resource_path("crypto/ecc-dtls/server-ec.key").exists()) {
        GTEST_SKIP() << "ECDSA DTLS fixtures are missing";
    }
    bool loaded = false;
    const dtls_test_server_result result = run_dtls12_server(
            [](udp_socket& client) {
                if (!dtls_test_send_cookie_hello(client, byte_vector(), 0, byte_vector(),
                                                 byte_vector{0xC0, 0x2B, 0xC0, 0x2C})) {
                    dtls_test_send_connected(client, dtls_fatal_alert(3));
                    return;
                }
                dtls_test_send_connected(client, dtls_fatal_alert(2));
            },
            [&](ssl_context& context) {
                loaded = context.load_certificate(resource_path("crypto/ecc-dtls/server-ec.crt"),
                                                  resource_path("crypto/ecc-dtls/server-ec.key"));
            });
    EXPECT_TRUE(loaded);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerRequestsClientCertificateWhenOnlyVerifyPeerIsSet) {
    const dtls_test_server_result result = run_dtls12_server(
            [](udp_socket& client) {
                if (!dtls_test_send_cookie_hello(client, byte_vector())) {
                    dtls_test_send_connected(client, dtls_fatal_alert(3));
                    return;
                }
                dtls_test_send_connected(client, dtls_fatal_alert(2));
            },
            [](ssl_context& context) { context.set_verify_mode(ssl_verify::peer); });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerRejectsSameSizeWrongCookie) {
    const dtls_test_server_result result = run_dtls12_server([](udp_socket& client) {
        byte_vector cookie;
        if (!dtls_test_cookie_exchange(client, dtls_test_client_hello_body(), cookie)) {
            dtls_test_send_connected(client, dtls_fatal_alert(3));
            return;
        }
        byte_vector wrong = cookie;
        wrong[0] = static_cast<byte_t>(wrong[0] ^ 0xFF);
        const byte_vector retry = dtls_test_client_hello_body(byte_vector(), dtls12_version, 0, wrong);
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 1, 1, retry.view()));
        dtls_test_send_connected(client, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, ServerAlpnConfiguredWithoutAlpnExtension) {
    const dtls_test_server_result result = run_dtls12_server(
            [](udp_socket& client) {
                if (!dtls_test_send_cookie_hello(client, byte_vector())) {
                    dtls_test_send_connected(client, dtls_fatal_alert(3));
                    return;
                }
                dtls_test_send_connected(client, dtls_fatal_alert(2));
            },
            [](ssl_context& context) { context.set_alpn_protos({string("h2")}); });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12ReadFailsOnFatalAlertAfterHandshake) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls12_session session;
    ASSERT_TRUE(session.start());
    ASSERT_TRUE(session.handshake());
    ASSERT_TRUE(session.server_ok) << session.server_error.data();
    const byte_vector alert = dtls_record_of(tls_content_type::alert, 100, byte_vector{2, 40});
    ASSERT_EQ(session.server_socket.send(
                      memory_view<const char>(reinterpret_cast<const char*>(alert.data()), alert.size())),
              static_cast<ssize_t>(alert.size()));
    char buffer[8] = {};
    EXPECT_EQ(session.client_stream->read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(session.client_stream->last_error().find("fatal DTLS alert"), string::npos)
            << session.client_stream->last_error().data();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsMalformedClientHelloVariants) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector random(32, 0x11);
    const byte_vector valid_extensions = dtls13_test_extensions(false, byte_vector(), false);
    {
        const byte_vector body = dtls13_test_client_hello_body(random, byte_vector(), byte_vector());
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, body));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 was not offered"), string::npos) << result.error.data();
    }
    {
        const byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC});
        const byte_vector body = dtls13_test_client_hello_body(random, byte_vector(), extensions);
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, body));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("failed to compute the DTLS 1.3 cookie"), string::npos) << result.error.data();
    }
    const auto first_cookie = [&](udp_socket& client, byte_vector& cookie) -> bool {
        const byte_vector first = dtls13_test_client_hello_body(random, byte_vector(), valid_extensions);
        dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, first));
        byte_vector response;
        if (!dtls_test_receive(client, response, 1500)) {
            return false;
        }
        return extract_dtls13_hrr_cookie(response, cookie);
    };
    {
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            byte_vector cookie;
            if (!first_cookie(client, cookie)) {
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, byte_vector{1}));
                return;
            }
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, byte_vector{1}));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            byte_vector cookie;
            if (!first_cookie(client, cookie)) {
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, byte_vector{1}));
                return;
            }
            byte_vector wrong = cookie;
            if (wrong.empty()) {
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, byte_vector{1}));
                return;
            }
            wrong[0] = static_cast<byte_t>(wrong[0] ^ 0xFF);
            const byte_vector extensions = dtls13_test_extensions(false, byte_vector(), false);
            const byte_vector retry = dtls13_test_client_hello_body(random, wrong, extensions);
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, retry));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 cookie verification failed"), string::npos) << result.error.data();
    }
    {
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            byte_vector cookie;
            if (!first_cookie(client, cookie)) {
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, byte_vector{1}));
                return;
            }
            byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC});
            const byte_vector retry = dtls13_test_client_hello_body(random, cookie, extensions);
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, retry));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported client key share"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsSecondHelloRetryRequestAndAbruptServerFlight) {
    const dtls_client_result second_hrr = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC});
        byte_vector cookie_data;
        byte_writer cookie_writer(cookie_data);
        cookie_writer.write_be16(4);
        cookie_writer.write_bytes(byte_vector{1, 2, 3, 4});
        const byte_vector cookie_extension = make_extension(extension_cookie, cookie_data);
        extensions.insert(extensions.end(), cookie_extension.begin(), cookie_extension.end());
        const byte_vector hrr = dtls13_hrr_body(0x1301, extensions);
        send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, hrr));
        send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 1, hrr, 0, 1));
    });
    EXPECT_FALSE(second_hrr.established);
    EXPECT_NE(second_hrr.error.find("unexpected second HelloRetryRequest"), string::npos) << second_hrr.error.data();

    const dtls_client_result abrupt = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
        byte_vector share_data;
        byte_writer share_writer(share_data);
        share_writer.write_be16(0x001D);
        share_writer.write_be16(32);
        share_writer.write_bytes(byte_vector(32, 0x22));
        const byte_vector key_share = make_extension(extension_key_share, share_data);
        extensions.insert(extensions.end(), key_share.begin(), key_share.end());
        const byte_vector body = dtls13_server_hello_body(0x1301, extensions);
        send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        send_dtls(server, peer, dtls13_plain_alert(2, 40));
    });
    EXPECT_FALSE(abrupt.established);
    EXPECT_NE(abrupt.error.find("fatal DTLS 1.3 alert"), string::npos) << abrupt.error.data();

    const dtls_client_result unoffered =
            run_dtls13_client_with([](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                                   function<void(ssl_stream&)>(),
                                   [](udp_socket& server, const ip_address& peer, const byte_vector&) {
                                       const byte_vector body = dtls13_server_hello_body(0x1302, byte_vector());
                                       send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
                                   });
    EXPECT_FALSE(unoffered.established);
    EXPECT_NE(unoffered.error.find("did not offer"), string::npos) << unoffered.error.data();
}

TEST(DtlsHandshakeTest, Dtls13ServerHandshakeWithEcdsaCertificate) {
    if (!resource_path("crypto/ecc-dtls/server-ec.crt").exists() ||
        !resource_path("crypto/ecc-dtls/server-ec.key").exists()) {
        GTEST_SKIP() << "ECDSA DTLS fixtures are missing";
    }
    dtls13_options options;
    options.server_certificate = "crypto/ecc-dtls/server-ec.crt";
    options.server_key = "crypto/ecc-dtls/server-ec.key";
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    const string error = session.client_stream->last_error();
    EXPECT_TRUE(connected) << error.data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (connected && session.server_ok) {
        const char message[] = "ecdsa13";
        EXPECT_EQ(session.client_stream->write(message, 7), 7);
        char buffer[16] = {};
        EXPECT_EQ(session.server_stream->read(buffer, sizeof(buffer)), 7);
        EXPECT_EQ(memcmp(buffer, message, 7), 0);
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13EarlyDataAcceptedOnResumedSession) {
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

    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.enable_early_data();
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ssl_context client_context(ssl_method::dtls_client);
    client_context.set_max_version(tls_version::tls_1_3);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_early_data();

    bool first_server_ok = false;
    bool second_server_ok = false;
    bool second_reused = false;
    bool third_server_ok = false;
    bool third_reused = false;
    bool fourth_server_ok = false;
    bool fourth_reused = false;
    string server_error;
    thread server_thread([&]() {
        ssl_stream first(server_context);
        first.set_fd(server_socket.native_handle());
        try {
            first.accept();
            first_server_ok = true;
        } catch (...) {
            server_error = first.last_error();
        }
        first.close();
        if (!first_server_ok) {
            return;
        }
        ssl_stream second(server_context);
        second.set_fd(server_socket.native_handle());
        try {
            second.accept();
            second_reused = second.session_reused();
            second_server_ok = true;
        } catch (...) {
            server_error = second.last_error();
        }
        second.close();
        if (!second_server_ok) {
            return;
        }
        ssl_stream third(server_context);
        third.set_fd(server_socket.native_handle());
        try {
            third.accept();
            third_reused = third.session_reused();
            third_server_ok = true;
        } catch (...) {
            server_error = third.last_error();
        }
        third.close();
        if (!third_server_ok) {
            return;
        }
        ssl_stream fourth(server_context);
        fourth.set_fd(server_socket.native_handle());
        try {
            fourth.accept();
            fourth_reused = fourth.session_reused();
            fourth_server_ok = true;
        } catch (...) {
            server_error = fourth.last_error();
        }
        fourth.close();
    });

    shared_ptr<tls_session> session;
    {
        ssl_stream client(client_context);
        client.set_fd(client_socket.native_handle());
        ASSERT_TRUE(client.connect()) << client.last_error().data();
        session = client.session();
        ASSERT_TRUE(session != nullptr);
        ASSERT_TRUE(session->resumable());
        client.close();
    }
    bool early_data_accepted = false;
    shared_ptr<tls_session> second_session;
    {
        ssl_stream client(client_context);
        client.set_fd(client_socket.native_handle());
        client.set_session(session);
        ASSERT_TRUE(client.write_early_data("early", 5));
        const bool connected = client.connect();
        const string error = client.last_error();
        early_data_accepted = client.early_data_accepted();
        EXPECT_TRUE(connected) << error.data();
        EXPECT_TRUE(client.session_reused());
        second_session = client.session();
        ASSERT_TRUE(second_session != nullptr);
        client.close();
    }
    bool replay_early_data_accepted = true;
    {
        ssl_stream client(client_context);
        client.set_fd(client_socket.native_handle());
        client.set_session(session);
        ASSERT_TRUE(client.write_early_data("early", 5));
        const bool connected = client.connect();
        const string error = client.last_error();
        replay_early_data_accepted = client.early_data_accepted();
        EXPECT_TRUE(connected) << error.data();
        EXPECT_TRUE(client.session_reused());
        client.close();
    }
    const optional<tls_session> aged =
            tls_session::create(tls_version::tls_1_3, second_session->cipher_suite(), second_session->id(),
                                second_session->secret(), second_session->ticket(), second_session->created(),
                                seconds(300), false, second_session->age_add() + milliseconds(600000));
    ASSERT_TRUE(aged.has_value());
    bool aged_early_data_accepted = true;
    {
        ssl_stream client(client_context);
        client.set_fd(client_socket.native_handle());
        client.set_session(make_shared<tls_session>(*aged));
        ASSERT_TRUE(client.write_early_data("early", 5));
        const bool connected = client.connect();
        const string error = client.last_error();
        aged_early_data_accepted = client.early_data_accepted();
        EXPECT_TRUE(connected) << error.data();
        EXPECT_TRUE(client.session_reused());
        client.close();
    }
    server_thread.join();
    EXPECT_TRUE(first_server_ok) << server_error.data();
    EXPECT_TRUE(second_server_ok) << server_error.data();
    EXPECT_TRUE(third_server_ok) << server_error.data();
    EXPECT_TRUE(fourth_server_ok) << server_error.data();
    EXPECT_TRUE(second_reused);
    EXPECT_TRUE(third_reused);
    EXPECT_TRUE(fourth_reused);
    EXPECT_TRUE(early_data_accepted);
    EXPECT_FALSE(replay_early_data_accepted);
    EXPECT_FALSE(aged_early_data_accepted);
}

TEST(DtlsHandshakeTest, Dtls13ServerHandshakeWithP384Certificate) {
    if (!resource_path("crypto/ecc-dtls/server-ec384.crt").exists() ||
        !resource_path("crypto/ecc-dtls/server-ec384.key").exists()) {
        GTEST_SKIP() << "P-384 DTLS fixtures are missing";
    }
    dtls13_options options;
    options.server_certificate = "crypto/ecc-dtls/server-ec384.crt";
    options.server_key = "crypto/ecc-dtls/server-ec384.key";
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    EXPECT_TRUE(connected) << session.client_stream->last_error().data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13MutualAuthenticationWithEcdsaClientCertificate) {
    if (!resource_path("crypto/ecc-dtls/ca.crt").exists() || !resource_path("crypto/ecc-dtls/client-ec.crt").exists() ||
        !resource_path("crypto/ecc-dtls/client-ec.key").exists()) {
        GTEST_SKIP() << "ECDSA client DTLS fixtures are missing";
    }
    dtls13_options options;
    options.require_client_certificate = true;
    options.client_certificate = true;
    options.server_certificate = "crypto/ecc-dtls/server-ec.crt";
    options.server_key = "crypto/ecc-dtls/server-ec.key";
    options.client_certificate_file = "crypto/ecc-dtls/client-ec.crt";
    options.client_key_file = "crypto/ecc-dtls/client-ec.key";
    options.client_trust_file = "crypto/ecc-dtls/ca.crt";
    options.revocation_policy = ssl_revocation_policy::strict;
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    EXPECT_TRUE(connected) << session.client_stream->last_error().data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (connected && session.server_ok) {
        EXPECT_TRUE(session.server_stream->peer_certificate().is_valid());
        EXPECT_TRUE(session.client_stream->peer_certificate().is_valid());
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13MutualAuthenticationRejectsUntrustedClientCertificate) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_options options;
    options.require_client_certificate = true;
    options.trust_client = false;
    options.client_certificate = true;
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    static_cast<void>(connected);
    EXPECT_FALSE(session.server_ok);
    EXPECT_NE(session.server_error.find("verification"), string::npos) << session.server_error.data();
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13ClientSkipsIncompatibleResumptionSessions) {
    const byte_vector secret(48, 0x5A);
    const byte_vector ticket(16, 0x33);
    const auto server_fatal = [](udp_socket& server, const ip_address& peer, const byte_vector&) {
        send_dtls(server, peer, dtls13_plain_alert(2, 40));
    };
    {
        const optional<tls_session> tls12 =
                tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                    const_byte_view(), secret.view(), ticket.view(), system_clock::now(), seconds(300));
        ASSERT_TRUE(tls12.has_value());
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(),
                [&](ssl_stream& stream) { stream.set_session(make_shared<tls_session>(*tls12)); }, server_fatal);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        const optional<tls_session> wrong_suite =
                tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384, const_byte_view(),
                                    secret.view(), ticket.view(), system_clock::now(), seconds(300));
        ASSERT_TRUE(wrong_suite.has_value());
        const dtls_client_result result = run_dtls13_client_with(
                [](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                [&](ssl_stream& stream) { stream.set_session(make_shared<tls_session>(*wrong_suite)); }, server_fatal);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        const shared_ptr<tls_session> invalid = make_shared<tls_session>();
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(invalid); }, server_fatal);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsTruncatedServerHelloAndHelloRetryFields) {
    const auto run_body = [](const byte_vector& body) {
        return run_dtls13_client([&](udp_socket& server, const ip_address& peer) {
            send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
        });
    };
    const auto ordinary_body = [&](const byte_vector& tail) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(byte_vector(32, 0x51));
        writer.write_bytes(tail);
        return body;
    };
    const auto hrr_body = [&](const byte_vector& tail) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(hello_retry_random);
        writer.write_bytes(tail);
        return body;
    };
    const byte_vector truncated_session = byte_vector{5, 1, 2};
    const byte_vector missing_cipher = byte_vector{0, 1};
    const byte_vector missing_compression = byte_vector{0, 0x13, 0x01};
    const byte_vector truncated_extensions = byte_vector{0x00, 0x13, 0x01, 0x00, 0x00, 0x05, 0x00, 0x01};
    for (const byte_vector& tail: {truncated_session, missing_cipher, missing_compression, truncated_extensions}) {
        const dtls_client_result ordinary = run_body(ordinary_body(tail));
        EXPECT_FALSE(ordinary.established);
        EXPECT_NE(ordinary.error.find("malformed ServerHello"), string::npos) << ordinary.error.data();
        const dtls_client_result hrr = run_body(hrr_body(tail));
        EXPECT_FALSE(hrr.established);
        EXPECT_NE(hrr.error.find("malformed HelloRetryRequest"), string::npos) << hrr.error.data();
    }
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsHandshakeWithoutCertificate) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector random(32, 0x11);
    const byte_vector extensions = dtls13_test_extensions(false, byte_vector(), false);
    const dtls_test_server_result result = run_dtls13_server(
            [&](udp_socket& client) {
                const byte_vector first = dtls13_test_client_hello_body(random, byte_vector(), extensions);
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, first));
                byte_vector response;
                byte_vector cookie;
                if (!dtls_test_receive(client, response, 1500) || !extract_dtls13_hrr_cookie(response, cookie)) {
                    return;
                }
                const byte_vector retry = dtls13_test_client_hello_body(random, cookie, extensions);
                dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 1, retry));
            },
            function<void(ssl_context&)>(), false);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("server certificate is not configured"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsTruncatedClientHelloFieldsAndMalformedPskAge) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const byte_vector random(32, 0x11);
    const auto truncated = [&](const byte_vector& tail) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(random);
        writer.write_bytes(tail);
        return body;
    };
    const byte_vector session_cases[] = {
            truncated(byte_vector{5, 1, 2}),
            truncated(byte_vector{0, 5, 1, 2}),
            truncated(byte_vector{0, 5, 1, 2, 3, 4, 5}),
    };
    for (const byte_vector& body: session_cases) {
        const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
            dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, body));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    byte_vector malformed_psk;
    {
        byte_writer writer(malformed_psk);
        writer.write_be16(3);
        writer.write_bytes(byte_vector{0x00, 0x01, 0xAA});
        writer.write_be16(2);
        writer.write_u8(1);
        writer.write_u8(0);
    }
    byte_vector extensions = dtls13_test_extensions(false, byte_vector(), false);
    const byte_vector psk_extension = make_extension(extension_pre_shared_key, malformed_psk);
    extensions.insert(extensions.end(), psk_extension.begin(), psk_extension.end());
    const byte_vector body = dtls13_test_client_hello_body(random, byte_vector(), extensions);
    const dtls_test_server_result result = run_dtls13_server([&](udp_socket& client) {
        dtls_test_send_connected(client, dtls13_plain_handshake(handshake_client_hello, 0, body));
        dtls_test_send_connected(client, dtls13_plain_alert(2, 40));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12ServerAcceptsCookieInInitialClientHello) {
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
    ssl_context server_context(ssl_method::dtls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));

    byte_vector cookie;
    const byte_vector hello = dtls_test_client_hello_body();
    {
        ssl_stream server_stream(server_context);
        server_stream.set_fd(server_socket.native_handle());
        thread worker([&]() {
            try {
                server_stream.accept();
            } catch (...) {
            }
        });
        dtls_test_send_connected(client_socket, dtls_test_handshake_record(handshake_client_hello, 0, 0, hello.view()));
        byte_vector response;
        ASSERT_TRUE(dtls_test_receive(client_socket, response, 1500));
        ASSERT_TRUE(dtls_test_extract_cookie(response, cookie));
        ASSERT_FALSE(cookie.empty());
        dtls_test_send_connected(client_socket, dtls_fatal_alert(1));
        worker.join();
        server_stream.close();
    }
    string server_error;
    {
        ssl_stream server_stream(server_context);
        server_stream.set_fd(server_socket.native_handle());
        thread worker([&]() {
            try {
                server_stream.accept();
            } catch (...) {
                server_error = server_stream.last_error();
            }
        });
        const byte_vector retry = dtls_test_client_hello_body(byte_vector(), dtls12_version, 0, cookie);
        dtls_test_send_connected(client_socket, dtls_test_handshake_record(handshake_client_hello, 0, 0, retry.view()));
        dtls_test_send_connected(client_socket, dtls_fatal_alert(1));
        worker.join();
        server_stream.close();
    }
    EXPECT_NE(server_error.find("fatal DTLS alert"), string::npos) << server_error.data();
    EXPECT_EQ(server_error.find("expected ClientHello with cookie"), string::npos) << server_error.data();
}

TEST(DtlsHandshakeTest, Dtls12ServerRejectsSameSizeWrongCookieInInitialHello) {
    const byte_vector wrong_cookie(32, 0x00);
    bool got_hello_verify = false;
    const dtls_test_server_result result = run_dtls12_server([&](udp_socket& client) {
        const byte_vector body = dtls_test_client_hello_body(byte_vector(), dtls12_version, 0, wrong_cookie);
        dtls_test_send_connected(client, dtls_test_handshake_record(handshake_client_hello, 0, 0, body.view()));
        byte_vector response;
        byte_vector cookie;
        got_hello_verify = dtls_test_receive(client, response, 1500) && dtls_test_extract_cookie(response, cookie);
        dtls_test_send_connected(client, dtls_fatal_alert(1));
    });
    EXPECT_TRUE(got_hello_verify);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12ClientSkipsZeroLengthDatagram) {
    udp_socket server;
    udp_socket client;
    server.open(ip_family::inet4);
    client.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    server.bind(*bind_address);
    client.bind(*bind_address);
    const auto server_endpoint = server.local_endpoint();
    const auto client_endpoint = client.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    ASSERT_TRUE(client_endpoint.has_value());
    server.connect(*client_endpoint);
    client.connect(*server_endpoint);
    ssl_context context(ssl_method::dtls_client);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    stream.set_fd(client.native_handle());
    thread server_thread([&]() {
        byte_vector buffer(65535);
        try {
            if (server.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size())) <= 0) {
                return;
            }
            const char nothing = 0;
            (void) server.send(memory_view<const char>(&nothing, 0));
            const byte_vector alert = dtls_fatal_alert(1);
            (void) server.send(memory_view<const char>(reinterpret_cast<const char*>(alert.data()), alert.size()));
        } catch (...) {
        }
    });
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS alert"), string::npos) << error.data();
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls13ClientSkipsZeroLengthDatagram) {
    udp_socket server;
    udp_socket client;
    server.open(ip_family::inet4);
    client.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    server.bind(*bind_address);
    client.bind(*bind_address);
    const auto server_endpoint = server.local_endpoint();
    const auto client_endpoint = client.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    ASSERT_TRUE(client_endpoint.has_value());
    server.connect(*client_endpoint);
    client.connect(*server_endpoint);
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    stream.set_fd(client.native_handle());
    thread server_thread([&]() {
        byte_vector buffer(65535);
        try {
            if (server.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size())) <= 0) {
                return;
            }
            const char nothing = 0;
            (void) server.send(memory_view<const char>(&nothing, 0));
            const byte_vector alert = dtls13_plain_alert(2, 40);
            (void) server.send(memory_view<const char>(reinterpret_cast<const char*>(alert.data()), alert.size()));
        } catch (...) {
        }
    });
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS 1.3 alert"), string::npos) << error.data();
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls12ServerFragmentsLongCertificateChain) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    file cert_file;
    file key_file;
    ASSERT_TRUE(cert_file.open(resource_path("test-server.crt"), false, file_access::read));
    ASSERT_TRUE(key_file.open(resource_path("test-server.key"), false, file_access::read));
    const string cert_pem = cert_file.read_binary();
    const string key_pem = key_file.read_binary();
    ASSERT_FALSE(cert_pem.empty());
    ASSERT_FALSE(key_pem.empty());
    bool loaded = false;
    const dtls_test_server_result result = run_dtls12_server(
            [](udp_socket& client) {
                if (!dtls_test_send_cookie_hello(client, byte_vector())) {
                    dtls_test_send_connected(client, dtls_fatal_alert(3));
                    return;
                }
                dtls_test_send_connected(client, dtls_fatal_alert(2));
            },
            [&](ssl_context& context) {
                try {
                    context.load_certificate_memory(cert_pem + cert_pem, key_pem);
                    loaded = true;
                } catch (...) {
                    loaded = false;
                }
            });
    EXPECT_TRUE(loaded);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12ClientAcceptsDtls10RecordHeaderVersion) {
    const dtls_client_result result = run_dtls12_client([](udp_socket& server, const ip_address& peer) {
        byte_vector hello = dtls_server_hello(0, 0, 0);
        hello[1] = 0xFE;
        hello[2] = 0xFF;
        send_dtls(server, peer, hello);
        send_dtls(server, peer, dtls_fatal_alert(2));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS alert"), string::npos) << result.error.data();
    EXPECT_EQ(result.error.find("unsupported DTLS version"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13StreamInvalidArgumentsAndClosedDescriptorErrors) {
    {
        ssl_context client_context(ssl_method::dtls_client);
        client_context.set_max_version(tls_version::tls_1_3);
        client_context.set_verify_mode(ssl_verify::none);
        udp_socket socket;
        socket.open(ip_family::inet4);
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        char byte = 0;
        EXPECT_EQ(stream.read(&byte, 1), -1);
        EXPECT_EQ(stream.write(&byte, 1), -1);
        stream.shutdown();
        stream.close();
    }
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_session session;
    ASSERT_TRUE(session.start());
    ASSERT_TRUE(session.handshake());
    ASSERT_TRUE(session.server_ok) << session.server_error.data();
    session.client_socket.close();
    char byte = 0;
    EXPECT_EQ(session.client_stream->read(&byte, 1), -1);
    EXPECT_NE(session.client_stream->last_error().find("select failed"), string::npos)
            << session.client_stream->last_error().data();
    EXPECT_EQ(session.client_stream->write(&byte, 1), -1);
    EXPECT_NE(session.client_stream->last_error().find("select failed"), string::npos)
            << session.client_stream->last_error().data();
    session.finish();
    {
        ssl_context client_context(ssl_method::dtls_client);
        client_context.set_max_version(tls_version::tls_1_3);
        client_context.set_verify_mode(ssl_verify::none);
        udp_socket socket;
        socket.open(ip_family::inet4);
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        socket.close();
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find("send failed"), string::npos) << stream.last_error().data();
        stream.close();
    }
    {
        ssl_context server_context(ssl_method::dtls_server);
        server_context.set_max_version(tls_version::tls_1_3);
        ASSERT_TRUE(
                server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        udp_socket socket;
        socket.open(ip_family::inet4);
        ssl_stream stream(server_context);
        stream.set_fd(socket.native_handle());
        socket.close();
        EXPECT_THROW(stream.accept(), ssl_exception);
        EXPECT_NE(stream.last_error().find("select failed"), string::npos) << stream.last_error().data();
        stream.close();
    }
}

TEST(DtlsHandshakeTest, Dtls12HandshakeSurvivesIcmpPortUnreachable) {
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
        send_dtls(server, *client_endpoint, dtls_fatal_alert(1));
    });
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS alert"), string::npos) << error.data();
    EXPECT_EQ(error.find("recv failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("select failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("send failed"), string::npos) << error.data();
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls13ServerSkipsUnconfiguredAlpnBeforeSelectingMatch) {
    if (!resource_path("test-server.crt").exists() || !resource_path("test-server.key").exists()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    dtls13_options options;
    options.server_alpn = {"http/1.1"};
    options.client_alpn = {"h2", "http/1.1"};
    dtls13_session session;
    ASSERT_TRUE(session.start(false, options));
    const bool connected = session.handshake();
    EXPECT_TRUE(connected) << session.client_stream->last_error().data();
    EXPECT_TRUE(session.server_ok) << session.server_error.data();
    if (connected && session.server_ok) {
        EXPECT_EQ(session.server_stream->alpn_negotiated(), "http/1.1");
        EXPECT_EQ(session.client_stream->alpn_negotiated(), "http/1.1");
    }
    session.finish();
}

TEST(DtlsHandshakeTest, Dtls13EarlyDataRejectsInvalidArgumentsAndSessions) {
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    EXPECT_FALSE(stream.write_early_data(nullptr, 1));
    EXPECT_FALSE(stream.write_early_data("x", 0));
    EXPECT_FALSE(stream.write_early_data("x", 1));
    const byte_vector secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> tls12 =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                const_byte_view(), secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(tls12.has_value());
    stream.set_session(make_shared<tls_session>(*tls12));
    EXPECT_FALSE(stream.write_early_data("x", 1));
}

TEST(DtlsHandshakeTest, Dtls13EarlyDataReturnsFalseWhenClientHelloSendFails) {
    const byte_vector secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    udp_socket socket;
    socket.open(ip_family::inet4);
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    socket.close();
    stream.set_session(make_shared<tls_session>(*created));
    EXPECT_FALSE(stream.write_early_data("x", 1));
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls13ClientClearsEarlyPskWhenConfiguredSuitesChange) {
    const byte_vector secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    udp_socket server;
    udp_socket client;
    server.open(ip_family::inet4);
    client.open(ip_family::inet4);
    const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind_address.has_value());
    server.bind(*bind_address);
    client.bind(*bind_address);
    const auto server_endpoint = server.local_endpoint();
    ASSERT_TRUE(server_endpoint.has_value());
    client.connect(*server_endpoint);
    thread server_thread([&]() {
        byte_vector buffer(65535);
        try {
            const auto peer =
                    server.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            if (peer.first > 0) {
                send_dtls(server, peer.second, dtls13_plain_alert(2, 40));
            }
        } catch (...) {
        }
    });
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    context.enable_early_data();
    ssl_stream stream(context);
    stream.set_fd(client.native_handle());
    stream.set_session(make_shared<tls_session>(*created));
    ASSERT_TRUE(stream.write_early_data("early", 5));
    context.set_ciphersuites("TLS_AES_256_GCM_SHA384");
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS 1.3 alert"), string::npos) << error.data();
    stream.close();
}

TEST(DtlsHandshakeTest, Dtls13ClientCapsPendingAcksAndHandlesDuplicatePlaintextAlerts) {
    const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        byte_vector datagram;
        const byte_vector alert_payload{1};
        const auto append_alert = [&](const uint64_t sequence, const byte_vector& payload) {
            const byte_vector record = dtls13_seal_plaintext(tls_content_type::alert, 0, sequence, payload.view());
            datagram.insert(datagram.end(), record.begin(), record.end());
        };
        append_alert(0, alert_payload);
        append_alert(0, alert_payload);
        for (uint64_t sequence = 1; sequence < 70; ++sequence) {
            append_alert(sequence, alert_payload);
        }
        append_alert(100, byte_vector{2, 40});
        send_dtls(server, peer, datagram);
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13RetransmitSurvivesIcmpPortUnreachable) {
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
        this_thread::sleep_for(milliseconds(1200));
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

TEST(DtlsHandshakeTest, Dtls13StreamRejectsUninitializedConnectAndAccept) {
    ssl_context client_context(ssl_method::dtls_client);
    client_context.set_max_version(tls_version::tls_1_3);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_stream client_stream(client_context);
    EXPECT_FALSE(client_stream.connect());
    EXPECT_NE(client_stream.last_error().find("connection is not initialized"), string::npos)
            << client_stream.last_error().data();

    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    ssl_stream server_stream(server_context);
    EXPECT_THROW(server_stream.accept(), ssl_exception);
    EXPECT_NE(server_stream.last_error().find("connection is not initialized"), string::npos)
            << server_stream.last_error().data();
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsPskCipherMismatch) {
    const byte_vector secret(32, 0x5A);
    const byte_vector ticket(16, 0x33);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(300));
    ASSERT_TRUE(created.has_value());
    const shared_ptr<tls_session> session = make_shared<tls_session>(*created);
    const dtls_client_result result = run_dtls13_client_with(
            function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
            [](udp_socket& server, const ip_address& peer, const byte_vector&) {
                byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
                byte_vector share_data;
                byte_writer share_writer(share_data);
                share_writer.write_be16(0x001D);
                share_writer.write_be16(32);
                share_writer.write_bytes(byte_vector(32, 0x22));
                const byte_vector key_share = make_extension(extension_key_share, share_data);
                extensions.insert(extensions.end(), key_share.begin(), key_share.end());
                const byte_vector psk = make_extension(extension_pre_shared_key, byte_vector{0, 0});
                extensions.insert(extensions.end(), psk.begin(), psk.end());
                const byte_vector body = dtls13_server_hello_body(0x1302, extensions);
                send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
            });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("inconsistent with pre_shared_key"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13ClientRejectsUnsolicitedPskExtension) {
    const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
        byte_vector share_data;
        byte_writer share_writer(share_data);
        share_writer.write_be16(0x001D);
        share_writer.write_be16(32);
        share_writer.write_bytes(byte_vector(32, 0x22));
        const byte_vector key_share = make_extension(extension_key_share, share_data);
        extensions.insert(extensions.end(), key_share.begin(), key_share.end());
        const byte_vector psk = make_extension(extension_pre_shared_key, byte_vector{0, 0});
        extensions.insert(extensions.end(), psk.begin(), psk.end());
        const byte_vector body = dtls13_server_hello_body(0x1301, extensions);
        send_dtls(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("unoffered pre_shared_key"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls13ServerRejectsStalePskAndFallsBackToFullHandshake) {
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

    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));

    bool second_server_ok = false;
    bool third_server_ok = false;
    bool second_reused = true;
    bool third_reused = true;
    string server_error;
    thread server_thread([&]() {
        ssl_stream first(server_context);
        first.set_fd(server_socket.native_handle());
        try {
            first.accept();
        } catch (...) {
            server_error = first.last_error();
        }
        first.close();
        if (!server_error.empty()) {
            return;
        }
        server_context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
        ssl_stream second(server_context);
        second.set_fd(server_socket.native_handle());
        try {
            second.accept();
            second_reused = second.session_reused();
            second_server_ok = true;
        } catch (...) {
            server_error = second.last_error();
        }
        second.close();
        if (!second_server_ok) {
            return;
        }
        ssl_stream third(server_context);
        third.set_fd(server_socket.native_handle());
        try {
            third.accept();
            third_reused = third.session_reused();
            third_server_ok = true;
        } catch (...) {
            server_error = third.last_error();
        }
        third.close();
    });

    shared_ptr<tls_session> first_session;
    {
        ssl_context first_context(ssl_method::dtls_client);
        first_context.set_max_version(tls_version::tls_1_3);
        first_context.set_verify_mode(ssl_verify::none);
        first_context.set_ciphersuites("TLS_AES_256_GCM_SHA384");
        ssl_stream client(first_context);
        client.set_fd(client_socket.native_handle());
        ASSERT_TRUE(client.connect()) << client.last_error().data();
        first_session = client.session();
        ASSERT_TRUE(first_session != nullptr);
        client.close();
    }
    shared_ptr<tls_session> second_session;
    {
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ssl_stream client(context);
        client.set_fd(client_socket.native_handle());
        client.set_session(first_session);
        ASSERT_TRUE(client.connect()) << client.last_error().data();
        EXPECT_FALSE(client.session_reused());
        second_session = client.session();
        ASSERT_TRUE(second_session != nullptr);
        client.close();
    }
    {
        const byte_vector wrong_secret(32, 0xA5);
        const optional<tls_session> forged = tls_session::create(
                tls_version::tls_1_3, second_session->cipher_suite(), second_session->id(), wrong_secret.view(),
                second_session->ticket(), second_session->created(), seconds(300), false, second_session->age_add());
        ASSERT_TRUE(forged.has_value());
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ssl_stream client(context);
        client.set_fd(client_socket.native_handle());
        client.set_session(make_shared<tls_session>(*forged));
        ASSERT_TRUE(client.connect()) << client.last_error().data();
        EXPECT_FALSE(client.session_reused());
        client.close();
    }
    server_thread.join();
    EXPECT_TRUE(second_server_ok) << server_error.data();
    EXPECT_TRUE(third_server_ok) << server_error.data();
    EXPECT_FALSE(second_reused);
    EXPECT_FALSE(third_reused);
}

TEST(DtlsHandshakeTest, Dtls13ClientIgnoresUnknownPlaintextDatagram) {
    const dtls_client_result result = run_dtls13_client([](udp_socket& server, const ip_address& peer) {
        send_dtls(server, peer, byte_vector{0x00, 0xAA});
        send_dtls(server, peer, dtls13_plain_alert(2, 40));
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(DtlsHandshakeTest, Dtls12RetransmitSurvivesIcmpPortUnreachable) {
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
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    stream.set_fd(client.native_handle());
    thread server_thread([&]() {
        this_thread::sleep_for(milliseconds(1200));
        udp_socket server;
        server.open(ip_family::inet4);
        const auto server_bind = ip_address::parse("127.0.0.1", server_endpoint->port());
        if (!server_bind) {
            return;
        }
        server.bind(*server_bind);
        send_dtls(server, *client_endpoint, dtls_fatal_alert(1));
    });
    const bool connected = stream.connect();
    const string error = stream.last_error();
    server_thread.join();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("fatal DTLS alert"), string::npos) << error.data();
    EXPECT_EQ(error.find("recv failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("select failed"), string::npos) << error.data();
    EXPECT_EQ(error.find("send failed"), string::npos) << error.data();
    stream.close();
}
