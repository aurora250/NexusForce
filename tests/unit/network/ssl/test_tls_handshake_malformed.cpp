#include "../../../../src/network/ssl/ssl_internal.hpp"
#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/valgrind.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::resource_path;
using namespace neforce::inner;

namespace {
    byte_vector wrap_record(const tls_content_type type, const byte_vector& payload, const uint16_t version = 0x0301) {
        byte_vector record;
        record.push_back(static_cast<byte_t>(type));
        record.push_back(static_cast<byte_t>((version >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(version & 0xFF));
        record.push_back(static_cast<byte_t>((payload.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(payload.size() & 0xFF));
        record.insert(record.end(), payload.begin(), payload.end());
        return record;
    }

    byte_vector wrap_handshake(const byte_t type, const byte_vector& body) {
        byte_vector message;
        message.push_back(type);
        message.push_back(0);
        message.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
        message.push_back(static_cast<byte_t>(body.size() & 0xFF));
        message.insert(message.end(), body.begin(), body.end());
        return message;
    }

    struct client_hello_builder {
        uint16_t legacy_version{0x0303};
        bool supported_versions{true};
        bool key_share{true};
        bool duplicate_key_share{false};
        bool early_data{false};
        bool psk_modes{false};
        bool pre_shared_key{false};
        bool compression_list{true};
        bool include_sni{false};
        byte_vector sni_data;
        bool include_signature_algorithms{false};
        byte_vector signature_algorithms_data;
        bool include_signature_algorithms_cert{false};
        byte_vector signature_algorithms_cert_data;
        uint8_t session_id_length{0};
        vector<uint16_t> suites{0x1301, 0x1303};
        byte_vector raw_suites;
        byte_vector extra_extensions;

        byte_vector build() const {
            byte_vector extensions;
            if (include_sni) {
                append_extension(extensions, 0x0000, sni_data.data(), sni_data.size());
            }
            if (supported_versions) {
                const byte_t data[3] = {0x02, 0x03, 0x04};
                append_extension(extensions, 0x002b, data, sizeof(data));
            }
            if (include_signature_algorithms) {
                append_extension(extensions, 0x000d, signature_algorithms_data.data(),
                                 signature_algorithms_data.size());
            }
            if (include_signature_algorithms_cert) {
                append_extension(extensions, 0x0032, signature_algorithms_cert_data.data(),
                                 signature_algorithms_cert_data.size());
            }
            {
                const byte_t data[2] = {0x00, 0x1d};
                append_extension(extensions, 0x001d, data, sizeof(data));
            }
            if (key_share) {
                byte_vector data{0x00, 0x24, 0x00, 0x1d, 0x00, 0x20};
                const byte_vector share = byte_vector(32, 0x55);
                data.insert(data.end(), share.begin(), share.end());
                append_extension(extensions, 0x0033, data.data(), data.size());
                if (duplicate_key_share) {
                    append_extension(extensions, 0x0033, data.data(), data.size());
                }
            }
            if (early_data) {
                const byte_t data[4] = {0x00, 0x00, 0x00, 0x00};
                append_extension(extensions, 0x002a, data, sizeof(data));
            }
            if (psk_modes) {
                const byte_t data[2] = {0x01, 0x01};
                append_extension(extensions, 0x002d, data, sizeof(data));
            }
            if (pre_shared_key) {
                byte_vector data;
                data.push_back(0x00);
                data.push_back(0x08);
                data.push_back(0x00);
                data.push_back(0x04);
                const byte_vector ticket = byte_vector(4, 0x7A);
                data.insert(data.end(), ticket.begin(), ticket.end());
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x00);
                data.push_back(0x20);
                const byte_vector binder = byte_vector(32, 0x11);
                data.insert(data.end(), binder.begin(), binder.end());
                append_extension(extensions, 0x0029, data.data(), data.size());
            }
            if (!extra_extensions.empty()) {
                extensions.insert(extensions.end(), extra_extensions.begin(), extra_extensions.end());
            }
            byte_vector body;
            body.push_back(static_cast<byte_t>((legacy_version >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(legacy_version & 0xFF));
            const byte_vector random = byte_vector(32, 0x42);
            body.insert(body.end(), random.begin(), random.end());
            body.push_back(session_id_length);
            for (uint8_t index = 0; index < session_id_length; ++index) {
                body.push_back(static_cast<byte_t>(0x60 + index));
            }
            const size_t suite_bytes = raw_suites.empty() ? suites.size() * 2 : raw_suites.size();
            body.push_back(static_cast<byte_t>((suite_bytes >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(suite_bytes & 0xFF));
            if (!raw_suites.empty()) {
                body.insert(body.end(), raw_suites.begin(), raw_suites.end());
            } else {
                for (const uint16_t suite: suites) {
                    body.push_back(static_cast<byte_t>((suite >> 8) & 0xFF));
                    body.push_back(static_cast<byte_t>(suite & 0xFF));
                }
            }
            body.push_back(0x01);
            body.push_back(0x00);
            if (!compression_list) {
                body.push_back(0x02);
                body.push_back(0x00);
                body.push_back(0x01);
            }
            body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
            body.insert(body.end(), extensions.begin(), extensions.end());
            return wrap_handshake(1, body);
        }
    };

    bool server_certificate_available() {
        return resource_path("test-server.crt").exists() && resource_path("test-server.key").exists();
    }

    struct malformed_case {
        const char* name;
        byte_vector record;
    };

    /** Drive one malformed ClientHello record into a fresh server socket; the server must reject it. */
    bool server_rejects(const byte_vector& record, const bool expect_only_no_crash = false) {
        ssl_context server_context(ssl_method::tls_server);
        if (!server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key"))) {
            return false;
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint.has_value()) {
            return false;
        }
        atomic<bool> stop{false};
        atomic<bool> rejected{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto client = acceptor.accept_nonblock();
                if (!client) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                try {
                    ssl_socket socket(move(*client));
                    socket.init_server_ssl(server_context);
                } catch (...) {
                    rejected.store(true);
                }
            }
        });
        bool connected = false;
        {
            tcp_socket client;
            client.open();
            connected = client.connect(*endpoint, milliseconds(5000));
            if (connected) {
                if (!record.empty()) {
                    client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                }
                for (int attempt = 0; attempt < 100 && !rejected.load(); ++attempt) {
                    this_thread::sleep_for(milliseconds(5));
                }
                client.close();
            }
        }
        stop.store(true);
        server_thread.join();
        if (expect_only_no_crash) {
            return connected;
        }
        return rejected.load();
    }

    bool recv_tls_record(tcp_socket& socket, byte_t& type, byte_vector& payload) {
        byte_vector header;
        header.resize(5);
        size_t received = 0;
        while (received < header.size()) {
            const ssize_t count =
                    socket.receive({reinterpret_cast<char*>(header.data()) + received, header.size() - received});
            if (count <= 0) {
                return false;
            }
            received += static_cast<size_t>(count);
        }
        const size_t length = (static_cast<size_t>(header[3]) << 8) | header[4];
        payload.resize(length);
        size_t body_received = 0;
        while (body_received < length) {
            const ssize_t count =
                    socket.receive({reinterpret_cast<char*>(payload.data()) + body_received, length - body_received});
            if (count <= 0) {
                return false;
            }
            body_received += static_cast<size_t>(count);
        }
        type = header[0];
        return true;
    }

    bool try_recv_tls_record(tcp_socket& socket, byte_t& type, byte_vector& payload) {
        try {
            return recv_tls_record(socket, type, payload);
        } catch (...) {
            return false;
        }
    }

    void send_tls_record(tcp_socket& socket, const byte_t type, const const_byte_view payload,
                         const uint16_t version = 0x0303) {
        byte_vector record;
        byte_writer writer(record);
        writer.write_u8(type);
        writer.write_be16(version);
        writer.write_be16(static_cast<uint16_t>(payload.size()));
        writer.write_bytes(payload);
        socket.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
    }

    byte_vector build_handshake_message(const byte_t type, const const_byte_view body) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body.size()));
        writer.write_bytes(body);
        return message;
    }

    void append_extension_bytes(byte_vector& extensions, const uint16_t type, const byte_vector& data) {
        const byte_t* pointer = data.empty() ? nullptr : data.data();
        append_extension(extensions, type, pointer, data.size());
    }

    struct offered_client_hello {
        byte_vector random;
        byte_vector session_id;
        byte_vector suites;
        byte_vector extensions;
        byte_vector raw_message;
    };

    bool parse_offered_client_hello(const byte_vector& record_payload, offered_client_hello& info) {
        if (record_payload.size() < 4 || record_payload[0] != 1) {
            return false;
        }
        const size_t length = (static_cast<size_t>(record_payload[1]) << 16) |
                              (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
        if (length + 4 != record_payload.size()) {
            return false;
        }
        byte_reader input(const_byte_view(record_payload.data() + 4, length));
        const optional<uint16_t> legacy = input.read_be16();
        const optional<const_byte_view> random = input.read_bytes(32);
        const optional<uint8_t> session_length = input.read_u8();
        if (!legacy || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session = input.read_bytes(*session_length);
        const optional<uint16_t> suites_length = input.read_be16();
        if (!session || !suites_length) {
            return false;
        }
        const optional<const_byte_view> suites = input.read_bytes(*suites_length);
        const optional<uint8_t> compression_length = input.read_u8();
        if (!suites || !compression_length) {
            return false;
        }
        const optional<const_byte_view> compression = input.read_bytes(*compression_length);
        const optional<uint16_t> extensions_length = input.read_be16();
        if (!compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = input.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        info.random.assign(random->begin(), random->end());
        info.session_id.assign(session->begin(), session->end());
        info.suites.assign(suites->begin(), suites->end());
        info.extensions.assign(extensions->begin(), extensions->end());
        info.raw_message.assign(record_payload.begin(), record_payload.end());
        return true;
    }

    bool receive_client_hello(tcp_socket& socket, offered_client_hello& info) {
        byte_t type = 0;
        byte_vector payload;
        if (!recv_tls_record(socket, type, payload) || type != 22) {
            return false;
        }
        return parse_offered_client_hello(payload, info);
    }

    byte_vector make_server_hello_body(const uint16_t legacy, const byte_vector& random, const byte_vector& session_id,
                                       const uint16_t cipher, const uint8_t compression,
                                       const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(legacy);
        writer.write_bytes(random);
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(cipher);
        writer.write_u8(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector make_retry_random() {
        return byte_vector(inner::hello_retry_random, inner::hello_retry_random + sizeof(inner::hello_retry_random));
    }

    struct client_handshake_result {
        bool connected{false};
        bool established{false};
        string error;
    };

    template <typename Script>
    client_handshake_result run_client_against_server(ssl_context& context, const string& identity, Script script,
                                                      shared_ptr<tls_session> session = shared_ptr<tls_session>(),
                                                      const string& sni = string()) {
        client_handshake_result result;
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return result;
        }
        atomic<bool> stop{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                tcp_socket client = move(*pending);
                client.set_nonblocking(false);
                try {
                    script(client);
                } catch (...) {
                }
                return;
            }
        });
        {
            tcp_socket socket;
            socket.open();
            result.connected = socket.connect(*endpoint, milliseconds(5000));
            if (result.connected) {
                socket.set_receive_timeout(milliseconds(3000));
                try {
                    ssl_stream stream(context);
                    stream.set_fd(socket.native_handle());
                    if (!identity.empty()) {
                        stream.set_peer_identity(identity);
                    }
                    if (!sni.empty()) {
                        stream.set_sni_hostname(sni);
                    }
                    if (session) {
                        stream.set_session(session);
                    }
                    result.established = stream.connect();
                    result.error = stream.last_error();
                    stream.close();
                } catch (...) {
                    result.established = false;
                }
            }
        }
        stop.store(true);
        if (server_thread.joinable()) {
            server_thread.join();
        }
        return result;
    }

    template <typename BodyBuilder>
    client_handshake_result drive_tls13_client_with_server_hello(ssl_context& context, BodyBuilder builder) {
        return run_client_against_server(context, "localhost", [&](tcp_socket& socket) {
            offered_client_hello hello;
            if (!receive_client_hello(socket, hello)) {
                return;
            }
            const byte_vector body = builder(hello);
            const byte_vector message = build_handshake_message(2, body.view());
            send_tls_record(socket, 22, message.view());
            socket.set_receive_timeout(milliseconds(1200));
            byte_t reply_type = 0;
            byte_vector reply_payload;
            (void) try_recv_tls_record(socket, reply_type, reply_payload);
        });
    }

    byte_vector extension_supported_versions_data(const uint16_t version) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(version);
        return data;
    }

    byte_vector extension_key_share_data(const uint16_t group, const byte_vector& key) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(group);
        writer.write_be16(static_cast<uint16_t>(key.size()));
        writer.write_bytes(key);
        return data;
    }

    byte_vector make_extension_bytes(const uint16_t type, const byte_vector& data) {
        byte_vector extensions;
        append_extension_bytes(extensions, type, data);
        return extensions;
    }

    byte_vector valid_tls13_server_extensions(const byte_vector& public_key) {
        byte_vector extensions;
        append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
        append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x001d, public_key));
        return extensions;
    }

    template <typename Builder>
    void expect_tls13_server_hello_rejected(ssl_context& context, Builder builder, const char* expected) {
        const client_handshake_result result = drive_tls13_client_with_server_hello(context, builder);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos)
                << "expected=" << expected << " got=" << result.error.data();
    }

    byte_vector make_hrr_body(const byte_vector& session_id, const uint16_t cipher, const byte_vector& extensions,
                              const uint16_t legacy = 0x0303, const uint8_t compression = 0) {
        return make_server_hello_body(legacy, make_retry_random(), session_id, cipher, compression, extensions);
    }

    byte_vector valid_hrr_extensions() {
        byte_vector extensions;
        append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
        byte_vector group;
        byte_writer writer(group);
        writer.write_be16(0x001d);
        append_extension_bytes(extensions, 0x0033, group);
        return extensions;
    }

    template <typename HrrBuilder, typename SecondMessageBuilder>
    client_handshake_result drive_tls13_client_through_hrr(ssl_context& context, HrrBuilder hrr_builder,
                                                           SecondMessageBuilder second_builder) {
        return run_client_against_server(context, "localhost", [&](tcp_socket& socket) {
            offered_client_hello hello;
            if (!receive_client_hello(socket, hello)) {
                return;
            }
            send_tls_record(socket, 22, build_handshake_message(2, hrr_builder(hello).view()).view());
            socket.set_receive_timeout(milliseconds(1200));
            byte_t type = 0;
            byte_vector payload;
            if (!try_recv_tls_record(socket, type, payload) || type != 22 || payload.size() < 4 || payload[0] != 1) {
                return;
            }
            offered_client_hello second;
            if (!parse_offered_client_hello(payload, second)) {
                return;
            }
            send_tls_record(socket, 22, second_builder(second).view());
            (void) try_recv_tls_record(socket, type, payload);
        });
    }

    template <typename HrrBuilder>
    client_handshake_result drive_tls13_client_with_hrr(ssl_context& context, HrrBuilder hrr_builder) {
        return run_client_against_server(context, "localhost", [&](tcp_socket& socket) {
            offered_client_hello hello;
            if (!receive_client_hello(socket, hello)) {
                return;
            }
            send_tls_record(socket, 22, build_handshake_message(2, hrr_builder(hello).view()).view());
            socket.set_receive_timeout(milliseconds(1200));
            byte_t type = 0;
            byte_vector payload;
            (void) try_recv_tls_record(socket, type, payload);
        });
    }

    template <typename HrrBuilder>
    void expect_tls13_hrr_rejected(ssl_context& context, HrrBuilder builder, const char* expected) {
        const client_handshake_result result = drive_tls13_client_with_hrr(context, builder);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    }

    bool read_text_file_local(const path& target, string& content) {
        file input;
        if (!input.open(target, false, file_access::read)) {
            return false;
        }
        content = input.read_binary();
        return true;
    }

    bool load_certificate_der(const path& cert_file, byte_vector& der) {
        string content;
        if (!read_text_file_local(cert_file, content)) {
            return false;
        }
        string_view cursor(content.view());
        while (true) {
            const optional<pem_block> block = pem_decode_next(cursor);
            if (!block) {
                return false;
            }
            if (block->label != "CERTIFICATE") {
                continue;
            }
            der = block->der;
            return true;
        }
    }

    bool load_private_key_file(const path& key_file, private_key& key) {
        string content;
        if (!read_text_file_local(key_file, content)) {
            return false;
        }
        optional<private_key> parsed = private_key::parse_pem(content.view());
        if (!parsed) {
            return false;
        }
        key = move(*parsed);
        return true;
    }

    bool find_raw_extension(const byte_vector& extensions, const uint16_t wanted, byte_vector& value) {
        size_t position = 0;
        while (position + 4 <= extensions.size()) {
            const uint16_t type = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
            const uint16_t length = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
            position += 4;
            if (position + length > extensions.size()) {
                return false;
            }
            if (type == wanted) {
                value.assign(extensions.begin() + static_cast<ptrdiff_t>(position),
                             extensions.begin() + static_cast<ptrdiff_t>(position + length));
                return true;
            }
            position += length;
        }
        return false;
    }

    bool extract_client_x25519_share(const byte_vector& extensions, x25519_public_key& key) {
        byte_vector share;
        if (!find_raw_extension(extensions, 0x0033, share) || share.size() < 2 + 4 + 32) {
            return false;
        }
        const size_t list_length = (static_cast<size_t>(share[0]) << 8) | share[1];
        if (list_length + 2 != share.size()) {
            return false;
        }
        const uint16_t group = static_cast<uint16_t>((share[2] << 8) | share[3]);
        const uint16_t key_length = static_cast<uint16_t>((share[4] << 8) | share[5]);
        if (group != 0x001d || key_length != 32) {
            return false;
        }
        for (size_t index = 0; index < 32; ++index) {
            key[index] = share[6 + index];
        }
        return true;
    }

    tls_traffic_keys traffic_keys_for(const tls_cipher_suite suite, const const_byte_view secret) {
        const tls_hash hash = hash_for_suite(suite);
        const tls_cipher_traits traits = cipher_traits(suite);
        return tls_traffic_keys{suite, tls_hkdf_expand_label(hash, secret, "key", const_byte_view(), traits.key_length),
                                tls_hkdf_expand_label(hash, secret, "iv", const_byte_view(), traits.iv_length)};
    }

    struct tls13_test_state {
        tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
        tls_hash hash{tls_hash::sha256};
        byte_vector transcript;
        byte_vector handshake_secret;
        byte_vector client_handshake_secret;
        byte_vector server_handshake_secret;
        byte_vector client_application_secret;
        byte_vector server_application_secret;
        byte_vector psk;
        bool psk_accepted{false};
        tls_record_layer client_handshake_read;
        tls_record_layer server_handshake_write;
        tls_record_layer client_application_read;
        tls_record_layer server_application_write;
    };

    void derive_test_handshake_secrets(tls13_test_state& state, const const_byte_view shared) {
        const size_t hash_size = tls_hash_size(state.hash);
        const byte_vector zeros(hash_size, 0);
        const byte_vector early =
                tls_hkdf_extract(state.hash, zeros.view(), state.psk.empty() ? zeros.view() : state.psk.view());
        const byte_vector derived = tls13_derive_secret(state.hash, early.view(), "derived", const_byte_view());
        state.handshake_secret = tls_hkdf_extract(state.hash, derived.view(), shared);
        state.client_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "c hs traffic", state.transcript.view());
        state.server_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "s hs traffic", state.transcript.view());
    }

    void derive_test_application_secrets(tls13_test_state& state) {
        const size_t hash_size = tls_hash_size(state.hash);
        const byte_vector zeros(hash_size, 0);
        const byte_vector derived =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "derived", const_byte_view());
        const byte_vector master = tls_hkdf_extract(state.hash, derived.view(), zeros.view());
        state.client_application_secret =
                tls13_derive_secret(state.hash, master.view(), "c ap traffic", state.transcript.view());
        state.server_application_secret =
                tls13_derive_secret(state.hash, master.view(), "s ap traffic", state.transcript.view());
    }

    bool send_server_handshake13(tcp_socket& socket, tls13_test_state& state, const byte_t type,
                                 const const_byte_view body) {
        const byte_vector message = build_handshake_message(type, body);
        state.transcript.insert(state.transcript.end(), message.begin(), message.end());
        const byte_vector sealed = state.server_handshake_write.seal(tls_content_type::handshake, message.view());
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    byte_vector make_ee_body(const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector make_certificate13_body(const byte_vector& certificate_der, const byte_vector& entry_extensions) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
        list_writer.write_bytes(certificate_der);
        list_writer.write_be16(static_cast<uint16_t>(entry_extensions.size()));
        list_writer.write_bytes(entry_extensions);
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(static_cast<uint32_t>(list.size()));
        writer.write_bytes(list);
        return body;
    }

    byte_vector make_server_certificate_verify_body(const tls13_test_state& state, const private_key& key) {
        const uint16_t scheme_code = key.type() == public_key::algorithm::rsa ? 0x0804 : 0x0403;
        const optional<signature_algorithm> algorithm = signature_from_code(scheme_code);
        if (!algorithm) {
            return {};
        }
        const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
        const byte_vector content = make_certificate_verify_content("server", digest.view());
        const byte_vector signature = key.sign(*algorithm, content.view());
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(scheme_code);
        writer.write_be16(static_cast<uint16_t>(signature.size()));
        writer.write_bytes(signature);
        return body;
    }

    bool send_server_finished13(tcp_socket& socket, tls13_test_state& state) {
        const byte_vector finished_key =
                tls_hkdf_expand_label(state.hash, state.server_handshake_secret.view(), "finished", const_byte_view(),
                                      tls_hash_size(state.hash));
        const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
        const byte_vector verify_data = tls_hmac(state.hash, finished_key.view(), digest.view());
        return send_server_handshake13(socket, state, 20, verify_data.view());
    }

    bool accept_tls13_server(tcp_socket& socket, const offered_client_hello& hello, tls13_test_state& state,
                             const bool accept_psk = false) {
        x25519_public_key client_public{};
        if (!extract_client_x25519_share(hello.extensions, client_public)) {
            return false;
        }
        state.suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
        state.hash = tls_hash::sha256;
        state.psk_accepted = accept_psk;
        const x25519_private_key server_private = x25519::generate_private();
        const x25519_public_key server_public = x25519::public_from_private(server_private);
        const x25519_public_key shared_array = x25519::exchange(server_private, client_public);
        const byte_vector shared(shared_array.begin(), shared_array.end());
        const byte_vector public_key(server_public.begin(), server_public.end());
        const byte_vector extensions = valid_tls13_server_extensions(public_key);
        byte_vector selected;
        if (state.psk_accepted) {
            selected = extensions;
            append_extension_bytes(selected, 0x0029, byte_vector(2, 0x00));
        }
        const byte_vector body = make_server_hello_body(0x0303, byte_vector(32, 0x77), hello.session_id, 0x1301, 0,
                                                        state.psk_accepted ? selected : extensions);
        const byte_vector message = build_handshake_message(2, body.view());
        state.transcript.insert(state.transcript.end(), hello.raw_message.begin(), hello.raw_message.end());
        state.transcript.insert(state.transcript.end(), message.begin(), message.end());
        send_tls_record(socket, 22, message.view());
        derive_test_handshake_secrets(state, shared.view());
        state.server_handshake_write.init(tls_version::tls_1_3,
                                          traffic_keys_for(state.suite, state.server_handshake_secret.view()), false);
        state.client_handshake_read.init(tls_version::tls_1_3,
                                         traffic_keys_for(state.suite, state.client_handshake_secret.view()), false);
        return true;
    }

    bool send_server_alert13(tcp_socket& socket, tls13_test_state& state, const byte_t level,
                             const byte_t description) {
        const byte_t alert[2] = {level, description};
        const byte_vector sealed =
                state.server_application_write.seal(tls_content_type::alert, const_byte_view(alert, 2));
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    template <typename Flight>
    client_handshake_result drive_tls13_client_with_flight(ssl_context& context, const byte_vector& certificate_der,
                                                           const private_key& key, Flight flight,
                                                           const string& sni = string()) {
        return run_client_against_server(
                context, "localhost",
                [&](tcp_socket& socket) {
                    offered_client_hello hello;
                    if (!receive_client_hello(socket, hello)) {
                        return;
                    }
                    tls13_test_state state;
                    if (!accept_tls13_server(socket, hello, state)) {
                        return;
                    }
                    flight(socket, state, certificate_der, key);
                    socket.set_receive_timeout(milliseconds(800));
                    byte_t type = 0;
                    byte_vector payload;
                    (void) try_recv_tls_record(socket, type, payload);
                },
                shared_ptr<tls_session>(), sni);
    }

    template <typename Flight>
    void expect_tls13_flight_rejected(ssl_context& context, const byte_vector& cert, const private_key& key,
                                      Flight flight, const char* expected) {
        const client_handshake_result result = drive_tls13_client_with_flight(context, cert, key, flight);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos)
                << "expected=" << expected << " got=" << result.error.data();
    }

    byte_vector make_certificate_request_body(const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector encode_signature_algorithms(const vector<uint16_t>& algorithms) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(algorithms.size() * 2));
        for (const uint16_t code: algorithms) {
            writer.write_be16(code);
        }
        return data;
    }

    void drain_client_records(tcp_socket& socket, const int attempts) {
        socket.set_receive_timeout(milliseconds(150));
        for (int index = 0; index < attempts; ++index) {
            byte_t type = 0;
            byte_vector payload;
            if (!try_recv_tls_record(socket, type, payload)) {
                break;
            }
        }
    }

    bool send_valid_server_flight13(tcp_socket& socket, tls13_test_state& state, const byte_vector& certificate_der,
                                    const private_key& key) {
        if (!send_server_handshake13(socket, state, 8, make_ee_body(byte_vector()).view())) {
            return false;
        }
        if (!send_server_handshake13(socket, state, 11,
                                     make_certificate13_body(certificate_der, byte_vector()).view())) {
            return false;
        }
        const byte_vector verify = make_server_certificate_verify_body(state, key);
        if (verify.empty() || !send_server_handshake13(socket, state, 15, verify.view())) {
            return false;
        }
        if (!send_server_finished13(socket, state)) {
            return false;
        }
        derive_test_application_secrets(state);
        state.server_application_write.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()), false);
        state.client_application_read.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_application_secret.view()), false);
        return true;
    }

    struct server_run_result {
        bool connected{false};
        bool accepted{false};
        string error;
    };

    template <typename Script>
    server_run_result run_server_against_client(ssl_context& context, Script script) {
        server_run_result result;
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return result;
        }
        atomic<bool> stop{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                tcp_socket client = move(*pending);
                client.set_nonblocking(false);
                try {
                    ssl_socket socket(move(client));
                    socket.init_server_ssl(context);
                    result.accepted = true;
                } catch (const exception& error) {
                    result.error = string(error.what());
                } catch (...) {
                    result.error = "unknown";
                }
                return;
            }
        });
        {
            tcp_socket client;
            client.open();
            result.connected = client.connect(*endpoint, milliseconds(5000));
            if (result.connected) {
                client.set_receive_timeout(milliseconds(2500));
                try {
                    script(client);
                } catch (...) {
                }
            }
        }
        stop.store(true);
        if (server_thread.joinable()) {
            server_thread.join();
        }
        return result;
    }

    struct tls13_client_test_state {
        tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
        tls_hash hash{tls_hash::sha256};
        byte_vector transcript;
        byte_vector handshake_secret;
        byte_vector client_handshake_secret;
        byte_vector server_handshake_secret;
        byte_vector client_application_secret;
        byte_vector server_application_secret;
        x25519_private_key client_private;
        x25519_public_key client_public;
        byte_vector cert_context;
        bool certificate_requested{false};
        tls_record_layer client_handshake_write;
        tls_record_layer server_handshake_read;
        tls_record_layer client_application_write;
        tls_record_layer server_application_read;
    };

    byte_vector build_tls13_client_hello_message(const x25519_public_key& client_public,
                                                 const byte_vector& extra_extensions,
                                                 const bool include_key_share = true) {
        byte_vector extensions;
        append_extension_bytes(extensions, 0x002b, byte_vector{0x02, 0x03, 0x04});
        const byte_vector groups{0x00, 0x02, 0x00, 0x1d};
        append_extension_bytes(extensions, 0x000a, groups);
        const byte_vector algorithms{0x00, 0x08, 0x04, 0x03, 0x08, 0x07, 0x08, 0x04, 0x04, 0x01};
        append_extension_bytes(extensions, 0x000d, algorithms);
        if (include_key_share) {
            const byte_vector public_key(client_public.begin(), client_public.end());
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(36);
            share_writer.write_be16(0x001d);
            share_writer.write_be16(32);
            share_writer.write_bytes(public_key);
            append_extension_bytes(extensions, 0x0033, share);
        }
        if (!extra_extensions.empty()) {
            extensions.insert(extensions.end(), extra_extensions.begin(), extra_extensions.end());
        }
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(byte_vector(32, 0x42));
        writer.write_u8(0);
        writer.write_be16(2);
        writer.write_be16(0x1301);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return build_handshake_message(1, body.view());
    }

    bool send_client_hello13_and_derive(tcp_socket& socket, tls13_client_test_state& state,
                                        const byte_vector& extra_extensions = byte_vector(),
                                        const bool include_key_share = true) {
        state.client_private = x25519::generate_private();
        state.client_public = x25519::public_from_private(state.client_private);
        const byte_vector ch_message =
                build_tls13_client_hello_message(state.client_public, extra_extensions, include_key_share);
        send_tls_record(socket, 22, ch_message.view(), 0x0301);
        byte_t record_type = 0;
        byte_vector payload;
        if (!recv_tls_record(socket, record_type, payload) || record_type != 22 || payload.size() < 4 ||
            payload[0] != 2) {
            return false;
        }
        const size_t body_length =
                (static_cast<size_t>(payload[1]) << 16) | (static_cast<size_t>(payload[2]) << 8) | payload[3];
        if (body_length + 4 != payload.size()) {
            return false;
        }
        byte_reader hello(const_byte_view(payload.data() + 4, body_length));
        const optional<uint16_t> legacy = hello.read_be16();
        const optional<const_byte_view> random = hello.read_bytes(32);
        const optional<uint8_t> session_length = hello.read_u8();
        (void) random;
        if (!legacy || !random || !session_length) {
            return false;
        }
        const optional<const_byte_view> session = hello.read_bytes(*session_length);
        const optional<uint16_t> cipher = hello.read_be16();
        const optional<uint8_t> compression = hello.read_u8();
        const optional<uint16_t> extensions_length = hello.read_be16();
        if (!session || !cipher || !compression || !extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = hello.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        bool found_share = false;
        x25519_public_key server_public{};
        size_t position = 0;
        while (position + 4 <= extensions->size()) {
            const uint16_t type = static_cast<uint16_t>(((*extensions)[position] << 8) | (*extensions)[position + 1]);
            const uint16_t length =
                    static_cast<uint16_t>(((*extensions)[position + 2] << 8) | (*extensions)[position + 3]);
            position += 4;
            if (position + length > extensions->size()) {
                return false;
            }
            if (type == 0x0033 && length >= 4 + 32) {
                const uint16_t group =
                        static_cast<uint16_t>(((*extensions)[position] << 8) | (*extensions)[position + 1]);
                const uint16_t key_length =
                        static_cast<uint16_t>(((*extensions)[position + 2] << 8) | (*extensions)[position + 3]);
                if (group == 0x001d && key_length == 32) {
                    for (size_t index = 0; index < 32; ++index) {
                        server_public[index] = (*extensions)[position + 4 + index];
                    }
                    found_share = true;
                }
            }
            position += length;
        }
        if (!found_share) {
            return false;
        }
        state.transcript.insert(state.transcript.end(), ch_message.begin(), ch_message.end());
        state.transcript.insert(state.transcript.end(), payload.begin(), payload.end());
        const x25519_public_key shared_array = x25519::exchange(state.client_private, server_public);
        const byte_vector shared(shared_array.begin(), shared_array.end());
        const size_t hash_size = tls_hash_size(state.hash);
        const byte_vector zeros(hash_size, 0);
        const byte_vector early = tls_hkdf_extract(state.hash, zeros.view(), zeros.view());
        const byte_vector derived = tls13_derive_secret(state.hash, early.view(), "derived", const_byte_view());
        state.handshake_secret = tls_hkdf_extract(state.hash, derived.view(), shared.view());
        state.client_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "c hs traffic", state.transcript.view());
        state.server_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "s hs traffic", state.transcript.view());
        state.client_handshake_write.init(tls_version::tls_1_3,
                                          traffic_keys_for(state.suite, state.client_handshake_secret.view()), false);
        state.server_handshake_read.init(tls_version::tls_1_3,
                                         traffic_keys_for(state.suite, state.server_handshake_secret.view()), false);
        return true;
    }

    bool read_server_flight13(tcp_socket& socket, tls13_client_test_state& state) {
        while (true) {
            byte_t record_type = 0;
            byte_vector payload;
            if (!recv_tls_record(socket, record_type, payload) || record_type != 23) {
                return false;
            }
            tls_content_type inner = tls_content_type::handshake;
            const optional<byte_vector> plaintext = state.server_handshake_read.open(
                    static_cast<tls_content_type>(record_type), inner, const_byte_view(payload.data(), payload.size()));
            if (!plaintext || inner != tls_content_type::handshake) {
                return false;
            }
            size_t offset = 0;
            bool finished = false;
            while (offset + 4 <= plaintext->size()) {
                const byte_t type = (*plaintext)[offset];
                const size_t length = (static_cast<size_t>((*plaintext)[offset + 1]) << 16) |
                                      (static_cast<size_t>((*plaintext)[offset + 2]) << 8) | (*plaintext)[offset + 3];
                if (offset + 4 + length > plaintext->size()) {
                    return false;
                }
                state.transcript.insert(state.transcript.end(), plaintext->begin() + static_cast<ptrdiff_t>(offset),
                                        plaintext->begin() + static_cast<ptrdiff_t>(offset + 4 + length));
                if (type == 13 && length >= 1) {
                    const size_t context_length = (*plaintext)[offset + 4];
                    if (context_length + 1 <= length) {
                        state.cert_context.assign(plaintext->begin() + static_cast<ptrdiff_t>(offset + 5),
                                                  plaintext->begin() +
                                                          static_cast<ptrdiff_t>(offset + 5 + context_length));
                        state.certificate_requested = true;
                    }
                }
                if (type == 20) {
                    finished = true;
                }
                offset += 4 + length;
            }
            if (finished) {
                break;
            }
        }
        const size_t hash_size = tls_hash_size(state.hash);
        const byte_vector zeros(hash_size, 0);
        const byte_vector derived =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "derived", const_byte_view());
        const byte_vector master = tls_hkdf_extract(state.hash, derived.view(), zeros.view());
        state.client_application_secret =
                tls13_derive_secret(state.hash, master.view(), "c ap traffic", state.transcript.view());
        state.server_application_secret =
                tls13_derive_secret(state.hash, master.view(), "s ap traffic", state.transcript.view());
        state.client_application_write.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_application_secret.view()), false);
        state.server_application_read.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()), false);
        return true;
    }

    bool send_client_handshake13(tcp_socket& socket, tls13_client_test_state& state, const byte_t type,
                                 const const_byte_view body, const bool append_transcript) {
        const byte_vector message = build_handshake_message(type, body);
        if (append_transcript) {
            state.transcript.insert(state.transcript.end(), message.begin(), message.end());
        }
        const byte_vector sealed = state.client_handshake_write.seal(tls_content_type::handshake, message.view());
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    byte_vector make_client_finished13(tls13_client_test_state& state) {
        const byte_vector finished_key =
                tls_hkdf_expand_label(state.hash, state.client_handshake_secret.view(), "finished", const_byte_view(),
                                      tls_hash_size(state.hash));
        const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
        return tls_hmac(state.hash, finished_key.view(), digest.view());
    }

    byte_vector make_certificate_body_with_context(const byte_vector& context, const byte_vector& certificate_der,
                                                   const byte_vector& entry_extensions) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
        list_writer.write_bytes(certificate_der);
        list_writer.write_be16(static_cast<uint16_t>(entry_extensions.size()));
        list_writer.write_bytes(entry_extensions);
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(static_cast<uint8_t>(context.size()));
        writer.write_bytes(context);
        writer.write_be24(static_cast<uint32_t>(list.size()));
        writer.write_bytes(list);
        return body;
    }

    template <typename Script>
    void expect_tls13_server_rejected(ssl_context& context, Script script, const char* expected) {
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            tls13_client_test_state state;
            if (!send_client_hello13_and_derive(socket, state)) {
                return;
            }
            if (!read_server_flight13(socket, state)) {
                return;
            }
            script(socket, state);
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    }

    byte_vector make_client_certificate_verify_body(tls13_client_test_state& state, const private_key& key) {
        const uint16_t scheme_code = key.type() == public_key::algorithm::rsa ? 0x0804 : 0x0403;
        const optional<signature_algorithm> algorithm = signature_from_code(scheme_code);
        if (!algorithm) {
            return {};
        }
        const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
        const byte_vector content = make_certificate_verify_content("client", digest.view());
        const byte_vector signature = key.sign(*algorithm, content.view());
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(scheme_code);
        writer.write_be16(static_cast<uint16_t>(signature.size()));
        writer.write_bytes(signature);
        return body;
    }

    template <typename BodyBuilder>
    void expect_tls13_server_rejects_client_certificate(ssl_context& context, BodyBuilder builder,
                                                        const char* expected) {
        expect_tls13_server_rejected(
                context,
                [&](tcp_socket& socket, tls13_client_test_state& state) {
                    const byte_vector body = builder(state);
                    (void) send_client_handshake13(socket, state, 11, body.view(), true);
                },
                expected);
    }

    template <typename BodyBuilder>
    void expect_tls13_server_rejects_client_cv(ssl_context& context, const byte_vector& cert_der, BodyBuilder builder,
                                               const char* expected) {
        expect_tls13_server_rejected(
                context,
                [&](tcp_socket& socket, tls13_client_test_state& state) {
                    const byte_vector cert_body =
                            make_certificate_body_with_context(byte_vector(), cert_der, byte_vector());
                    (void) send_client_handshake13(socket, state, 11, cert_body.view(), true);
                    const byte_vector cv = builder(state);
                    (void) send_client_handshake13(socket, state, 15, cv.view(), false);
                },
                expected);
    }

    template <typename Script, typename After>
    bool drive_tls13_post_handshake(ssl_context& context, const byte_vector& cert, const private_key& key,
                                    Script script, After after) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return false;
        }
        atomic<bool> stop{false};
        atomic<bool> start{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                tcp_socket socket = move(*pending);
                socket.set_nonblocking(false);
                try {
                    offered_client_hello hello;
                    if (!receive_client_hello(socket, hello)) {
                        return;
                    }
                    tls13_test_state state;
                    if (!accept_tls13_server(socket, hello, state)) {
                        return;
                    }
                    if (!send_valid_server_flight13(socket, state, cert, key)) {
                        return;
                    }
                    {
                        socket.set_receive_timeout(milliseconds(1000));
                        byte_t finished_type = 0;
                        byte_vector finished_payload;
                        (void) try_recv_tls_record(socket, finished_type, finished_payload);
                        socket.set_receive_timeout(milliseconds(0));
                    }
                    while (!start.load() && !stop.load()) {
                        this_thread::sleep_for(milliseconds(1));
                    }
                    if (!start.load()) {
                        return;
                    }
                    script(socket, state);
                    this_thread::sleep_for(milliseconds(120));
                } catch (...) {
                }
                return;
            }
        });
        bool established = false;
        {
            tcp_socket socket;
            socket.open();
            if (socket.connect(*endpoint, milliseconds(5000))) {
                socket.set_receive_timeout(milliseconds(2000));
                try {
                    ssl_stream stream(context);
                    stream.set_fd(socket.native_handle());
                    stream.set_peer_identity("localhost");
                    established = stream.connect();
                    start.store(true);
                    if (established) {
                        after(stream);
                    }
                    stream.close();
                } catch (...) {
                    start.store(true);
                }
            } else {
                start.store(true);
            }
        }
        stop.store(true);
        if (server_thread.joinable()) {
            server_thread.join();
        }
        return established;
    }

    void send_server_post_handshake13(tcp_socket& socket, tls13_test_state& state, const byte_t type,
                                      const const_byte_view body) {
        const byte_vector message = build_handshake_message(type, body);
        const byte_vector sealed = state.server_application_write.seal(tls_content_type::handshake, message.view());
        if (!sealed.empty()) {
            send_tls_record(socket, 23, sealed.view());
        }
    }

    void send_server_application13(tcp_socket& socket, tls13_test_state& state, const const_byte_view data) {
        const byte_vector sealed = state.server_application_write.seal(tls_content_type::application_data, data);
        if (!sealed.empty()) {
            send_tls_record(socket, 23, sealed.view());
        }
    }

    void rotate_server_application_secret13(tls13_test_state& state) {
        state.server_application_secret =
                tls_hkdf_expand_label(state.hash, state.server_application_secret.view(), "traffic upd",
                                      const_byte_view(), tls_hash_size(state.hash));
        state.server_application_write.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()), false);
    }

    byte_vector make_tls12_client_hello_body(const byte_vector& suites, const byte_vector& extensions,
                                             const byte_vector& compression = byte_vector{0x01, 0x00},
                                             const byte_vector& session_id = byte_vector()) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(byte_vector(32, 0x42));
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(static_cast<uint16_t>(suites.size()));
        writer.write_bytes(suites);
        writer.write_u8(static_cast<uint8_t>(compression.size()));
        writer.write_bytes(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector tls12_default_extensions() {
        byte_vector extensions;
        const byte_vector groups{0x00, 0x02, 0x00, 0x1d};
        append_extension_bytes(extensions, 0x000a, groups);
        const byte_vector algorithms{0x00, 0x04, 0x08, 0x04, 0x04, 0x01};
        append_extension_bytes(extensions, 0x000d, algorithms);
        return extensions;
    }

    byte_vector make_tls12_certificate_body(const byte_vector& certificate_der) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
        list_writer.write_bytes(certificate_der);
        byte_vector body;
        byte_writer writer(body);
        writer.write_be24(static_cast<uint32_t>(list.size()));
        writer.write_bytes(list);
        return body;
    }

    byte_vector make_tls12_client_key_exchange_body(const byte_vector& public_key) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(static_cast<uint8_t>(public_key.size()));
        writer.write_bytes(public_key);
        return body;
    }

    template <typename Script>
    void expect_tls12_server_rejected(ssl_context& context, Script script, const char* expected) {
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            script(socket);
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    }

    bool send_tls12_client_hello_and_read_flight(tcp_socket& socket, const byte_vector& hello_body,
                                                 byte_t* server_certificate_request_seen = nullptr) {
        const byte_vector hello = build_handshake_message(1, hello_body.view());
        send_tls_record(socket, 22, hello.view(), 0x0301);
        while (true) {
            byte_t type = 0;
            byte_vector payload;
            if (!recv_tls_record(socket, type, payload) || type != 22 || payload.empty()) {
                return false;
            }
            if (server_certificate_request_seen != nullptr && payload[0] == 13) {
                *server_certificate_request_seen = 1;
            }
            if (payload[0] == 14) {
                return true;
            }
        }
    }

    void send_tls12_handshake(tcp_socket& socket, const byte_t type, const const_byte_view body) {
        const byte_vector message = build_handshake_message(type, body);
        send_tls_record(socket, 22, message.view());
    }

    void send_tls13_client_hello_raw(tcp_socket& socket, const byte_vector& extra_extensions) {
        const x25519_private_key private_key_value = x25519::generate_private();
        const x25519_public_key public_key_value = x25519::public_from_private(private_key_value);
        const byte_vector message = build_tls13_client_hello_message(public_key_value, extra_extensions);
        send_tls_record(socket, 22, message.view(), 0x0301);
    }

    void expect_tls13_server_raw_rejected(ssl_context& context, const byte_vector& extra_extensions,
                                          const char* expected) {
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            send_tls13_client_hello_raw(socket, extra_extensions);
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        if (expected != nullptr) {
            EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
        }
    }

    byte_vector make_tls12_server_hello_body(const byte_vector& session_id, const byte_vector& extensions,
                                             const uint16_t cipher = 0xc02f, const uint8_t compression = 0,
                                             const uint16_t legacy = 0x0303) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(legacy);
        writer.write_bytes(byte_vector(32, 0x55));
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(cipher);
        writer.write_u8(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    template <typename HelloBuilder, typename Script>
    client_handshake_result drive_tls12_client_with_server_hello(ssl_context& context, HelloBuilder hello_builder,
                                                                 Script script) {
        return run_client_against_server(context, "localhost", [&](tcp_socket& socket) {
            offered_client_hello hello;
            if (!receive_client_hello(socket, hello)) {
                return;
            }
            const byte_vector body = hello_builder(hello);
            send_tls_record(socket, 22, build_handshake_message(2, body.view()).view());
            script(socket, hello);
            socket.set_receive_timeout(milliseconds(1200));
            byte_t type = 0;
            byte_vector payload;
            (void) try_recv_tls_record(socket, type, payload);
        });
    }

    template <typename Script>
    client_handshake_result drive_tls12_client_after_server_hello(ssl_context& context, Script script) {
        return drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    return make_tls12_server_hello_body(hello.session_id, byte_vector());
                },
                script);
    }

    template <typename InitialBuilder, typename Script>
    client_handshake_result drive_tls12_client_after_server_hello(ssl_context& context, InitialBuilder initial,
                                                                  Script script) {
        return drive_tls12_client_with_server_hello(
                context,
                [&](const offered_client_hello& hello) {
                    return make_tls12_server_hello_body(hello.session_id, initial(hello));
                },
                script);
    }

    void send_plain_handshake(tcp_socket& socket, const byte_t type, const const_byte_view body) {
        send_tls_record(socket, 22, build_handshake_message(type, body).view());
    }

    bool complete_tls13_server_handshake(tcp_socket& socket) {
        tls13_client_test_state state;
        if (!send_client_hello13_and_derive(socket, state)) {
            return false;
        }
        if (!read_server_flight13(socket, state)) {
            return false;
        }
        const byte_vector finished = make_client_finished13(state);
        (void) send_client_handshake13(socket, state, 20, finished.view(), false);
        this_thread::sleep_for(milliseconds(100));
        return true;
    }

    void send_server_handshake_flight_with_certificate_extensions(tcp_socket& socket, tls13_test_state& state,
                                                                  const byte_vector& certificate_der,
                                                                  const private_key& key,
                                                                  const byte_vector& certificate_extensions) {
        if (!send_server_handshake13(socket, state, 8, make_ee_body(byte_vector()).view())) {
            return;
        }
        if (!send_server_handshake13(socket, state, 11,
                                     make_certificate13_body(certificate_der, certificate_extensions).view())) {
            return;
        }
        const byte_vector verify = make_server_certificate_verify_body(state, key);
        if (verify.empty() || !send_server_handshake13(socket, state, 15, verify.view())) {
            return;
        }
        if (!send_server_finished13(socket, state)) {
            return;
        }
        derive_test_application_secrets(state);
        state.server_application_write.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()), false);
        state.client_application_read.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_application_secret.view()), false);
    }
} // namespace


TEST(TlsHandshakeMalformedTest, ServerRejectsMalformedClientHello) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const client_hello_builder valid;
    const byte_vector valid_record = wrap_record(tls_content_type::handshake, valid.build());

    vector<malformed_case> cases;
    cases.push_back({"empty_record", wrap_record(tls_content_type::handshake, byte_vector())});
    cases.push_back({"truncated_record_header", byte_vector{22, 0x03, 0x01}});
    {
        byte_vector record = valid_record;
        record.resize(record.size() / 2);
        cases.push_back({"truncated_client_hello", record});
    }
    {
        byte_vector message = valid.build();
        message[2] = 0xFF;
        message[3] = 0xFF;
        cases.push_back({"oversized_handshake_length", wrap_record(tls_content_type::handshake, message)});
    }
    {
        client_hello_builder builder = valid;
        builder.session_id_length = 33;
        cases.push_back({"session_id_too_long", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.compression_list = false;
        cases.push_back({"non_null_compression", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.suites = {0xC02F};
        cases.push_back({"tls12_only_suites", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.suites = {};
        cases.push_back({"empty_suite_list", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.duplicate_key_share = true;
        cases.push_back({"duplicate_key_share", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.early_data = true;
        cases.push_back({"early_data", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.legacy_version = 0x0301;
        cases.push_back({"bad_legacy_version", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.supported_versions = false;
        cases.push_back({"no_supported_versions", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.psk_modes = true;
        builder.pre_shared_key = true;
        cases.push_back({"bogus_psk_binder", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x03, 0x00, 0x00, 0x00};
        cases.push_back({"empty_sni_hostname", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        const char* name = "bad host";
        builder.sni_data = {0x00, 0x0B, 0x00, 0x00, 0x08};
        for (const char* chr = name; *chr != '\0'; ++chr) {
            builder.sni_data.push_back(static_cast<byte_t>(*chr));
        }
        cases.push_back({"invalid_sni_characters", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x04, 0x00, 0x00, 0x00};
        cases.push_back({"sni_list_length_mismatch", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_sni = true;
        builder.sni_data = {0x00, 0x08, 0x00, 0x00, 0x01, 'a', 0x00, 0x00, 0x01, 'b'};
        cases.push_back({"duplicate_sni_hostname", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x03, 0x04, 0x03, 0x08};
        cases.push_back({"signature_algorithms_odd_length", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x02, 0x04, 0x03, 0x00};
        cases.push_back({"signature_algorithms_trailing", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x04, 0x04, 0x03, 0x04, 0x03};
        cases.push_back({"signature_algorithms_duplicate", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = {0x00, 0x00};
        cases.push_back({"signature_algorithms_empty", wrap_record(tls_content_type::handshake, builder.build())});
    }
    {
        client_hello_builder builder = valid;
        builder.include_signature_algorithms_cert = true;
        builder.signature_algorithms_cert_data = {0x00, 0x03, 0x04, 0x03};
        cases.push_back(
                {"signature_algorithms_cert_odd_length", wrap_record(tls_content_type::handshake, builder.build())});
    }
    cases.push_back({"garbage_record", wrap_record(tls_content_type::handshake, byte_vector(64, 0xAB))});
    cases.push_back({"application_data_first", wrap_record(tls_content_type::application_data, byte_vector(32, 0xCD))});
    cases.push_back({"alert_instead_of_hello", wrap_record(tls_content_type::alert, byte_vector{0x02, 0x28})});
    cases.push_back({"record_overflow_length", []() {
                         byte_vector record{22, 0x03, 0x01, 0xFF, 0xFF};
                         const byte_vector payload = byte_vector(16, 0x00);
                         record.insert(record.end(), payload.begin(), payload.end());
                         return record;
                     }()});

    size_t rejected = 0;
    for (const malformed_case& entry: cases) {
        SCOPED_TRACE(entry.name);
        if (server_rejects(entry.record, string(entry.name) == "bogus_psk_binder")) {
            ++rejected;
        } else {
            ADD_FAILURE() << "server did not reject " << entry.name;
        }
    }
    EXPECT_GE(rejected, cases.size() - 1);
    EXPECT_GT(cases.size(), 12u);
}

TEST(TlsHandshakeMalformedTest, ServerSurvivesRepeatedMalformedConnections) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<size_t> handled{0};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(2));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
            } catch (...) {
            }
            handled.fetch_add(1);
        }
    });
    size_t connections = 0;
    for (size_t index = 0; index < 24; ++index) {
        const byte_vector payload = byte_vector(1 + index * 7, static_cast<byte_t>(index * 11 + 1));
        const byte_vector record = wrap_record(static_cast<tls_content_type>(20 + index % 4), payload);
        tcp_socket client;
        client.open();
        if (!client.connect(*endpoint, milliseconds(5000))) {
            continue;
        }
        client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
        this_thread::sleep_for(milliseconds(5));
        client.close();
        ++connections;
    }
    for (int attempt = 0; attempt < 200 && handled.load() < connections; ++attempt) {
        this_thread::sleep_for(milliseconds(5));
    }
    stop.store(true);
    server_thread.join();
    EXPECT_EQ(connections, 24u);
    EXPECT_EQ(handled.load(), connections);
}

TEST(TlsClientHandshakeMalformedTest, RejectsMalformedServerHelloVariants) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const byte_vector public_key(32, 0x11);
    expect_tls13_server_hello_rejected(
            context, [](const offered_client_hello&) { return byte_vector(); }, "malformed ServerHello");
    expect_tls13_server_hello_rejected(
            context, [](const offered_client_hello&) { return byte_vector(1, 0x03); }, "malformed ServerHello");
    expect_tls13_server_hello_rejected(
            context,
            [](const offered_client_hello&) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(byte_vector(32, 0x22));
                writer.write_u8(5);
                writer.write_bytes(byte_vector(2, 0x33));
                return body;
            },
            "malformed ServerHello");
    expect_tls13_server_hello_rejected(
            context,
            [](const offered_client_hello& hello) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(byte_vector(32, 0x22));
                writer.write_u8(static_cast<uint8_t>(hello.session_id.size()));
                writer.write_bytes(hello.session_id);
                writer.write_be16(0x1301);
                writer.write_u8(0);
                return body;
            },
            "malformed ServerHello");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                const byte_vector body =
                        make_server_hello_body(0x0301, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
                return body;
            },
            "unsupported TLS legacy version");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                const byte_vector body =
                        make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 1, extensions);
                return body;
            },
            "non-null compression method");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                const byte_vector body =
                        make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1304, 0, extensions);
                return body;
            },
            "unsupported cipher suite");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                const byte_vector body =
                        make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
                byte_vector wrong_session = hello.session_id;
                wrong_session[0] = static_cast<byte_t>(wrong_session[0] ^ 0x01U);
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), wrong_session, 0x1301, 0, extensions);
            },
            "legacy_session_id echo mismatch");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_t malformed_extensions[12] = {0x00, 0x2b, 0x00, 0x02, 0x03, 0x04,
                                                         0x00, 0x33, 0x00, 0x05, 0x03, 0x04};
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0,
                                              byte_vector(malformed_extensions, malformed_extensions + 12));
            },
            "malformed ServerHello extensions");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions = valid_tls13_server_extensions(public_key);
                append_extension_bytes(extensions, 0x0010, byte_vector());
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "unrequested extension");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, byte_vector());
                append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x001d, public_key));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "server did not select TLS 1.3");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, byte_vector(1, 0x03));
                append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x001d, public_key));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "server did not select TLS 1.3");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0303));
                append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x001d, public_key));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "unsupported TLS version");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "missing key_share");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                append_extension_bytes(extensions, 0x0033, byte_vector(1, 0x00));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "malformed key_share");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                byte_vector share;
                byte_writer writer(share);
                writer.write_be16(0x001d);
                writer.write_be16(32);
                writer.write_bytes(byte_vector(4, 0x44));
                append_extension_bytes(extensions, 0x0033, share);
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "malformed key_share");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x0017, public_key));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "unsupported key share group");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                append_extension_bytes(extensions, 0x0033, extension_key_share_data(0x001d, byte_vector(16, 0x55)));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "unsupported key share group");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions = valid_tls13_server_extensions(public_key);
                append_extension_bytes(extensions, 0x0029, byte_vector(2, 0x00));
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1301, 0, extensions);
            },
            "invalid pre_shared_key selection");
    expect_tls13_server_hello_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0xCCA8, 0, extensions);
            },
            "server selected a cipher suite we did not offer");
    ssl_context configured(ssl_method::tls_client);
    configured.set_verify_mode(ssl_verify::none);
    configured.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    expect_tls13_server_hello_rejected(
            configured,
            [&](const offered_client_hello& hello) {
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0x1302, 0, extensions);
            },
            "server selected a cipher suite we did not offer");
    ssl_context strict_min(ssl_method::tls_client);
    strict_min.set_verify_mode(ssl_verify::none);
    strict_min.set_min_version(tls_version::tls_1_3);
    expect_tls13_server_hello_rejected(
            strict_min,
            [&](const offered_client_hello& hello) {
                return make_server_hello_body(0x0303, byte_vector(32, 0x22), hello.session_id, 0xC02F, 0,
                                              byte_vector());
            },
            "server selected TLS 1.2 while min_version is TLS 1.3");
}

TEST(TlsClientHandshakeMalformedTest, RejectsMalformedHelloRetryRequestVariants) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const byte_vector share_extension;
    expect_tls13_hrr_rejected(
            context,
            [](const offered_client_hello& hello) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(make_retry_random());
                return body;
            },
            "malformed HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [](const offered_client_hello&) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(make_retry_random());
                writer.write_u8(0);
                return body;
            },
            "malformed HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [](const offered_client_hello&) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(make_retry_random());
                writer.write_u8(0);
                writer.write_be16(0x1301);
                writer.write_u8(0);
                return body;
            },
            "malformed HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0x0303);
                writer.write_bytes(make_retry_random());
                writer.write_u8(static_cast<uint8_t>(hello.session_id.size()));
                writer.write_bytes(hello.session_id);
                writer.write_be16(0x1301);
                writer.write_u8(0);
                writer.write_be16(64);
                writer.write_bytes(byte_vector(2, 0x00));
                return body;
            },
            "malformed HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1301, valid_hrr_extensions(), 0x0301);
            },
            "unsupported TLS legacy version");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1301, valid_hrr_extensions(), 0x0303, 1);
            },
            "invalid HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector wrong;
                if (!hello.session_id.empty()) {
                    wrong = hello.session_id;
                    wrong[0] = static_cast<byte_t>(wrong[0] ^ 0x01U);
                }
                return make_hrr_body(wrong, 0x1301, valid_hrr_extensions());
            },
            "invalid HelloRetryRequest");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1304, valid_hrr_extensions());
            },
            "unoffered cipher suite");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0xC02F, valid_hrr_extensions());
            },
            "non-TLS 1.3 cipher suite");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                const byte_t malformed[6] = {0x00, 0x2b, 0x00, 0x05, 0x03, 0x04};
                return make_hrr_body(hello.session_id, 0x1301, byte_vector(malformed, malformed + 6));
            },
            "malformed HelloRetryRequest extensions");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions = valid_hrr_extensions();
                append_extension_bytes(extensions, 0x0010, byte_vector());
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest contains an unrequested extension");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                byte_vector group;
                byte_writer writer(group);
                writer.write_be16(0x001d);
                append_extension_bytes(extensions, 0x0033, group);
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest did not select TLS 1.3");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, byte_vector(1, 0x03));
                byte_vector group;
                byte_writer writer(group);
                writer.write_be16(0x001d);
                append_extension_bytes(extensions, 0x0033, group);
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest did not select TLS 1.3");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0303));
                byte_vector group;
                byte_writer writer(group);
                writer.write_be16(0x001d);
                append_extension_bytes(extensions, 0x0033, group);
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest selected an unsupported TLS version");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest requested an unsupported key share group");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x002b, extension_supported_versions_data(0x0304));
                byte_vector group;
                byte_writer writer(group);
                writer.write_be16(0x0017);
                append_extension_bytes(extensions, 0x0033, group);
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "HelloRetryRequest requested an unsupported key share group");
    expect_tls13_hrr_rejected(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions = valid_hrr_extensions();
                append_extension_bytes(extensions, 0x002c, byte_vector());
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            "malformed HelloRetryRequest cookie");
    ssl_context configured(ssl_method::tls_client);
    configured.set_verify_mode(ssl_verify::none);
    configured.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    expect_tls13_hrr_rejected(
            configured,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1302, valid_hrr_extensions());
            },
            "unoffered cipher suite");
}

TEST(TlsClientHandshakeMalformedTest, HandlesHelloRetryRequestSecondFlightErrors) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result second_hrr = drive_tls13_client_through_hrr(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1301, valid_hrr_extensions());
            },
            [&](const offered_client_hello& second) {
                return build_handshake_message(2,
                                               make_hrr_body(second.session_id, 0x1301, valid_hrr_extensions()).view());
            });
    EXPECT_FALSE(second_hrr.established);
    EXPECT_NE(second_hrr.error.find("received a second HelloRetryRequest"), string::npos) << second_hrr.error.data();
    const client_handshake_result wrong_type = drive_tls13_client_through_hrr(
            context,
            [&](const offered_client_hello& hello) {
                return make_hrr_body(hello.session_id, 0x1301, valid_hrr_extensions());
            },
            [](const offered_client_hello&) { return build_handshake_message(8, const_byte_view()); });
    EXPECT_FALSE(wrong_type.established);
    EXPECT_NE(wrong_type.error.find("expected ServerHello after HelloRetryRequest"), string::npos)
            << wrong_type.error.data();
    const client_handshake_result valid = drive_tls13_client_through_hrr(
            context,
            [&](const offered_client_hello& hello) {
                byte_vector extensions = valid_hrr_extensions();
                append_extension_bytes(extensions, 0x002c, byte_vector(4, 0x77));
                return make_hrr_body(hello.session_id, 0x1301, extensions);
            },
            [](const offered_client_hello& second) {
                const x25519_private_key server_private = x25519::generate_private();
                const x25519_public_key server_public = x25519::public_from_private(server_private);
                const byte_vector public_key(server_public.begin(), server_public.end());
                const byte_vector extensions = valid_tls13_server_extensions(public_key);
                const byte_vector body =
                        make_server_hello_body(0x0303, byte_vector(32, 0x5a), second.session_id, 0x1301, 0, extensions);
                return build_handshake_message(2, body.view());
            });
    EXPECT_FALSE(valid.established);
    EXPECT_EQ(valid.error.find("HelloRetryRequest"), string::npos) << valid.error.data();
    EXPECT_EQ(valid.error.find("ServerHello"), string::npos) << valid.error.data();
}

TEST(TlsClientEncryptedFlightTest, RejectsMalformedEncryptedExtensions) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 8, byte_vector(1, 0x00).view());
            },
            "malformed EncryptedExtensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(5);
                writer.write_u8(0x00);
                (void) send_server_handshake13(socket, state, 8, body.view());
            },
            "malformed EncryptedExtensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector body;
                byte_writer writer(body);
                writer.write_be16(0);
                writer.write_u8(0x00);
                (void) send_server_handshake13(socket, state, 8, body.view());
            },
            "malformed EncryptedExtensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t malformed[6] = {0x00, 0x2b, 0x00, 0x05, 0x03, 0x04};
                (void) send_server_handshake13(socket, state, 8,
                                               make_ee_body(byte_vector(malformed, malformed + 6)).view());
            },
            "malformed EncryptedExtensions extensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0005, byte_vector());
                (void) send_server_handshake13(socket, state, 8, make_ee_body(extensions).view());
            },
            "EncryptedExtensions contains an unrequested extension");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0000, byte_vector(2, 0x01));
                (void) send_server_handshake13(socket, state, 8, make_ee_body(extensions).view());
            },
            "EncryptedExtensions contains an unrequested extension");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0010, byte_vector{0x00, 0x05, 0x02, 0x68});
                (void) send_server_handshake13(socket, state, 8, make_ee_body(extensions).view());
            },
            "malformed ALPN extension");
    ssl_context alpn_context(ssl_method::tls_client);
    alpn_context.set_verify_mode(ssl_verify::none);
    alpn_context.set_alpn_protos({"h2"});
    expect_tls13_flight_rejected(
            alpn_context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0010, byte_vector{0x00, 0x03, 0x02, 0x68, 0x33});
                (void) send_server_handshake13(socket, state, 8, make_ee_body(extensions).view());
            },
            "server selected an ALPN protocol we did not offer");
}

TEST(TlsClientEncryptedFlightTest, RejectsMalformedCertificateRequest) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 13, const_byte_view());
            },
            "malformed CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[1] = {0x00};
                (void) send_server_handshake13(socket, state, 13, const_byte_view(body, 1));
            },
            "malformed CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[4] = {0x00, 0x00, 0x05, 0x00};
                (void) send_server_handshake13(socket, state, 13, const_byte_view(body, 4));
            },
            "malformed CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[5] = {0x00, 0x00, 0x00, 0x00, 0x00};
                (void) send_server_handshake13(socket, state, 13, const_byte_view(body, 5));
            },
            "malformed CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t malformed[6] = {0x00, 0x2b, 0x00, 0x05, 0x03, 0x04};
                (void) send_server_handshake13(
                        socket, state, 13, make_certificate_request_body(byte_vector(malformed, malformed + 6)).view());
            },
            "malformed CertificateRequest extensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0005, byte_vector());
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "CertificateRequest contains an unrequested extension");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x002f, byte_vector{0x00, 0x00});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed certificate_authorities extension");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0030, byte_vector(1, 0x00));
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed oid_filters extension");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x002f, byte_vector{0x00, 0x03, 0x00, 0x01, 0x41});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "CertificateRequest is missing signature_algorithms");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x000d, byte_vector{0x00, 0x00});
                append_extension_bytes(extensions, 0x002f, byte_vector{0x00, 0x03, 0x00, 0x01, 0x41});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed signature_algorithms in CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x000d, byte_vector{0x00});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed signature_algorithms in CertificateRequest");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x000d, byte_vector{0x00, 0x03, 0x04, 0x03, 0x00});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed signature_algorithms in CertificateRequest");
    const client_handshake_result valid = drive_tls13_client_with_flight(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key& key) {
                const byte_vector extensions =
                        make_extension_bytes(0x000d, encode_signature_algorithms({0x0403, 0x0807}));
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
                (void) send_valid_server_flight13(socket, state, cert_der, key);
                drain_client_records(socket, 3);
            });
    EXPECT_TRUE(valid.established) << valid.error.data();
}

TEST(TlsClientEncryptedFlightTest, RejectsMalformedCertificateAndCertificateVerify) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 11, const_byte_view());
            },
            "malformed Certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[2] = {0x00, 0x00};
                (void) send_server_handshake13(socket, state, 11, const_byte_view(body, 2));
            },
            "malformed Certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[5] = {0x00, 0x00, 0x00, 0x00, 0x00};
                (void) send_server_handshake13(socket, state, 11, const_byte_view(body, 5));
            },
            "malformed Certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[6] = {0x00, 0x00, 0x00, 0x02, 0x00, 0x00};
                (void) send_server_handshake13(socket, state, 11, const_byte_view(body, 6));
            },
            "malformed certificate chain");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_t body[8] = {0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x05, 0x30};
                (void) send_server_handshake13(socket, state, 11, const_byte_view(body, 8));
            },
            "malformed Certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector list;
                byte_writer list_writer(list);
                list_writer.write_be24(2);
                const byte_t bad_der[2] = {0x30, 0x00};
                list_writer.write_bytes(bad_der, 2);
                byte_vector body;
                byte_writer writer(body);
                writer.write_u8(0);
                writer.write_be24(static_cast<uint32_t>(list.size()));
                writer.write_bytes(list);
                (void) send_server_handshake13(socket, state, 11, body.view());
            },
            "failed to parse peer certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                byte_vector list;
                byte_writer list_writer(list);
                list_writer.write_be24(static_cast<uint32_t>(cert_der.size()));
                list_writer.write_bytes(cert_der);
                byte_vector body;
                byte_writer writer(body);
                writer.write_u8(0);
                writer.write_be24(static_cast<uint32_t>(list.size()));
                writer.write_bytes(list);
                (void) send_server_handshake13(socket, state, 11, body.view());
            },
            "malformed certificate extensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                byte_vector list;
                byte_writer list_writer(list);
                list_writer.write_be24(static_cast<uint32_t>(cert_der.size()));
                list_writer.write_bytes(cert_der);
                list_writer.write_be16(5);
                list_writer.write_u8(0x00);
                byte_vector body;
                byte_writer writer(body);
                writer.write_u8(0);
                writer.write_be24(static_cast<uint32_t>(list.size()));
                writer.write_bytes(list);
                (void) send_server_handshake13(socket, state, 11, body.view());
            },
            "malformed certificate extensions");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0005, byte_vector());
                (void) send_server_handshake13(socket, state, 11, make_certificate13_body(cert_der, extensions).view());
            },
            "unexpected certificate entry extension");
    ssl_context ocsp_context(ssl_method::tls_client);
    ocsp_context.set_verify_mode(ssl_verify::none);
    ocsp_context.enable_ocsp_stapling(true);
    expect_tls13_flight_rejected(
            ocsp_context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                const byte_t malformed[5] = {0x00, 0x05, 0x00, 0x02, 0x01};
                (void) send_server_handshake13(
                        socket, state, 11,
                        make_certificate13_body(cert_der, byte_vector(malformed, malformed + 5)).view());
            },
            "malformed certificate entry extensions");
    expect_tls13_flight_rejected(
            ocsp_context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0010, byte_vector());
                (void) send_server_handshake13(socket, state, 11, make_certificate13_body(cert_der, extensions).view());
            },
            "unexpected certificate entry extension");
    expect_tls13_flight_rejected(
            ocsp_context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                const byte_vector extensions = make_extension_bytes(0x0005, byte_vector{0x01});
                (void) send_server_handshake13(socket, state, 11, make_certificate13_body(cert_der, extensions).view());
            },
            "malformed status_request extension");
    expect_tls13_flight_rejected(
            ocsp_context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                const byte_vector extensions =
                        make_extension_bytes(0x0005, byte_vector{0x01, 0x00, 0x00, 0x02, 0x30, 0x00});
                (void) send_server_handshake13(socket, state, 11, make_certificate13_body(cert_der, extensions).view());
            },
            "malformed OCSP response in certificate entry");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 15, const_byte_view());
            },
            "CertificateVerify before Certificate");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                const byte_t body[1] = {0x00};
                (void) send_server_handshake13(socket, state, 15, const_byte_view(body, 1));
            },
            "malformed CertificateVerify");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                const byte_t body[3] = {0x08, 0x04, 0x00};
                (void) send_server_handshake13(socket, state, 15, const_byte_view(body, 3));
            },
            "malformed CertificateVerify");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                const byte_t body[5] = {0x08, 0x04, 0x00, 0x05, 0x01};
                (void) send_server_handshake13(socket, state, 15, const_byte_view(body, 5));
            },
            "malformed CertificateVerify");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                const byte_t body[4] = {0xff, 0xff, 0x00, 0x00};
                (void) send_server_handshake13(socket, state, 15, const_byte_view(body, 4));
            },
            "unsupported CertificateVerify algorithm");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                const byte_t body[8] = {0x08, 0x04, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00};
                (void) send_server_handshake13(socket, state, 15, const_byte_view(body, 8));
            },
            "CertificateVerify signature verification failed");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 8, make_ee_body(byte_vector()).view());
                const byte_vector verify(32, 0x00);
                (void) send_server_handshake13(socket, state, 20, verify.view());
            },
            "server Finished verification failed");
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 8, make_ee_body(byte_vector()).view());
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, byte_vector()).view());
                (void) send_server_finished13(socket, state);
            },
            "server CertificateVerify is missing");
    ssl_context verify_context(ssl_method::tls_client);
    expect_tls13_flight_rejected(
            verify_context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 8, make_ee_body(byte_vector()).view());
                (void) send_server_finished13(socket, state);
            },
            "server certificate missing");
}

TEST(TlsServerClientFlightTest, RejectsMalformedClientCertificate) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    expect_tls13_server_rejects_client_certificate(
            context, [](tls13_client_test_state&) { return byte_vector(); }, "malformed client Certificate");
    expect_tls13_server_rejects_client_certificate(
            context, [](tls13_client_test_state&) { return byte_vector{0x00, 0x00}; }, "malformed client Certificate");
    expect_tls13_server_rejects_client_certificate(
            context, [](tls13_client_test_state&) { return byte_vector{0x00, 0x00, 0x00, 0x00, 0x00}; },
            "malformed client Certificate");
    expect_tls13_server_rejects_client_certificate(
            context, [](tls13_client_test_state&) { return byte_vector{0x00, 0x00, 0x00, 0x01, 0x00}; },
            "malformed client certificate chain");
    expect_tls13_server_rejects_client_certificate(
            context,
            [](tls13_client_test_state&) { return byte_vector{0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x03, 0x30}; },
            "malformed client certificate chain");
    expect_tls13_server_rejects_client_certificate(
            context,
            [](tls13_client_test_state&) { return byte_vector{0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x02, 0x30, 0x00}; },
            "failed to parse client certificate");
    expect_tls13_server_rejects_client_certificate(
            context,
            [&](tls13_client_test_state&) {
                byte_vector list;
                byte_writer writer(list);
                writer.write_be24(static_cast<uint32_t>(cert.size()));
                writer.write_bytes(cert);
                byte_vector body;
                byte_writer body_writer(body);
                body_writer.write_u8(0);
                body_writer.write_be24(static_cast<uint32_t>(list.size()));
                body_writer.write_bytes(list);
                return body;
            },
            "malformed client certificate extensions");
    expect_tls13_server_rejects_client_certificate(
            context,
            [&](tls13_client_test_state&) {
                byte_vector list;
                byte_writer writer(list);
                writer.write_be24(static_cast<uint32_t>(cert.size()));
                writer.write_bytes(cert);
                writer.write_be16(5);
                writer.write_u8(0x00);
                byte_vector body;
                byte_writer body_writer(body);
                body_writer.write_u8(0);
                body_writer.write_be24(static_cast<uint32_t>(list.size()));
                body_writer.write_bytes(list);
                return body;
            },
            "malformed client certificate extensions");
    expect_tls13_server_rejects_client_certificate(
            context,
            [&](tls13_client_test_state&) {
                const byte_vector extensions = make_extension_bytes(0x0005, byte_vector());
                return make_certificate_body_with_context(byte_vector(), cert, extensions);
            },
            "unexpected client certificate entry extension");
    ssl_context request_context(ssl_method::tls_server);
    ASSERT_TRUE(request_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    request_context.require_client_certificate();
    expect_tls13_server_rejects_client_certificate(
            request_context, [](tls13_client_test_state&) { return byte_vector{0x01, 0x00, 0x00, 0x00, 0x00}; },
            "client certificate context mismatch");
    expect_tls13_server_rejects_client_certificate(
            context,
            [&](tls13_client_test_state&) {
                return make_certificate_body_with_context(byte_vector(), cert, byte_vector());
            },
            "client certificate verification failed");
}

TEST(TlsServerClientFlightTest, RejectsMalformedClientCertificateVerifyAndFinished) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context trusted(ssl_method::tls_server);
    ASSERT_TRUE(trusted.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ASSERT_TRUE(trusted.load_verify_locations(resource_path("test-server.crt"), path()));
    expect_tls13_server_rejected(
            trusted,
            [](tcp_socket& socket, tls13_client_test_state& state) {
                const byte_t body[4] = {0x08, 0x04, 0x00, 0x00};
                (void) send_client_handshake13(socket, state, 15, const_byte_view(body, 4), false);
            },
            "client CertificateVerify without certificate");
    expect_tls13_server_rejects_client_cv(
            trusted, cert, [](tls13_client_test_state&) { return byte_vector(); },
            "malformed client CertificateVerify");
    expect_tls13_server_rejects_client_cv(
            trusted, cert, [](tls13_client_test_state&) { return byte_vector{0x08, 0x04, 0x00}; },
            "malformed client CertificateVerify");
    expect_tls13_server_rejects_client_cv(
            trusted, cert, [](tls13_client_test_state&) { return byte_vector{0x08, 0x04, 0x00, 0x05, 0x01}; },
            "malformed client CertificateVerify");
    expect_tls13_server_rejects_client_cv(
            trusted, cert, [](tls13_client_test_state&) { return byte_vector{0xff, 0xff, 0x00, 0x00}; },
            "unsupported client CertificateVerify algorithm");
    expect_tls13_server_rejects_client_cv(
            trusted, cert,
            [](tls13_client_test_state&) { return byte_vector{0x08, 0x04, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00}; },
            "client CertificateVerify signature verification failed");
    expect_tls13_server_rejected(
            trusted,
            [](tcp_socket& socket, tls13_client_test_state& state) {
                const byte_vector verify(32, 0x00);
                (void) send_client_handshake13(socket, state, 20, verify.view(), false);
            },
            "client Finished verification failed");
    expect_tls13_server_rejected(
            trusted,
            [](tcp_socket& socket, tls13_client_test_state& state) {
                (void) send_client_handshake13(socket, state, 8, const_byte_view(), false);
            },
            "unexpected client handshake message");
    expect_tls13_server_rejected(
            trusted,
            [&](tcp_socket& socket, tls13_client_test_state& state) {
                const byte_vector cert_body = make_certificate_body_with_context(byte_vector(), cert, byte_vector());
                (void) send_client_handshake13(socket, state, 11, cert_body.view(), true);
                const byte_vector finished = make_client_finished13(state);
                (void) send_client_handshake13(socket, state, 20, finished.view(), false);
            },
            "client CertificateVerify is required");
    ssl_context request_context(ssl_method::tls_server);
    ASSERT_TRUE(request_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    request_context.require_client_certificate();
    expect_tls13_server_rejected(
            request_context,
            [](tcp_socket& socket, tls13_client_test_state& state) {
                const byte_vector finished = make_client_finished13(state);
                (void) send_client_handshake13(socket, state, 20, finished.view(), false);
            },
            "client certificate is required");
    const server_run_result valid = run_server_against_client(trusted, [&](tcp_socket& socket) {
        tls13_client_test_state state;
        if (!send_client_hello13_and_derive(socket, state)) {
            return;
        }
        if (!read_server_flight13(socket, state)) {
            return;
        }
        const byte_vector cert_body = make_certificate_body_with_context(byte_vector(), cert, byte_vector());
        (void) send_client_handshake13(socket, state, 11, cert_body.view(), true);
        const byte_vector cv = make_client_certificate_verify_body(state, key);
        (void) send_client_handshake13(socket, state, 15, cv.view(), true);
        const byte_vector finished = make_client_finished13(state);
        (void) send_client_handshake13(socket, state, 20, finished.view(), false);
        this_thread::sleep_for(milliseconds(120));
    });
    EXPECT_TRUE(valid.accepted) << valid.error.data();
}

TEST(Tls13ClientPostHandshakeTest, RejectsMalformedNewSessionTicket) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const vector<byte_vector> malformed = {
            byte_vector(),
            byte_vector{0x00, 0x00, 0x0e, 0x10},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0x33, 0x00, 0x05, 0x00},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x02, 0xaa},
            byte_vector{0x00, 0x00, 0x0e, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0xaa, 0x00, 0x02},
    };
    for (const byte_vector& body: malformed) {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 4, body.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    const ssize_t count = stream.read(buffer, sizeof(buffer));
                    EXPECT_EQ(count, -1);
                    EXPECT_NE(stream.last_error().find("malformed NewSessionTicket"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
}

TEST(Tls13ClientPostHandshakeTest, HandlesNewSessionTicketAndKeyUpdate) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be32(0);
        writer.write_be32(0x12345678);
        writer.write_u8(0);
        writer.write_be16(1);
        writer.write_u8(0x33);
        writer.write_be16(0);
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 4, body.view());
                    this_thread::sleep_for(milliseconds(20));
                    const byte_vector data = byte_vector{0x6f, 0x6b};
                    send_server_application13(socket, state, data.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
                    EXPECT_EQ(stream.session(), nullptr);
                });
        EXPECT_TRUE(established);
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be32(300);
        writer.write_be32(0x12345678);
        writer.write_u8(0);
        writer.write_be16(0);
        writer.write_be16(0);
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 4, body.view());
                    this_thread::sleep_for(milliseconds(20));
                    const byte_vector data = byte_vector{0x6f, 0x6b};
                    send_server_application13(socket, state, data.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
                    EXPECT_EQ(stream.session(), nullptr);
                });
        EXPECT_TRUE(established);
    }
    {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be32(3600);
        writer.write_be32(0x12345678);
        writer.write_u8(2);
        writer.write_u8(0x01);
        writer.write_u8(0x02);
        writer.write_be16(2);
        writer.write_u8(0xaa);
        writer.write_u8(0xbb);
        writer.write_be16(0);
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 4, body.view());
                    this_thread::sleep_for(milliseconds(20));
                    const byte_vector data = byte_vector{0x6f, 0x6b};
                    send_server_application13(socket, state, data.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
                    EXPECT_NE(stream.session(), nullptr);
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    const byte_t update[1] = {0};
                    send_server_post_handshake13(socket, state, 24, const_byte_view(update, 1));
                    rotate_server_application_secret13(state);
                    this_thread::sleep_for(milliseconds(20));
                    const byte_vector data = byte_vector{0x6f, 0x6b};
                    send_server_application13(socket, state, data.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    const byte_t update[1] = {1};
                    send_server_post_handshake13(socket, state, 24, const_byte_view(update, 1));
                    rotate_server_application_secret13(state);
                    this_thread::sleep_for(milliseconds(20));
                    const byte_vector data = byte_vector{0x6f, 0x6b};
                    send_server_application13(socket, state, data.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
                });
        EXPECT_TRUE(established);
    }
    const vector<byte_vector> malformed_updates = {byte_vector(), byte_vector{0x02}};
    for (const byte_vector& body: malformed_updates) {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [&](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 24, body.view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("malformed KeyUpdate"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) {
                    send_server_post_handshake13(socket, state, 8, const_byte_view());
                },
                [](ssl_stream& stream) {
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("unexpected post-handshake message"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
}

TEST(Tls12ServerMalformedTest, RejectsMalformedClientHello) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const byte_vector suites{0xc0, 0x2f, 0xc0, 0x2b};
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                const byte_t body[1] = {0x03};
                send_tls12_handshake(socket, 1, const_byte_view(body, 1));
            },
            "malformed ClientHello");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                const byte_vector session_id(33, 0x11);
                const byte_vector body = make_tls12_client_hello_body(suites, tls12_default_extensions(),
                                                                      byte_vector{0x01, 0x00}, session_id);
                send_tls12_handshake(socket, 1, body.view());
            },
            "client session id is too long");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                const byte_vector body =
                        make_tls12_client_hello_body(suites, tls12_default_extensions(), byte_vector{0x01});
                send_tls12_handshake(socket, 1, body.view());
            },
            "client does not offer null compression");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                const byte_t malformed[6] = {0x00, 0x2b, 0x00, 0x05, 0x03, 0x04};
                const byte_vector body = make_tls12_client_hello_body(suites, byte_vector(malformed, malformed + 6),
                                                                      byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "malformed ClientHello extensions");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                byte_vector extensions = tls12_default_extensions();
                append_extension_bytes(extensions, 0x0005, byte_vector(1, 0x00));
                const byte_vector body = make_tls12_client_hello_body(suites, extensions, byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "malformed status_request extension");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                byte_vector extensions;
                const byte_vector groups{0x00, 0x02, 0x00, 0x1d};
                append_extension_bytes(extensions, 0x000a, groups);
                append_extension_bytes(extensions, 0x000d, byte_vector{0x00, 0x01, 0x04});
                const byte_vector body = make_tls12_client_hello_body(suites, extensions, byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "malformed signature_algorithms extension");
    expect_tls12_server_rejected(
            context,
            [&](tcp_socket& socket) {
                const byte_vector rsa_suite{0x00, 0x9c};
                byte_vector extensions;
                const byte_vector groups{0x00, 0x02, 0x00, 0x1d};
                append_extension_bytes(extensions, 0x000a, groups);
                const byte_vector body = make_tls12_client_hello_body(rsa_suite, extensions, byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "without an ECC cipher suite");
    ssl_context empty_context(ssl_method::tls_server);
    empty_context.set_max_version(tls_version::tls_1_2);
    expect_tls12_server_rejected(
            empty_context,
            [&](tcp_socket& socket) {
                const byte_vector body =
                        make_tls12_client_hello_body(suites, tls12_default_extensions(), byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "server certificate is not configured");
}

namespace {
    template <typename Script>
    void expect_tls12_server_flight_rejected(ssl_context& context, Script script, const char* expected) {
        const byte_vector suites{0xc0, 0x2f, 0xc0, 0x2b};
        const byte_vector hello =
                make_tls12_client_hello_body(suites, tls12_default_extensions(), byte_vector{0x01, 0x00});
        expect_tls12_server_rejected(
                context,
                [&](tcp_socket& socket) {
                    if (!send_tls12_client_hello_and_read_flight(socket, hello)) {
                        return;
                    }
                    script(socket);
                },
                expected);
    }
} // namespace

TEST(Tls12ServerMalformedTest, RejectsMalformedClientFlightMessages) {
    byte_vector cert;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ssl_context base(ssl_method::tls_server);
    ASSERT_TRUE(base.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    base.set_max_version(tls_version::tls_1_2);
    expect_tls12_server_flight_rejected(
            base, [](tcp_socket& socket) { send_tls12_handshake(socket, 11, const_byte_view()); },
            "unexpected client Certificate");
    expect_tls12_server_flight_rejected(
            base, [](tcp_socket& socket) { send_tls12_handshake(socket, 16, const_byte_view()); },
            "malformed ClientKeyExchange");
    expect_tls12_server_flight_rejected(
            base,
            [](tcp_socket& socket) {
                const byte_vector cke{0x20, 0x01, 0x02, 0x03, 0x04};
                send_tls12_handshake(socket, 16, cke.view());
            },
            "malformed ClientKeyExchange");
    expect_tls12_server_flight_rejected(
            base, [](tcp_socket& socket) { send_tls12_handshake(socket, 20, const_byte_view()); },
            "unexpected client handshake message");
    ssl_context request_context(ssl_method::tls_server);
    ASSERT_TRUE(request_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    request_context.set_max_version(tls_version::tls_1_2);
    request_context.require_client_certificate();
    expect_tls12_server_flight_rejected(
            request_context, [](tcp_socket& socket) { send_tls12_handshake(socket, 11, const_byte_view()); },
            "malformed client Certificate");
    expect_tls12_server_flight_rejected(
            request_context,
            [](tcp_socket& socket) {
                const byte_t body[3] = {0x00, 0x00, 0x00};
                send_tls12_handshake(socket, 11, const_byte_view(body, 3));
            },
            "client certificate is required");
    expect_tls12_server_flight_rejected(
            request_context,
            [](tcp_socket& socket) {
                const byte_t body[4] = {0x00, 0x00, 0x01, 0x00};
                send_tls12_handshake(socket, 11, const_byte_view(body, 4));
            },
            "malformed client certificate list");
    expect_tls12_server_flight_rejected(
            request_context,
            [](tcp_socket& socket) {
                const byte_t body[7] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x03, 0x30};
                send_tls12_handshake(socket, 11, const_byte_view(body, 7));
            },
            "malformed client certificate list");
    expect_tls12_server_flight_rejected(
            request_context,
            [](tcp_socket& socket) {
                const byte_t body[8] = {0x00, 0x00, 0x05, 0x00, 0x00, 0x02, 0x30, 0x00};
                send_tls12_handshake(socket, 11, const_byte_view(body, 8));
            },
            "failed to parse client certificate");
    expect_tls12_server_flight_rejected(
            request_context,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
            },
            "client certificate verification failed");
    expect_tls12_server_flight_rejected(
            request_context,
            [](tcp_socket& socket) {
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
            },
            "client certificate is required");
    ssl_context trusted(ssl_method::tls_server);
    ASSERT_TRUE(trusted.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ASSERT_TRUE(trusted.load_verify_locations(resource_path("test-server.crt"), path()));
    trusted.set_max_version(tls_version::tls_1_2);
    trusted.require_client_certificate();
    expect_tls12_server_flight_rejected(
            trusted,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
                send_tls12_handshake(socket, 20, const_byte_view());
            },
            "expected client CertificateVerify");
    expect_tls12_server_flight_rejected(
            trusted,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
                send_tls12_handshake(socket, 15, const_byte_view());
            },
            "malformed client CertificateVerify");
    expect_tls12_server_flight_rejected(
            trusted,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
                const byte_t cv[3] = {0x08, 0x04, 0x00};
                send_tls12_handshake(socket, 15, const_byte_view(cv, 3));
            },
            "malformed client CertificateVerify");
    expect_tls12_server_flight_rejected(
            trusted,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
                const byte_t cv[4] = {0xff, 0xff, 0x00, 0x00};
                send_tls12_handshake(socket, 15, const_byte_view(cv, 4));
            },
            "unsupported client CertificateVerify algorithm");
    expect_tls12_server_flight_rejected(
            trusted,
            [&](tcp_socket& socket) {
                const byte_vector body = make_tls12_certificate_body(cert);
                send_tls12_handshake(socket, 11, body.view());
                const byte_vector cke = make_tls12_client_key_exchange_body(byte_vector(32, 0x55));
                send_tls12_handshake(socket, 16, cke.view());
                const byte_t cv[8] = {0x08, 0x04, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00};
                send_tls12_handshake(socket, 15, const_byte_view(cv, 8));
            },
            "client CertificateVerify signature verification failed");
}

TEST(Tls13ServerRawClientHelloTest, RejectsMalformedPskAndAlpnExtensions) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector());
        expect_tls13_server_raw_rejected(context, extra, "malformed psk_key_exchange_modes");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x01, 0x01});
        append_extension_bytes(extra, 0x0029, byte_vector());
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key identities");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, byte_vector{0x00, 0x10});
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key identities");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, byte_vector{0x00, 0x02, 0x00});
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x03, 0x02, 0x00, 0x00});
        append_extension_bytes(extra, 0x0029, byte_vector());
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(7);
        writer.write_be16(1);
        writer.write_u8(0xaa);
        writer.write_be32(0);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key binders");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(7);
        writer.write_be16(1);
        writer.write_u8(0xaa);
        writer.write_be32(0);
        writer.write_be16(5);
        writer.write_u8(1);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key binders");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(7);
        writer.write_be16(1);
        writer.write_u8(0xaa);
        writer.write_be32(0);
        writer.write_be16(2);
        writer.write_u8(1);
        writer.write_u8(0x55);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    ssl_context alpn_context(ssl_method::tls_server);
    ASSERT_TRUE(alpn_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    alpn_context.set_alpn_protos({"h2"});
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x05, 0x02, 0x68});
        expect_tls13_server_raw_rejected(alpn_context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x03, 0x02, 0x68, 0x33});
        expect_tls13_server_raw_rejected(alpn_context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x0010, byte_vector{0x00});
        expect_tls13_server_raw_rejected(alpn_context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x02, 0x05, 0x00});
        expect_tls13_server_raw_rejected(alpn_context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x02, 0x00, 0x00});
        expect_tls13_server_raw_rejected(alpn_context, extra, nullptr);
    }
}

TEST(Tls13ServerRawClientHelloTest, RejectsAlpnWithoutOverlap) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_alpn_protos({"http/1.1"});
    byte_vector extra;
    append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x03, 0x02, 0x68, 0x32});
    expect_tls13_server_raw_rejected(context, extra, "no application protocol");
}

TEST(Tls13ServerRawClientHelloTest, CompletesHandshakeWithConfiguredSuiteAndExportErrors) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        tls13_client_test_state state;
        if (!send_client_hello13_and_derive(socket, state)) {
            return;
        }
        if (!read_server_flight13(socket, state)) {
            return;
        }
        const byte_vector finished = make_client_finished13(state);
        (void) send_client_handshake13(socket, state, 20, finished.view(), false);
        this_thread::sleep_for(milliseconds(100));
    });
    EXPECT_TRUE(result.accepted) << result.error.data();
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    {
        ssl_stream stream(client_context);
        EXPECT_THROW(static_cast<void>(stream.export_keying_material("label", const_byte_view(), 16)), ssl_exception);
    }
    const bool established = drive_tls13_post_handshake(
            client_context, cert, key, [](tcp_socket&, tls13_test_state&) {},
            [](ssl_stream& stream) {
                const string long_label(65536, 'a');
                EXPECT_THROW(static_cast<void>(stream.export_keying_material(long_label.view(), const_byte_view(), 16)),
                             value_exception);
                const string too_long_label(250, 'b');
                EXPECT_THROW(
                        static_cast<void>(stream.export_keying_material(too_long_label.view(), const_byte_view(), 16)),
                        value_exception);
                EXPECT_THROW(static_cast<void>(stream.export_keying_material("label", const_byte_view(), 8161)),
                             value_exception);
                EXPECT_TRUE(stream.export_keying_material("label", const_byte_view(), 0).empty());
                EXPECT_EQ(stream.export_keying_material("label", const_byte_view(), 32).size(), 32U);
            });
    EXPECT_TRUE(established);
}

TEST(Tls12ClientMalformedServerHelloTest, RejectsMalformedServerHello) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    auto noop = [](tcp_socket&, const offered_client_hello&) {};
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context, [](const offered_client_hello&) { return byte_vector(); }, noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed TLS 1.2 ServerHello"), string::npos) << result.error.data();
    }
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello&) {
                    byte_vector body;
                    byte_writer writer(body);
                    writer.write_be16(0x0303);
                    writer.write_bytes(byte_vector(31, 0x55));
                    return body;
                },
                noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed TLS 1.2 ServerHello"), string::npos) << result.error.data();
    }
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello&) {
                    byte_vector body;
                    byte_writer writer(body);
                    writer.write_be16(0x0303);
                    writer.write_bytes(byte_vector(32, 0x55));
                    writer.write_u8(0);
                    writer.write_be16(0xc02f);
                    return body;
                },
                noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed TLS 1.2 ServerHello"), string::npos) << result.error.data();
    }
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    return make_tls12_server_hello_body(hello.session_id, byte_vector(), 0xc02f, 1);
                },
                noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("non-null compression method"), string::npos) << result.error.data();
    }
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    return make_tls12_server_hello_body(hello.session_id, byte_vector(), 0xc02f, 0, 0x0301);
                },
                noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unsupported TLS legacy version"), string::npos) << result.error.data();
    }
    {
        const client_handshake_result result = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    return make_tls12_server_hello_body(hello.session_id, byte_vector(), 0x009c);
                },
                noop);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected a cipher suite we did not offer"), string::npos)
                << result.error.data();
    }
    {
        const client_handshake_result malformed_alpn = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    byte_vector extensions;
                    append_extension_bytes(extensions, 0x0010, byte_vector{0x00, 0x05, 0x02, 0x68});
                    return make_tls12_server_hello_body(hello.session_id, extensions);
                },
                noop);
        EXPECT_FALSE(malformed_alpn.established);
        EXPECT_NE(malformed_alpn.error.find("malformed ALPN extension"), string::npos) << malformed_alpn.error.data();
        ssl_context alpn_context(ssl_method::tls_client);
        alpn_context.set_verify_mode(ssl_verify::none);
        alpn_context.set_max_version(tls_version::tls_1_2);
        alpn_context.set_alpn_protos({"h2"});
        const client_handshake_result unoffered_alpn = drive_tls12_client_with_server_hello(
                alpn_context,
                [](const offered_client_hello& hello) {
                    byte_vector extensions;
                    append_extension_bytes(extensions, 0x0010, byte_vector{0x00, 0x03, 0x02, 0x68, 0x33});
                    return make_tls12_server_hello_body(hello.session_id, extensions);
                },
                noop);
        EXPECT_FALSE(unoffered_alpn.established);
        EXPECT_NE(unoffered_alpn.error.find("server selected an ALPN protocol we did not offer"), string::npos)
                << unoffered_alpn.error.data();
    }
    {
        const client_handshake_result encrypt_then_mac = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    byte_vector extensions;
                    append_extension_bytes(extensions, 0x0016, byte_vector());
                    return make_tls12_server_hello_body(hello.session_id, extensions);
                },
                noop);
        EXPECT_FALSE(encrypt_then_mac.established);
        EXPECT_NE(encrypt_then_mac.error.find("unrequested encrypt_then_mac extension"), string::npos)
                << encrypt_then_mac.error.data();
    }
    {
        const client_handshake_result point_formats = drive_tls12_client_with_server_hello(
                context,
                [](const offered_client_hello& hello) {
                    byte_vector extensions;
                    append_extension_bytes(extensions, 0x000b, byte_vector{0x01, 0x01});
                    return make_tls12_server_hello_body(hello.session_id, extensions);
                },
                noop);
        EXPECT_FALSE(point_formats.established);
        EXPECT_NE(point_formats.error.find("does not include uncompressed"), string::npos)
                << point_formats.error.data();
    }
}

TEST(Tls12ClientMalformedServerFlightTest, RejectsMalformedCertificateRequestAndMessages) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    auto expect = [&](auto script, const char* expected) {
        const client_handshake_result result = drive_tls12_client_after_server_hello(context, script);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect([](tcp_socket& socket, const offered_client_hello&) { send_plain_handshake(socket, 13, const_byte_view()); },
           "malformed TLS 1.2 CertificateRequest");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                const byte_t body[4] = {0x01, 0x01, 0x00, 0x00};
                send_plain_handshake(socket, 13, const_byte_view(body, 4));
            },
            "malformed TLS 1.2 CertificateRequest");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                const byte_t body[7] = {0x01, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00};
                send_plain_handshake(socket, 13, const_byte_view(body, 7));
            },
            "malformed TLS 1.2 CertificateRequest");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                const byte_t body[9] = {0x01, 0x01, 0x00, 0x03, 0x04, 0x03, 0x00, 0x00, 0x00};
                send_plain_handshake(socket, 13, const_byte_view(body, 9));
            },
            "malformed signature_algorithms in CertificateRequest");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                const byte_t body[6] = {0x01, 0x01, 0x00, 0x00, 0x00, 0x00};
                send_plain_handshake(socket, 13, const_byte_view(body, 6));
                send_plain_handshake(socket, 14, const_byte_view());
            },
            "incomplete TLS 1.2 server flight");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                send_plain_handshake(socket, 20, const_byte_view());
                send_plain_handshake(socket, 14, const_byte_view());
            },
            "incomplete TLS 1.2 server flight");
    expect([](tcp_socket& socket, const offered_client_hello&) { send_plain_handshake(socket, 8, const_byte_view()); },
           "unexpected TLS 1.2 handshake message");
    expect([](tcp_socket& socket, const offered_client_hello&) { send_plain_handshake(socket, 11, const_byte_view()); },
           "malformed TLS 1.2 Certificate");
    expect(
            [](tcp_socket& socket, const offered_client_hello&) {
                const byte_t body[4] = {0x00, 0x00, 0x01, 0x00};
                send_plain_handshake(socket, 11, const_byte_view(body, 4));
            },
            "malformed TLS 1.2 certificate list");
}

TEST(Tls12ClientMalformedServerFlightTest, RejectsMalformedServerKeyExchange) {
    byte_vector cert;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    const byte_vector cert_body = make_tls12_certificate_body(cert);
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    auto send_sequence = [&](tcp_socket& socket, const byte_vector& ske_body) {
        send_plain_handshake(socket, 11, cert_body.view());
        send_plain_handshake(socket, 12, ske_body.view());
        send_plain_handshake(socket, 14, const_byte_view());
    };
    auto expect = [&](const byte_vector& ske_body, const char* expected) {
        const client_handshake_result result = drive_tls12_client_after_server_hello(
                context, [&](tcp_socket& socket, const offered_client_hello&) { send_sequence(socket, ske_body); });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect(byte_vector(), "malformed ServerKeyExchange");
    expect(byte_vector{0x03}, "malformed ServerKeyExchange");
    expect(byte_vector{0x03, 0x00, 0x1d}, "malformed ServerKeyExchange");
    expect(byte_vector{0x03, 0x00, 0x1d, 32}, "malformed ServerKeyExchange");
    byte_vector params;
    byte_writer params_writer(params);
    params_writer.write_u8(3);
    params_writer.write_be16(0x001d);
    params_writer.write_u8(32);
    params_writer.write_bytes(byte_vector(32, 0x55));
    expect(params, "malformed ServerKeyExchange");
    byte_vector wrong_curve = params;
    wrong_curve[0] = 1;
    expect(wrong_curve, "malformed ServerKeyExchange");
    byte_vector wrong_group = params;
    byte_writer wrong_group_writer(wrong_group);
    wrong_group_writer.write_be16(0x0804);
    wrong_group_writer.write_be16(0);
    wrong_group[1] = 0x00;
    wrong_group[2] = 0x17;
    expect(wrong_group, "unsupported ECDHE group");
    byte_vector unsupported_scheme = params;
    byte_writer scheme_writer(unsupported_scheme);
    scheme_writer.write_be16(0xffff);
    scheme_writer.write_be16(0);
    expect(unsupported_scheme, "unsupported ServerKeyExchange signature algorithm");
    byte_vector bad_signature = params;
    byte_writer signature_writer(bad_signature);
    signature_writer.write_be16(0x0804);
    signature_writer.write_be16(4);
    signature_writer.write_bytes(byte_vector(4, 0x00));
    expect(bad_signature, "ServerKeyExchange signature verification failed");
}

namespace {
    void send_raw_record_header(tcp_socket& socket, const byte_t type, const uint16_t version, const uint16_t length) {
        byte_vector header;
        byte_writer writer(header);
        writer.write_u8(type);
        writer.write_be16(version);
        writer.write_be16(length);
        socket.send_all({reinterpret_cast<const char*>(header.data()), header.size()});
    }
} // namespace

TEST(TlsClientRecordErrorTest, RejectsMalformedRecordsDuringHandshake) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                byte_vector payload(4, 0x00);
                send_tls_record(socket, 22, const_byte_view(payload.data(), payload.size()));
            },
            "unexpected plaintext record in TLS 1.3");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                byte_vector payload(4, 0x00);
                send_tls_record(socket, 23, const_byte_view(payload.data(), payload.size()), 0x0200);
            },
            "unsupported TLS record version");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                byte_vector payload(4, 0x00);
                send_tls_record(socket, 23, const_byte_view(payload.data(), payload.size()), 0x0304);
            },
            "record authentication failed");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                send_tls_record(socket, 99, const_byte_view());
            },
            "unexpected record type");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                send_raw_record_header(socket, 23, 0x0303, 18433);
            },
            "record too large");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                byte_vector payload(18432, 0xAA);
                send_tls_record(socket, 23, const_byte_view(payload.data(), payload.size()));
            },
            "record authentication failed");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector sealed = state.server_handshake_write.seal(tls_content_type::handshake, const_byte_view());
                if (!sealed.empty()) {
                    sealed.back() = static_cast<byte_t>(sealed.back() ^ 0x01U);
                    send_tls_record(socket, 23, sealed.view());
                }
            },
            "record authentication failed");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                const byte_vector sealed =
                        state.server_handshake_write.seal(tls_content_type::change_cipher_spec, const_byte_view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 23, sealed.view());
                }
            },
            "invalid inner content type in TLS 1.3 record");
    const client_handshake_result ccs_before = run_client_against_server(context, "localhost", [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        const byte_t ccs[1] = {1};
        send_tls_record(socket, 20, const_byte_view(ccs, 1));
        socket.set_receive_timeout(milliseconds(800));
        byte_t type = 0;
        byte_vector payload;
        (void) try_recv_tls_record(socket, type, payload);
    });
    EXPECT_FALSE(ccs_before.established);
    EXPECT_NE(ccs_before.error.find("unexpected ChangeCipherSpec before handshake"), string::npos)
            << ccs_before.error.data();
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                for (int index = 0; index < 33; ++index) {
                    const byte_t ccs[1] = {1};
                    send_tls_record(socket, 20, const_byte_view(ccs, 1));
                }
            },
            "too many ChangeCipherSpec records");
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state&, const byte_vector&, const private_key&) {
                for (int index = 0; index < 32; ++index) {
                    const byte_t ccs[1] = {1};
                    send_tls_record(socket, 20, const_byte_view(ccs, 1));
                }
            },
            "connection closed");
    {
        ssl_context tls12_context(ssl_method::tls_client);
        tls12_context.set_verify_mode(ssl_verify::none);
        tls12_context.set_max_version(tls_version::tls_1_2);
        const client_handshake_result alert = drive_tls12_client_after_server_hello(
                tls12_context, [](tcp_socket& socket, const offered_client_hello&) {
                    const byte_t alert_body[2] = {2, 40};
                    send_tls_record(socket, 21, const_byte_view(alert_body, 2));
                });
        EXPECT_FALSE(alert.established);
        EXPECT_NE(alert.error.find("peer sent alert"), string::npos) << alert.error.data();
        const client_handshake_result empty_record = drive_tls12_client_after_server_hello(
                tls12_context, [](tcp_socket& socket, const offered_client_hello&) {
                    send_tls_record(socket, 22, const_byte_view());
                });
        EXPECT_FALSE(empty_record.established);
        EXPECT_NE(empty_record.error.find("empty handshake record"), string::npos) << empty_record.error.data();
    }
}

TEST(Tls13ServerRawClientHelloTest, RejectsMalformedPskOffersWithSessionReuseEnabled) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.enable_session_reuse(true);
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, byte_vector());
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key identities");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x00, 0x00});
        append_extension_bytes(extra, 0x0029, byte_vector());
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, byte_vector{0x00, 0x08});
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key identities");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(7);
        writer.write_be16(1);
        writer.write_u8(0xaa);
        writer.write_be32(0);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key binders");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(7);
        writer.write_be16(1);
        writer.write_u8(0xaa);
        writer.write_be32(0);
        writer.write_be16(5);
        writer.write_u8(1);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, "malformed pre_shared_key binders");
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(2);
        writer.write_be16(0);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(6);
        writer.write_be16(0);
        writer.write_be32(0);
        writer.write_be16(2);
        writer.write_u8(1);
        writer.write_u8(0x55);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(6);
        writer.write_be16(0);
        writer.write_be32(0);
        writer.write_be16(0);
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(16);
        writer.write_be16(10);
        writer.write_bytes(byte_vector(10, 0xaa));
        writer.write_be32(0);
        writer.write_be16(33);
        writer.write_u8(32);
        writer.write_bytes(byte_vector(32, 0x55));
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
    {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        byte_vector psk_data;
        byte_writer writer(psk_data);
        writer.write_be16(35);
        writer.write_be16(29);
        writer.write_bytes(byte_vector(29, 0xaa));
        writer.write_be32(0);
        writer.write_be16(33);
        writer.write_u8(32);
        writer.write_bytes(byte_vector(32, 0x55));
        append_extension_bytes(extra, 0x0029, psk_data);
        expect_tls13_server_raw_rejected(context, extra, nullptr);
    }
}

TEST(Tls13ClientPostHandshakeTest, RejectsPostHandshakeAlertsAndEmptyHandshakeRecord) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) {
                    const byte_vector sealed =
                            state.server_application_write.seal(tls_content_type::handshake, const_byte_view());
                    send_tls_record(socket, 23, sealed.view());
                },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("empty post-handshake record"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) { (void) send_server_alert13(socket, state, 2, 40); },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("TLS peer sent an alert"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) { (void) send_server_alert13(socket, state, 1, 40); },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("TLS peer sent an alert"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) {
                    const byte_t alert[1] = {1};
                    const byte_vector sealed = state.server_application_write.seal(
                            tls_content_type::alert, const_byte_view(alert, sizeof(alert)));
                    send_tls_record(socket, 23, sealed.view());
                },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("TLS peer sent an alert"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) { (void) send_server_alert13(socket, state, 1, 0); },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state& state) {
                    const byte_vector data = {0x62, 0x61, 0x64};
                    const byte_vector sealed =
                            state.server_application_write.seal(tls_content_type::application_data, data.view());
                    byte_vector tampered = sealed;
                    if (!tampered.empty()) {
                        tampered.back() ^= 0x01;
                    }
                    send_tls_record(socket, 23, tampered.view());
                },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("record authentication failed"), string::npos)
                            << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
    {
        const bool established = drive_tls13_post_handshake(
                context, cert, key,
                [](tcp_socket& socket, tls13_test_state&) {
                    const byte_vector header = {0x16, 0x03, 0x03, 0xFF, 0xFF};
                    socket.send_all({reinterpret_cast<const char*>(header.data()), header.size()});
                },
                [](ssl_stream& stream) {
                    this_thread::sleep_for(milliseconds(100));
                    char buffer[4] = {};
                    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                    EXPECT_NE(stream.last_error().find("record too large"), string::npos) << stream.last_error().data();
                });
        EXPECT_TRUE(established);
    }
}

TEST(TlsClientEncryptedFlightTest, AcceptsEmptyEncryptedExtensionsBody) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = drive_tls13_client_with_flight(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_server_handshake13(socket, state, 8, const_byte_view());
            });
    EXPECT_FALSE(result.established);
    EXPECT_EQ(result.error.find("malformed EncryptedExtensions"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, IgnoresUnknownSniNameTypes) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    byte_vector extra;
    append_extension_bytes(extra, 0x0000, byte_vector{0x00, 0x05, 0x01, 0x00, 0x02, 0x78, 0x79});
    expect_tls13_server_raw_rejected(context, extra, nullptr);
}

TEST(Tls13ServerRawClientHelloTest, RejectsHandshakeWhenServerCertificateIsMissing) {
    ssl_context context(ssl_method::tls_server);
    const byte_vector extra;
    expect_tls13_server_raw_rejected(context, extra, nullptr);
}

TEST(Tls13ServerRawClientHelloTest, AcceptsZeroPaddingExtension) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    byte_vector extra;
    const byte_vector padding = {0x00, 0x00, 0x00};
    append_extension_bytes(extra, 0x0021, padding);
    expect_tls13_server_raw_rejected(context, extra, nullptr);
}

TEST(TlsClientHandshakeMalformedTest, IgnoresHelloRequestBeforeServerHello) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = run_client_against_server(context, "localhost", [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        const byte_vector message = build_handshake_message(20, const_byte_view());
        send_tls_record(socket, 22, message.view());
    });
    EXPECT_FALSE(result.established);
}

TEST(Tls13ClientPostHandshakeTest, ReadsBufferedApplicationDataInChunks) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) {
                const byte_vector data = {0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A};
                const byte_vector sealed =
                        state.server_application_write.seal(tls_content_type::application_data, data.view());
                send_tls_record(socket, 23, sealed.view());
            },
            [](ssl_stream& stream) {
                char buffer[8] = {};
                EXPECT_EQ(stream.read(buffer, 4), 4);
                EXPECT_EQ(string_view(buffer, 4), "abcd");
                EXPECT_EQ(stream.pending(), 6);
                EXPECT_EQ(stream.read(buffer, 6), 6);
                EXPECT_EQ(string_view(buffer, 6), "efghij");
            });
    EXPECT_TRUE(established);
}

TEST(TlsClientHandshakeMalformedTest, RejectsNonServerHelloFirstMessage) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = run_client_against_server(context, "localhost", [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        const byte_vector message = build_handshake_message(11, const_byte_view());
        send_tls_record(socket, 22, message.view());
    });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("expected ServerHello"), string::npos) << result.error.data();
}

namespace {
    bool send_oversized_handshake_records(tcp_socket& socket, tls_record_layer& write_layer,
                                          const int record_count = 258) {
        byte_vector chunk(16384, 0xAA);
        chunk[0] = 8;
        chunk[1] = 0xFF;
        chunk[2] = 0xFF;
        chunk[3] = 0xFF;
        for (int index = 0; index < record_count; ++index) {
            const byte_vector sealed =
                    write_layer.seal(tls_content_type::handshake, const_byte_view(chunk.data(), chunk.size()));
            if (sealed.empty()) {
                return false;
            }
            send_tls_record(socket, 23, sealed.view());
        }
        return true;
    }

    bool send_tls12_client_finished(tcp_socket& socket, const byte_t finished_type, const bool corrupt_finished,
                                    const size_t sent_public_length = 32,
                                    const bool append_trailing_public_byte = false) {
        if (sent_public_length > 32) {
            return false;
        }
        x25519_private_key client_private = x25519::generate_private();
        x25519_public_key client_public = x25519::public_from_private(client_private);
        while (append_trailing_public_byte && sent_public_length < 32 && client_public[sent_public_length] == 0) {
            client_private = x25519::generate_private();
            client_public = x25519::public_from_private(client_private);
        }
        const byte_vector client_random(32, 0x42);
        const byte_vector suites{0xc0, 0x2f, 0xc0, 0x2b};
        const byte_vector hello_body =
                make_tls12_client_hello_body(suites, tls12_default_extensions(), byte_vector{0x01, 0x00});
        const byte_vector client_hello = build_handshake_message(1, hello_body.view());
        send_tls_record(socket, 22, client_hello.view(), 0x0301);

        byte_vector transcript = client_hello;
        byte_vector server_random;
        tls_cipher_suite selected_suite = tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256;
        x25519_public_key server_public{};
        bool have_server_public = false;
        bool server_hello_done = false;
        while (!server_hello_done) {
            byte_t record_type = 0;
            byte_vector payload;
            if (!recv_tls_record(socket, record_type, payload) || record_type != 22) {
                return false;
            }
            size_t offset = 0;
            while (offset + 4 <= payload.size()) {
                const byte_t message_type = payload[offset];
                const size_t message_length = (static_cast<size_t>(payload[offset + 1]) << 16) |
                                              (static_cast<size_t>(payload[offset + 2]) << 8) | payload[offset + 3];
                if (offset + 4 + message_length > payload.size()) {
                    return false;
                }
                const const_byte_view body(payload.data() + offset + 4, message_length);
                transcript.insert(transcript.end(), payload.begin() + static_cast<ptrdiff_t>(offset),
                                  payload.begin() + static_cast<ptrdiff_t>(offset + 4 + message_length));
                if (message_type == 2) {
                    byte_reader hello(body);
                    const optional<uint16_t> legacy = hello.read_be16();
                    const optional<const_byte_view> random = hello.read_bytes(32);
                    const optional<uint8_t> session_length = hello.read_u8();
                    const optional<const_byte_view> session =
                            session_length ? hello.read_bytes(*session_length) : optional<const_byte_view>();
                    const optional<uint16_t> cipher = hello.read_be16();
                    const optional<uint8_t> compression = hello.read_u8();
                    const optional<uint16_t> extensions_length = hello.read_be16();
                    const optional<const_byte_view> extensions =
                            extensions_length ? hello.read_bytes(*extensions_length) : optional<const_byte_view>();
                    if (!legacy || !random || !session_length || !session || !cipher || !compression ||
                        !extensions_length || !extensions) {
                        return false;
                    }
                    server_random.assign(random->begin(), random->end());
                    selected_suite = static_cast<tls_cipher_suite>(*cipher);
                } else if (message_type == 12) {
                    byte_reader key_exchange(body);
                    const optional<uint8_t> curve_type = key_exchange.read_u8();
                    const optional<uint16_t> named_curve = key_exchange.read_be16();
                    const optional<uint8_t> public_length = key_exchange.read_u8();
                    const optional<const_byte_view> public_value =
                            public_length ? key_exchange.read_bytes(*public_length) : optional<const_byte_view>();
                    if (!curve_type || !named_curve || !public_length || !public_value || *curve_type != 3 ||
                        *named_curve != 0x001d || public_value->size() != 32) {
                        return false;
                    }
                    for (size_t index = 0; index < 32; ++index) {
                        server_public[index] = (*public_value)[index];
                    }
                    have_server_public = true;
                } else if (message_type == 14) {
                    server_hello_done = true;
                }
                offset += 4 + message_length;
                if (server_hello_done) {
                    break;
                }
            }
        }
        if (!have_server_public || server_random.size() != 32) {
            return false;
        }

        const x25519_public_key shared_array = x25519::exchange(client_private, server_public);
        const byte_vector pre_master(shared_array.begin(), shared_array.end());
        const tls_hash hash = hash_for_suite(selected_suite);
        const tls_cipher_traits traits = cipher_traits(selected_suite);
        byte_vector master_seed(client_random);
        master_seed.insert(master_seed.end(), server_random.begin(), server_random.end());
        const byte_vector master = tls12_prf(hash, pre_master.view(), "master secret", master_seed.view(), 48);
        byte_vector client_key_exchange_body;
        if (append_trailing_public_byte) {
            client_key_exchange_body.push_back(static_cast<byte_t>(sent_public_length));
            client_key_exchange_body.insert(client_key_exchange_body.end(), client_public.begin(),
                                            client_public.begin() + static_cast<ptrdiff_t>(sent_public_length));
            if (sent_public_length < 32) {
                client_key_exchange_body.push_back(client_public[sent_public_length]);
            }
        } else {
            client_key_exchange_body = make_tls12_client_key_exchange_body(byte_vector(
                    client_public.begin(), client_public.begin() + static_cast<ptrdiff_t>(sent_public_length)));
        }
        const byte_vector client_key_exchange = build_handshake_message(16, client_key_exchange_body.view());
        send_tls_record(socket, 22, client_key_exchange.view());
        transcript.insert(transcript.end(), client_key_exchange.begin(), client_key_exchange.end());
        if (sent_public_length != 32 && !append_trailing_public_byte) {
            return true;
        }

        byte_vector expansion_seed(server_random);
        expansion_seed.insert(expansion_seed.end(), client_random.begin(), client_random.end());
        const size_t tls12_iv_length = 4;
        const byte_vector key_block = tls12_prf(hash, master.view(), "key expansion", expansion_seed.view(),
                                                traits.key_length * 2 + tls12_iv_length * 2);
        tls_traffic_keys client_keys{selected_suite, byte_vector(), byte_vector()};
        client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
        const size_t client_iv_offset = traits.key_length * 2;
        client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(client_iv_offset),
                              key_block.begin() + static_cast<ptrdiff_t>(client_iv_offset + tls12_iv_length));
        const byte_t change_cipher_spec = 1;
        send_tls_record(socket, 20, const_byte_view(&change_cipher_spec, 1));
        tls_record_layer write_layer;
        write_layer.init(tls_version::tls_1_2, client_keys, false);
        byte_vector finished_body(12, 0x00);
        if (!corrupt_finished) {
            const byte_vector transcript_digest = tls_hash_digest(hash, transcript.view());
            finished_body = tls12_prf(hash, master.view(), "client finished", transcript_digest.view(), 12);
        }
        const byte_vector finished_message = build_handshake_message(finished_type, finished_body.view());
        const byte_vector sealed = write_layer.seal(tls_content_type::handshake, finished_message.view());
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 22, sealed.view());
        return true;
    }
} // namespace

TEST(TlsClientEncryptedFlightTest, RejectsOversizedHandshakeMessage) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                (void) send_oversized_handshake_records(socket, state.server_handshake_write);
            },
            "handshake buffer limit exceeded");
}

TEST(Tls13ClientPostHandshakeTest, RejectsOversizedPostHandshakeHandshakeBuffer) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) {
                (void) send_oversized_handshake_records(socket, state.server_application_write);
            },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(200));
                char buffer[4] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                EXPECT_NE(stream.last_error().find("handshake buffer limit exceeded"), string::npos)
                        << stream.last_error().data();
            });
    EXPECT_TRUE(established);
}

TEST(Tls12ClientMalformedServerFlightTest, RejectsUntrustedServerCertificate) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_max_version(tls_version::tls_1_2);
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_max_version(tls_version::tls_1_2);
    const client_handshake_result result =
            run_client_against_server(client_context, "localhost", [&](tcp_socket& socket) {
                try {
                    ssl_socket server_socket(move(socket));
                    server_socket.init_server_ssl(server_context);
                } catch (...) {
                }
            });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("server certificate verification failed"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, RejectsChangedSessionIdAfterHelloRetryRequest) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        const auto make_hello = [](const byte_t session_first) {
            byte_vector body;
            byte_writer writer(body);
            writer.write_be16(0x0303);
            writer.write_bytes(byte_vector(32, 0x42));
            const byte_vector session_id{session_first, 0x61, 0x62, 0x63};
            writer.write_u8(4);
            writer.write_bytes(session_id);
            writer.write_be16(2);
            writer.write_be16(0x1301);
            writer.write_u8(1);
            writer.write_u8(0);
            byte_vector extensions;
            const byte_t versions[3] = {0x02, 0x03, 0x04};
            append_extension(extensions, 0x002b, versions, sizeof(versions));
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1d};
            append_extension(extensions, 0x000a, groups, sizeof(groups));
            writer.write_be16(static_cast<uint16_t>(extensions.size()));
            writer.write_bytes(extensions);
            return build_handshake_message(1, body.view());
        };
        const byte_vector first = make_hello(0x60);
        send_tls_record(socket, 22, first.view(), 0x0301);
        byte_t record_type = 0;
        byte_vector payload;
        if (!try_recv_tls_record(socket, record_type, payload)) {
            return;
        }
        const byte_vector second = make_hello(0x61);
        send_tls_record(socket, 22, second.view(), 0x0301);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("legacy_session_id changed after HelloRetryRequest"), string::npos)
            << result.error.data();
}

TEST(TlsHandshakeMalformedTest, RejectsTruncatedClientRecord) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    for (const tls_version version: {tls_version::tls_1_2, tls_version::tls_1_3}) {
        SCOPED_TRACE(version == tls_version::tls_1_2 ? "tls12" : "tls13");
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        if (version == tls_version::tls_1_2) {
            context.set_max_version(tls_version::tls_1_2);
        }
        const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
            const byte_vector record{22, 0x03, 0x01, 0x00, 0x10};
            socket.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
            this_thread::sleep_for(milliseconds(20));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
    }
}

TEST(Tls12ServerMalformedTest, RejectsWrongClientFinishedType) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        (void) send_tls12_client_finished(socket, 8, false);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("expected client Finished"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, RejectsInvalidClientFinishedValue) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        (void) send_tls12_client_finished(socket, 20, true);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("client Finished verification failed"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, ContinuesWithSignatureAlgorithmsCertOnly) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector extensions;
        append_extension_bytes(extensions, 0x000a, byte_vector{0x00, 0x02, 0x00, 0x1d});
        append_extension_bytes(extensions, 0x0032, byte_vector{0x00, 0x02, 0x04, 0x01});
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, extensions, byte_vector{0x01, 0x00});
        (void) send_tls12_client_hello_and_read_flight(socket, body);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, ContinuesWithoutSignatureAlgorithmsExtensions) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector extensions;
        append_extension_bytes(extensions, 0x000a, byte_vector{0x00, 0x02, 0x00, 0x1d});
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, extensions, byte_vector{0x01, 0x00});
        (void) send_tls12_client_hello_and_read_flight(socket, body);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, SelectsLaterSignatureSchemeFromOfferedList) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        client_hello_builder builder;
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = byte_vector{0x00, 0x02, 0x08, 0x05};
        builder.include_signature_algorithms_cert = true;
        builder.signature_algorithms_cert_data = byte_vector{0x00, 0x02, 0x04, 0x01};
        const byte_vector hello = builder.build();
        send_tls_record(socket, 22, hello.view(), 0x0301);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_FALSE(result.error.empty()) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, RejectsTruncatedKeyShareGroup) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        const x25519_private_key private_key_value = x25519::generate_private();
        const x25519_public_key public_key_value = x25519::public_from_private(private_key_value);
        byte_vector extra;
        append_extension_bytes(extra, 0x0033, byte_vector{0x00, 0x01, 0x00});
        const byte_vector hello = build_tls13_client_hello_message(public_key_value, extra, false);
        send_tls_record(socket, 22, hello.view(), 0x0301);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("unsupported key share group"), string::npos) << result.error.data();
}

TEST(TlsClientHandshakeMalformedTest, FiltersDuplicateAndTls13ConfiguredSuites) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    context.set_cipher_list("TLS_AES_128_GCM_SHA256:TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256:"
                            "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256");
    const client_handshake_result result = run_client_against_server(context, "localhost", [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        const byte_vector expected_suites{0xc0, 0x2f};
        EXPECT_EQ(hello.suites, expected_suites);
        const byte_t alert[2] = {2, 40};
        send_tls_record(socket, 21, const_byte_view(alert, 2));
    });
    EXPECT_FALSE(result.established);
}

TEST(Tls13ServerRawClientHelloTest, CompletesHandshakeWhenSessionReuseDisabled) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.enable_session_reuse(false);
    const server_run_result result = run_server_against_client(
            context, [](tcp_socket& socket) { (void) complete_tls13_server_handshake(socket); });
    EXPECT_TRUE(result.accepted) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, IgnoresAlpnWhenServerHasNoProtocols) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    byte_vector extra;
    append_extension_bytes(extra, 0x0010, byte_vector{0x00, 0x04, 0x02, 0x68, 0x32});
    const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
        send_tls13_client_hello_raw(socket, extra);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_FALSE(result.error.empty()) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, RequestsClientCertificateWhenVerifyPeerEnabled) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_verify_mode(ssl_verify::peer);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        send_tls13_client_hello_raw(socket, byte_vector());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_FALSE(result.error.empty()) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, SendsConfiguredEcClientCertificate) {
    if (neforce::test::running_on_valgrind()) {
        GTEST_SKIP() << "timing-sensitive EC client certificate flight is skipped under Valgrind";
    }
    const path client_cert_path = resource_path("crypto/ecc-dtls/client-ec.crt");
    const path client_key_path = resource_path("crypto/ecc-dtls/client-ec.key");
    if (!client_cert_path.exists() || !client_key_path.exists()) {
        GTEST_SKIP() << "EC client certificate fixtures are missing";
    }
    byte_vector server_certificate;
    private_key server_key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), server_certificate));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), server_key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(client_cert_path, client_key_path));
    const client_handshake_result result = drive_tls13_client_with_flight(
            context, server_certificate, server_key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key& key) {
                const byte_vector extensions = make_extension_bytes(0x000d, encode_signature_algorithms({0x0403}));
                if (!send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view())) {
                    return;
                }
                if (!send_valid_server_flight13(socket, state, cert_der, key)) {
                    return;
                }
                drain_client_records(socket, 3);
            });
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(TlsClientHandshakeMalformedTest, RejectsInvalidPskSelectedIdentityAfterResumptionOffer) {
    const byte_vector secret(32, 0x11);
    const byte_vector ticket(4, 0x22);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(3600));
    ASSERT_TRUE(created.has_value());
    const shared_ptr<tls_session> session = make_shared<tls_session>(*created);
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.enable_session_reuse(true);
    const client_handshake_result result = run_client_against_server(
            context, "localhost",
            [](tcp_socket& socket) {
                offered_client_hello hello;
                if (!receive_client_hello(socket, hello)) {
                    return;
                }
                x25519_public_key client_public{};
                if (!extract_client_x25519_share(hello.extensions, client_public)) {
                    return;
                }
                const x25519_private_key server_private = x25519::generate_private();
                const x25519_public_key server_public = x25519::public_from_private(server_private);
                const byte_vector public_key(server_public.begin(), server_public.end());
                byte_vector extensions = valid_tls13_server_extensions(public_key);
                append_extension_bytes(extensions, 0x0029, byte_vector{0x01, 0x00});
                const byte_vector body =
                        make_server_hello_body(0x0303, byte_vector(32, 0x77), hello.session_id, 0x1301, 0, extensions);
                const byte_vector message = build_handshake_message(2, body.view());
                send_tls_record(socket, 22, message.view());
                socket.set_receive_timeout(milliseconds(800));
                byte_t type = 0;
                byte_vector payload;
                (void) try_recv_tls_record(socket, type, payload);
            },
            session);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("invalid pre_shared_key selection"), string::npos) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, AcceptsEmptyServerNameExtensionWithConfiguredSni) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = drive_tls13_client_with_flight(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der,
               const private_key& server_key) {
                const byte_vector extensions = make_extension_bytes(0x0000, byte_vector());
                if (!send_server_handshake13(socket, state, 8, make_ee_body(extensions).view())) {
                    return;
                }
                if (!send_server_handshake13(socket, state, 11,
                                             make_certificate13_body(cert_der, byte_vector()).view())) {
                    return;
                }
                const byte_vector verify = make_server_certificate_verify_body(state, server_key);
                if (verify.empty() || !send_server_handshake13(socket, state, 15, verify.view())) {
                    return;
                }
                send_server_finished13(socket, state);
                derive_test_application_secrets(state);
                state.server_application_write.init(
                        tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()),
                        false);
                state.client_application_read.init(
                        tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_application_secret.view()),
                        false);
                drain_client_records(socket, 3);
            },
            "example.com");
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(Tls12ServerMalformedTest, IgnoresAlpnWhenServerHasNoProtocols) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector extensions = tls12_default_extensions();
        append_extension_bytes(extensions, 0x0010, byte_vector{0x00, 0x04, 0x02, 0x68, 0x32});
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, extensions, byte_vector{0x01, 0x00});
        (void) send_tls12_client_hello_and_read_flight(socket, body);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, AcceptsOcspStapledCertificateEntryExtension) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    string response_bytes;
    if (!read_text_file_local(resource_path("crypto/ocsp_good_sha256.der"), response_bytes)) {
        GTEST_SKIP() << "OCSP response fixture is missing";
    }
    const const_byte_view response(reinterpret_cast<const byte_t*>(response_bytes.data()), response_bytes.size());
    const byte_vector status_body = make_certificate_status_body(response);
    byte_vector entry_extensions;
    append_extension_bytes(entry_extensions, 0x0005, status_body);
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.enable_ocsp_stapling(true);
    const client_handshake_result result =
            drive_tls13_client_with_flight(context, cert, key,
                                           [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der,
                                               const private_key& server_key) {
                                               send_server_handshake_flight_with_certificate_extensions(
                                                       socket, state, cert_der, server_key, entry_extensions);
                                               drain_client_records(socket, 3);
                                           });
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, AcceptsCertificateRequestOidFilters) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = drive_tls13_client_with_flight(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der,
               const private_key& server_key) {
                byte_vector request_extensions;
                append_extension_bytes(request_extensions, 0x0030, byte_vector{0x00, 0x04, 0x01, 0x2b, 0x00, 0x00});
                append_extension_bytes(request_extensions, 0x000d, encode_signature_algorithms({0x0403, 0x0807}));
                if (!send_server_handshake13(socket, state, 13,
                                             make_certificate_request_body(request_extensions).view())) {
                    return;
                }
                if (!send_valid_server_flight13(socket, state, cert_der, server_key)) {
                    return;
                }
                drain_client_records(socket, 3);
            });
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, AcceptsCertificateRequestCompressCertificate) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const client_handshake_result result = drive_tls13_client_with_flight(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der,
               const private_key& server_key) {
                byte_vector request_extensions;
                append_extension_bytes(request_extensions, 0x001b, byte_vector{0x04, 0x00, 0x01, 0x00, 0x03});
                append_extension_bytes(request_extensions, 0x000d, encode_signature_algorithms({0x0403, 0x0807}));
                if (!send_server_handshake13(socket, state, 13,
                                             make_certificate_request_body(request_extensions).view())) {
                    return;
                }
                if (!send_valid_server_flight13(socket, state, cert_der, server_key)) {
                    return;
                }
                drain_client_records(socket, 3);
            });
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(TlsClientEncryptedFlightTest, RejectsMalformedCertificateRequestCompressCertificate) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector request_extensions;
                append_extension_bytes(request_extensions, 0x001b, byte_vector{0x03, 0x00, 0x01, 0x00});
                append_extension_bytes(request_extensions, 0x000d, encode_signature_algorithms({0x0403, 0x0807}));
                (void) send_server_handshake13(socket, state, 13,
                                               make_certificate_request_body(request_extensions).view());
            },
            "malformed compress_certificate extension");
}

TEST(TlsClientEncryptedFlightTest, RejectsCertificateRequestTrailingSignatureAlgorithms) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    expect_tls13_flight_rejected(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state, const byte_vector&, const private_key&) {
                byte_vector extensions;
                append_extension_bytes(extensions, 0x000d, byte_vector{0x00, 0x02, 0x04, 0x03, 0x00});
                (void) send_server_handshake13(socket, state, 13, make_certificate_request_body(extensions).view());
            },
            "malformed signature_algorithms in CertificateRequest");
}

TEST(Tls13ClientPostHandshakeTest, RejectsUnexpectedPostHandshakeMessageQueuedBeforeRead) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) {
                send_server_post_handshake13(socket, state, 8, const_byte_view());
            },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(200));
                char buffer[4] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                EXPECT_NE(stream.last_error().find("unexpected post-handshake message"), string::npos)
                        << stream.last_error().data();
            });
    EXPECT_TRUE(established);
}

TEST(Tls13ClientPostHandshakeTest, PollSessionTicketsAfterCloseNotify) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) { (void) send_server_alert13(socket, state, 1, 0); },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(100));
                char buffer[4] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
                stream.poll_session_tickets();
            });
    EXPECT_TRUE(established);
}

TEST(TlsClientHandshakeMalformedTest, RejectsReadWriteBeforeHandshakeCompletes) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    tcp_socket socket;
    socket.open();
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    char buffer[4] = {};
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
    EXPECT_EQ(stream.write(buffer, sizeof(buffer)), -1);
    stream.close();
}

TEST(Tls13ClientPostHandshakeTest, ShutdownSendsCloseNotify) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key, [](tcp_socket&, tls13_test_state&) {},
            [](ssl_stream& stream) {
                stream.shutdown();
                stream.shutdown();
            });
    EXPECT_TRUE(established);
}

TEST(Tls13ServerRawClientHelloTest, RejectsCertificateFlightBeyondRecordLimit) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    string cert_pem;
    string key_pem;
    ASSERT_TRUE(read_text_file_local(resource_path("test-server.crt"), cert_pem));
    ASSERT_TRUE(read_text_file_local(resource_path("test-server.key"), key_pem));
    string repeated_cert_pem;
    for (int index = 0; index < 40; ++index) {
        repeated_cert_pem.append(cert_pem);
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_NO_THROW(context.load_certificate_memory(repeated_cert_pem, key_pem));
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        send_tls13_client_hello_raw(socket, byte_vector());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("failed to seal handshake record"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, RejectsClientHelloWithoutTls13SupportedVersion) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_min_version(tls_version::tls_1_3);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        client_hello_builder builder;
        builder.supported_versions = false;
        append_extension_bytes(builder.extra_extensions, 0x002b, byte_vector{0x04, 0x03, 0x03, 0x03, 0x02});
        const byte_vector hello = builder.build();
        send_tls_record(socket, 22, hello.view(), 0x0301);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("TLS 1.3 is required by the server"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, RejectsHandshakeWhenServerCertificateIsMissing) {
    ssl_context context(ssl_method::tls_server);
    context.set_max_version(tls_version::tls_1_2);
    expect_tls12_server_rejected(
            context,
            [](tcp_socket& socket) {
                const byte_vector body = make_tls12_client_hello_body(
                        byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, tls12_default_extensions(), byte_vector{0x01, 0x00});
                send_tls12_handshake(socket, 1, body.view());
            },
            "server certificate is not configured");
}

TEST(Tls12ClientMalformedServerFlightTest, IgnoresPostHandshakeChangeCipherSpecAndAllowsShutdown) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        try {
            auto pending = acceptor.accept();
            ssl_stream server(server_context);
            server.set_fd(pending.native_handle());
            server.accept();
            const byte_t ccs[6] = {20, 0x03, 0x03, 0x00, 0x01, 0x01};
            for (int index = 0; index < 32; ++index) {
                pending.send_all({reinterpret_cast<const char*>(ccs), sizeof(ccs)});
            }
            this_thread::sleep_for(milliseconds(150));
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream client(client_context);
    client.set_fd(socket.native_handle());
    client.set_peer_identity("localhost");
    ASSERT_TRUE(client.connect());
    char buffer[1] = {};
    EXPECT_EQ(client.read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.last_error().find("connection closed"), string::npos) << client.last_error().data();
    client.shutdown();
    server_thread.join();
}

TEST(Tls12ServerMalformedTest, RejectsShortClientKeyExchangePublicKey) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        (void) send_tls12_client_finished(socket, 20, true, 16);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(TlsClientHandshakeMalformedTest, AcceptsSniAsServerIdentityWhenVerifying) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::peer);
    const auto server_script = [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        const byte_t alert[2] = {2, 40};
        send_tls_record(socket, 21, const_byte_view(alert, 2));
    };
    const client_handshake_result sni_result =
            run_client_against_server(context, string(), server_script, shared_ptr<tls_session>(), "localhost");
    EXPECT_FALSE(sni_result.established);
    EXPECT_NE(sni_result.error.find("peer sent alert"), string::npos) << sni_result.error.data();
    const client_handshake_result identity_result = run_client_against_server(context, "localhost", server_script);
    EXPECT_FALSE(identity_result.established);
    EXPECT_NE(identity_result.error.find("peer sent alert"), string::npos) << identity_result.error.data();
}

TEST(Tls13ClientPostHandshakeTest, ReadCancelsWhenRunningFlagBecomesFalse) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        try {
            auto pending = acceptor.accept();
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, neforce::test::slow_timeout(milliseconds(3000)));
            this_thread::sleep_for(milliseconds(500));
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    ASSERT_TRUE(client.set_nonblocking(true));
    atomic<bool> running{true};
    client.get_ssl_stream().set_io_deadline(none, &running);
    thread stop_thread([&]() {
        this_thread::sleep_for(milliseconds(50));
        running.store(false);
    });
    char buffer[4] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("read timeout"), string::npos)
            << client.get_ssl_stream().last_error().data();
    stop_thread.join();
    client.close();
    server_thread.join();
}

TEST(Tls13ClientPostHandshakeTest, ReadTimesOutWhenDeadlineExpiresWhileRunning) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        try {
            auto pending = acceptor.accept();
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            this_thread::sleep_for(milliseconds(500));
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    ASSERT_TRUE(client.set_nonblocking(true));
    atomic<bool> running{true};
    client.get_ssl_stream().set_io_deadline(steady_clock::now() + milliseconds(150), &running);
    char buffer[4] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("read timeout"), string::npos)
            << client.get_ssl_stream().last_error().data();
    client.close();
    server_thread.join();
}

TEST(Tls13ClientPostHandshakeTest, WritesCompleteWhenPeerDrains) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    const size_t payload_size = 8 * 1024 * 1024;
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        try {
            auto pending = acceptor.accept();
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, neforce::test::slow_timeout(milliseconds(3000)));
            char buffer[65536] = {};
            size_t received = 0;
            while (received < payload_size) {
                const ssize_t count = socket.receive({buffer, sizeof(buffer)});
                if (count <= 0) {
                    break;
                }
                received += static_cast<size_t>(count);
            }
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, neforce::test::slow_timeout(milliseconds(5000))));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr,
                                           neforce::test::slow_timeout(milliseconds(3000))));
    ASSERT_TRUE(client.set_nonblocking(true));
    client.get_ssl_stream().set_io_deadline(steady_clock::now() + neforce::test::slow_timeout(milliseconds(30000)));
    const byte_vector payload(payload_size, 0x55);
    EXPECT_EQ(client.get_ssl_stream().write(payload.data(), payload.size()), static_cast<ssize_t>(payload.size()));
    client.get_ssl_stream().set_io_deadline(none);
    client.close();
    server_thread.join();
}

TEST(Tls13ClientPostHandshakeTest, ReadTimesOutWhenDeadlineAlreadyExpired) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key, [](tcp_socket&, tls13_test_state&) {},
            [](ssl_stream& stream) {
                stream.set_io_deadline(steady_clock::now());
                char buffer[4] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                EXPECT_NE(stream.last_error().find("read timeout"), string::npos) << stream.last_error().data();
            });
    EXPECT_TRUE(established);
}

TEST(TlsClientHandshakeMalformedTest, OmitsPskWhenSessionCannotBeResumed) {
    const byte_vector secret(32, 0x11);
    const byte_vector ticket(4, 0x22);
    const optional<tls_session> valid_created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(3600));
    const optional<tls_session> expired_created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now() - seconds(7200), seconds(3600));
    const byte_vector tls12_id(32, 0x33);
    const byte_vector tls12_secret(48, 0x44);
    const optional<tls_session> tls12_created = tls_session::create(
            tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, tls12_id.view(),
            tls12_secret.view(), const_byte_view(), system_clock::now(), seconds(3600));
    const optional<tls_session> empty_ticket_created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), const_byte_view(), system_clock::now(), seconds(3600));
    ASSERT_TRUE(valid_created.has_value());
    ASSERT_TRUE(expired_created.has_value());
    ASSERT_TRUE(tls12_created.has_value());
    ASSERT_TRUE(empty_ticket_created.has_value());
    const auto server_script = [](tcp_socket& socket) {
        offered_client_hello hello;
        if (!receive_client_hello(socket, hello)) {
            return;
        }
        byte_vector psk;
        EXPECT_FALSE(find_raw_extension(hello.extensions, 0x0029, psk));
        const byte_t alert[2] = {2, 40};
        send_tls_record(socket, 21, const_byte_view(alert, 2));
    };
    ssl_context disabled_context(ssl_method::tls_client);
    disabled_context.set_verify_mode(ssl_verify::none);
    disabled_context.enable_session_reuse(false);
    const client_handshake_result disabled_result = run_client_against_server(
            disabled_context, "localhost", server_script, make_shared<tls_session>(*valid_created));
    EXPECT_FALSE(disabled_result.established);
    ssl_context enabled_context(ssl_method::tls_client);
    enabled_context.set_verify_mode(ssl_verify::none);
    enabled_context.enable_session_reuse(true);
    const client_handshake_result expired_result = run_client_against_server(
            enabled_context, "localhost", server_script, make_shared<tls_session>(*expired_created));
    EXPECT_FALSE(expired_result.established);
    const client_handshake_result tls12_result = run_client_against_server(enabled_context, "localhost", server_script,
                                                                           make_shared<tls_session>(*tls12_created));
    EXPECT_FALSE(tls12_result.established);
    const client_handshake_result empty_ticket_result = run_client_against_server(
            enabled_context, "localhost", server_script, make_shared<tls_session>(*empty_ticket_created));
    EXPECT_FALSE(empty_ticket_result.established);
}

TEST(TlsClientHandshakeMalformedTest, IgnoresTls13SessionForTls12Resumption) {
    const byte_vector secret(32, 0x11);
    const byte_vector ticket(4, 0x22);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                secret.view(), ticket.view(), system_clock::now(), seconds(3600));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    context.enable_tls12_short_connection_acceleration(true);
    const client_handshake_result result = run_client_against_server(
            context, "localhost",
            [](tcp_socket& socket) {
                offered_client_hello hello;
                if (!receive_client_hello(socket, hello)) {
                    return;
                }
                EXPECT_TRUE(hello.session_id.empty());
                const byte_t alert[2] = {2, 40};
                send_tls_record(socket, 21, const_byte_view(alert, 2));
            },
            make_shared<tls_session>(*created));
    EXPECT_FALSE(result.established);
}

TEST(TlsClientHandshakeMalformedTest, IgnoresExpiredTls12SessionForResumption) {
    const byte_vector id(32, 0x33);
    const byte_vector secret(48, 0x44);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, id.view(),
                                secret.view(), const_byte_view(), system_clock::now() - seconds(7200), seconds(3600));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    context.enable_tls12_short_connection_acceleration(true);
    const client_handshake_result result = run_client_against_server(
            context, "localhost",
            [](tcp_socket& socket) {
                offered_client_hello hello;
                if (!receive_client_hello(socket, hello)) {
                    return;
                }
                EXPECT_TRUE(hello.session_id.empty());
                const byte_t alert[2] = {2, 40};
                send_tls_record(socket, 21, const_byte_view(alert, 2));
            },
            make_shared<tls_session>(*created));
    EXPECT_FALSE(result.established);
}

TEST(TlsClientEncryptedFlightTest, RejectsCertificateEntryWithMultipleExtensions) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.enable_ocsp_stapling(true);
    byte_vector entry_extensions;
    append_extension_bytes(entry_extensions, 0x0005, byte_vector{0x01, 0x00, 0x00, 0x00, 0x00});
    append_extension_bytes(entry_extensions, 0x0010, byte_vector());
    expect_tls13_flight_rejected(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state, const byte_vector& cert_der, const private_key&) {
                (void) send_server_handshake13(socket, state, 11,
                                               make_certificate13_body(cert_der, entry_extensions).view());
            },
            "unexpected certificate entry extension");
}

TEST(Tls13ServerRawClientHelloTest, CompletesHandshakeWithClampedSessionTimeout) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_timeout(604801);
    const server_run_result result = run_server_against_client(
            context, [](tcp_socket& socket) { (void) complete_tls13_server_handshake(socket); });
    EXPECT_TRUE(result.accepted) << result.error.data();
}

TEST(Tls12ServerMalformedTest, ServesFlightWithoutOcspWhenClientRequestsAndNoResponseConfigured) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector extensions = tls12_default_extensions();
        append_extension_bytes(extensions, 0x0005, make_status_request_extension_data());
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, extensions, byte_vector{0x01, 0x00});
        (void) send_tls12_client_hello_and_read_flight(socket, body);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, ServesFlightWithoutOcspWhenConfiguredResponseIsEmpty) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    ASSERT_NO_THROW(context.set_ocsp_stapling_responses({byte_vector()}));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector extensions = tls12_default_extensions();
        append_extension_bytes(extensions, 0x0005, make_status_request_extension_data());
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xc0, 0x2f, 0xc0, 0x2b}, extensions, byte_vector{0x01, 0x00});
        (void) send_tls12_client_hello_and_read_flight(socket, body);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, IgnoresPskWithTruncatedIdentity) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.enable_session_reuse(true);
    const vector<byte_vector> psk_cases = {byte_vector{0x00, 0x03, 0x00, 0x02, 0xaa}, byte_vector{0x00, 0x01, 0xaa}};
    for (const byte_vector& psk_data: psk_cases) {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, psk_data);
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            send_tls13_client_hello_raw(socket, extra);
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_FALSE(result.error.empty()) << result.error.data();
    }
}

TEST(Tls13ServerRawClientHelloTest, HandlesPreSharedKeyAtExactExtensionBoundaries) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.enable_session_reuse(true);
    const vector<byte_vector> psk_cases = {byte_vector(), byte_vector{0x00}};
    for (const byte_vector& psk_data: psk_cases) {
        byte_vector extra;
        append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x01, 0x01});
        append_extension_bytes(extra, 0x0029, psk_data);
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            send_tls13_client_hello_raw(socket, extra);
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed pre_shared_key identities"), string::npos) << result.error.data();
    }
}

TEST(Tls12ServerMalformedTest, ClassifiesEccCipherSuiteRangeBoundaries) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    struct suite_case {
        uint16_t suite;
        const char* expected;
    };
    const vector<suite_case> cases = {{0xC001, "no common TLS 1.2 cipher suite"},
                                      {0xC0FF, "no common TLS 1.2 cipher suite"},
                                      {0xCCA8, ""},
                                      {0xCCAD, "no common TLS 1.2 cipher suite"},
                                      {0x1301, "no common TLS 1.2 cipher suite"},
                                      {0x1305, "no common TLS 1.2 cipher suite"}};
    for (const suite_case& item: cases) {
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        context.set_max_version(tls_version::tls_1_2);
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            const byte_vector suites{static_cast<byte_t>((item.suite >> 8) & 0xFF),
                                     static_cast<byte_t>(item.suite & 0xFF)};
            const byte_vector body =
                    make_tls12_client_hello_body(suites, tls12_default_extensions(), byte_vector{0x01, 0x00});
            send_tls12_handshake(socket, 1, body.view());
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        if (item.expected[0] == '\0') {
            EXPECT_FALSE(result.error.empty());
            EXPECT_EQ(result.error.find("no common TLS 1.2 cipher suite"), string::npos) << result.error.data();
        } else {
            EXPECT_NE(result.error.find(item.expected), string::npos) << result.error.data();
        }
    }
}

TEST(Tls12ServerMalformedTest, ClassifiesSupportedGroupRangeBoundaries) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    for (const uint16_t group: {static_cast<uint16_t>(0x0017), static_cast<uint16_t>(0x001E)}) {
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        context.set_max_version(tls_version::tls_1_2);
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            byte_vector extensions;
            append_extension_bytes(
                    extensions, 0x000a,
                    byte_vector{0x00, 0x02, static_cast<byte_t>(group >> 8), static_cast<byte_t>(group & 0xFF)});
            const byte_vector body =
                    make_tls12_client_hello_body(byte_vector{0x00, 0x2F}, extensions, byte_vector{0x01, 0x00});
            send_tls12_handshake(socket, 1, body.view());
            this_thread::sleep_for(milliseconds(80));
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("client sent elliptic-curve extensions without an ECC cipher suite"), string::npos)
                << result.error.data();
    }
}

TEST(Tls12ServerMalformedTest, IgnoresTrailingByteOfOddCipherSuiteList) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0x00, 0x2F, 0xC0}, tls12_default_extensions());
        send_tls12_handshake(socket, 1, body.view());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("client sent elliptic-curve extensions without an ECC cipher suite"), string::npos)
            << result.error.data();
}

TEST(Tls12ServerMalformedTest, DoesNotReadCompressionLengthAsCipherSuite) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const byte_vector compression(0x2F, 0x00);
    const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xC0, 0xFF, 0xC0}, byte_vector(), compression);
        send_tls12_handshake(socket, 1, body.view());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("no common TLS 1.2 cipher suite"), string::npos) << result.error.data();
}

TEST(Tls12ServerMalformedTest, AcceptsMaximumLengthClientSessionId) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        const byte_vector body = make_tls12_client_hello_body(byte_vector{0xC0, 0x2F}, tls12_default_extensions(),
                                                              byte_vector{0x01, 0x00}, byte_vector(32, 0x77));
        send_tls12_handshake(socket, 1, body.view());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_TRUE(result.error.find("recv failed") != string::npos || result.error.find("send failed") != string::npos ||
                result.error.find("connection closed") != string::npos)
            << result.error.data();
}

TEST(Tls12ServerMalformedTest, RejectsEmptyCompressionMethodListWithoutReadingExtensions) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xC0, 0x2F}, tls12_default_extensions(), byte_vector());
        send_tls12_handshake(socket, 1, body.view());
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("client does not offer null compression"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, RejectsTrailingByteOfOddCipherSuiteList) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        client_hello_builder builder;
        builder.raw_suites = byte_vector{0x00, 0x2F, 0x13};
        builder.include_signature_algorithms = true;
        builder.signature_algorithms_data = byte_vector{0x00, 0x02, 0x04, 0x01};
        const byte_vector hello = builder.build();
        send_tls_record(socket, 22, hello.view(), 0x0301);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("no common cipher suite"), string::npos) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, DoesNotReadByteAfterPskKeyExchangeModes) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.enable_session_reuse(true);
    byte_vector extra;
    append_extension_bytes(extra, 0x002d, byte_vector{0x02, 0x00, 0x00});
    append_extension_bytes(extra, 0x0100, byte_vector());
    append_extension_bytes(extra, 0x0029, byte_vector());
    const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
        send_tls13_client_hello_raw(socket, extra);
        this_thread::sleep_for(milliseconds(80));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_FALSE(result.error.empty()) << result.error.data();
}

TEST(Tls13ServerRawClientHelloTest, ChecksSupportedVersionListBoundaries) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_min_version(tls_version::tls_1_3);
    auto run_case = [&](const byte_vector& versions, const byte_vector& trailing, const char* expected) {
        const server_run_result result = run_server_against_client(context, [&](tcp_socket& socket) {
            client_hello_builder builder;
            builder.supported_versions = false;
            builder.include_signature_algorithms = true;
            builder.signature_algorithms_data = byte_vector{0x00, 0x04, 0x08, 0x04, 0x04, 0x01};
            append_extension_bytes(builder.extra_extensions, 0x002b, versions);
            builder.extra_extensions.insert(builder.extra_extensions.end(), trailing.begin(), trailing.end());
            const byte_vector hello = builder.build();
            send_tls_record(socket, 22, hello.view(), 0x0301);
            this_thread::sleep_for(milliseconds(80));
        });
        (void) expected;
        EXPECT_FALSE(result.accepted);
        EXPECT_FALSE(result.error.empty()) << result.error.data();
    };
    byte_vector trailing;
    append_extension_bytes(trailing, 0x0400, byte_vector());
    run_case(byte_vector{0x03, 0x03, 0x03, 0x03}, trailing, "TLS 1.3 is required by the server");
    run_case(byte_vector{0x01, 0x03, 0x04}, byte_vector(), "recv failed");
}

TEST(Tls13ServerRawClientHelloTest, RejectsHandshakeBufferAtExactLimit) {
    ssl_context context(ssl_method::tls_server);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        byte_vector payload(16384, 0xAA);
        payload[0] = 8;
        payload[1] = 0xFF;
        payload[2] = 0xFF;
        payload[3] = 0xFF;
        for (int index = 0; index < 256; ++index) {
            send_tls_record(socket, 22, payload.view(), 0x0301);
        }
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("connection closed"), string::npos) << result.error.data();
}

TEST(Tls13ClientPostHandshakeTest, ProcessesQueuedSessionTicketAtExactMessageBoundary) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.enable_session_reuse(true);
    byte_vector body;
    byte_writer writer(body);
    writer.write_be32(3600);
    writer.write_be32(0x12345678);
    writer.write_u8(0);
    writer.write_be16(2);
    writer.write_u8(0xAA);
    writer.write_u8(0xBB);
    writer.write_be16(0);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [&](tcp_socket& socket, tls13_test_state& state) {
                send_server_post_handshake13(socket, state, 4, body.view());
            },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(150));
                stream.poll_session_tickets();
                EXPECT_NE(stream.session(), nullptr);
            });
    EXPECT_TRUE(established);
}

TEST(Tls13ClientPostHandshakeTest, RejectsEmptyFourBytePostHandshakeHandshakeMessage) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) {
                send_server_post_handshake13(socket, state, 4, const_byte_view());
            },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(150));
                char buffer[4] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                EXPECT_NE(stream.last_error().find("malformed NewSessionTicket"), string::npos)
                        << stream.last_error().data();
            });
    EXPECT_TRUE(established);
}

TEST(Tls13ClientPostHandshakeTest, RejectsHandshakeBufferAtExactLimit) {
    byte_vector cert;
    private_key key;
    ASSERT_TRUE(load_certificate_der(resource_path("test-server.crt"), cert));
    ASSERT_TRUE(load_private_key_file(resource_path("test-server.key"), key));
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    const bool established = drive_tls13_post_handshake(
            context, cert, key,
            [](tcp_socket& socket, tls13_test_state& state) {
                (void) send_oversized_handshake_records(socket, state.server_application_write, 256);
            },
            [](ssl_stream& stream) {
                this_thread::sleep_for(milliseconds(200));
                char buffer[1] = {};
                EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
                const string error = stream.last_error();
                EXPECT_TRUE(error.find("recv failed") != string::npos ||
                            error.find("connection closed") != string::npos)
                        << error.data();
            });
    EXPECT_TRUE(established);
}

TEST(TlsClientHandshakeMalformedTest, OffersMaximumLengthTls12SessionId) {
    const byte_vector id(32, 0x33);
    const byte_vector secret(48, 0x44);
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, id.view(),
                                secret.view(), const_byte_view(), system_clock::now(), seconds(3600));
    ASSERT_TRUE(created.has_value());
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    context.set_max_version(tls_version::tls_1_2);
    context.enable_tls12_short_connection_acceleration(true);
    context.enable_session_reuse(true);
    const client_handshake_result result = run_client_against_server(
            context, "localhost",
            [&](tcp_socket& socket) {
                offered_client_hello hello;
                if (!receive_client_hello(socket, hello)) {
                    return;
                }
                EXPECT_EQ(hello.session_id.size(), 32u);
                EXPECT_TRUE(hello.session_id == id);
                const byte_t alert[2] = {2, 40};
                send_tls_record(socket, 21, const_byte_view(alert, 2));
            },
            make_shared<tls_session>(*created));
    EXPECT_FALSE(result.established);
}

TEST(Tls12SessionCacheBoundaryTest, ResumesAtExactSingleSessionCapacity) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    server_context.set_session_cache_size(1_B);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                this_thread::sleep_for(milliseconds(80));
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> session;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        session = client.get_ssl_stream().session();
        ASSERT_NE(session, nullptr);
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", session, milliseconds(3000)));
        EXPECT_TRUE(client.get_ssl_stream().session_reused());
        client.close();
    }
    server_thread.join();
}

TEST(Tls12ExporterBoundaryTest, AcceptsMaximumExporterLabelAndContextLengths) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            this_thread::sleep_for(milliseconds(500));
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    const string label(65535, 'a');
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(label.view(), const_byte_view(), 16).size(), 16u);
    const byte_vector context(65535, 0x5A);
    EXPECT_EQ(client.get_ssl_stream()
                      .export_keying_material("label", const_byte_view(context.data(), context.size()), 16)
                      .size(),
              16u);
    client.close();
    server_thread.join();
}

TEST(Tls12SessionCacheBoundaryTest, DoesNotTreatCompressionLengthAsResumedCipherSuite) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    string first_error;
    string second_error;
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                if (index == 0) {
                    this_thread::sleep_for(milliseconds(100));
                }
            } catch (const exception& error) {
                if (index == 0) {
                    first_error = error.what();
                } else {
                    second_error = error.what();
                }
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> session;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        session = client.get_ssl_stream().session();
        ASSERT_NE(session, nullptr);
        client.close();
    }
    {
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
        byte_vector extensions;
        byte_vector sni_name;
        byte_writer sni_name_writer(sni_name);
        sni_name_writer.write_u8(0);
        sni_name_writer.write_be16(9);
        sni_name_writer.write_string("localhost");
        byte_vector sni_list;
        byte_writer sni_list_writer(sni_list);
        sni_list_writer.write_be16(static_cast<uint16_t>(sni_name.size()));
        sni_list_writer.write_bytes(sni_name);
        append_extension_bytes(extensions, 0x0000, sni_list);
        append_extension_bytes(extensions, 0x0017, byte_vector());
        append_extension_bytes(extensions, 0x000a, byte_vector{0x00, 0x02, 0x00, 0x1D});
        const byte_vector compression(0x2F, 0x00);
        const const_byte_view session_id_view = session->id();
        const byte_vector session_id(session_id_view.begin(), session_id_view.end());
        const byte_vector body =
                make_tls12_client_hello_body(byte_vector{0xC0, 0xFF, 0xC0}, extensions, compression, session_id);
        send_tls12_handshake(socket, 1, body.view());
        this_thread::sleep_for(milliseconds(150));
    }
    server_thread.join();
    EXPECT_TRUE(first_error.empty()) << first_error.data();
    EXPECT_NE(second_error.find("no common TLS 1.2 cipher suite"), string::npos)
            << static_cast<const char*>(second_error.data());
}

TEST(Tls12ServerMalformedTest, RejectsClientKeyExchangeWithTrailingPublicKeyByte) {
    if (!server_certificate_available()) {
        GTEST_SKIP() << "tests/resource/test-server.crt is missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_max_version(tls_version::tls_1_2);
    const server_run_result result = run_server_against_client(context, [](tcp_socket& socket) {
        (void) send_tls12_client_finished(socket, 20, false, 31, true);
        this_thread::sleep_for(milliseconds(50));
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("record authentication failed"), string::npos) << result.error.data();
}
