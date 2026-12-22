#include "../../../../src/network/ssl/ssl_internal.hpp"
#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_session_cache.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/ssl/sni_manager.hpp>
#include <NeForce/network/ssl/tls/tls_session.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
#include <NeForce/network/tcp/tcp_server.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/bytes.hpp>
#include <helper/http_helpers.hpp>
#include <helper/tls_vectors.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    optional<tls_session> make_session(const tls_version version = tls_version::tls_1_3,
                                       const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       const uint32_t age_add = 0, const bool with_fingerprint = false) {
        const byte_vector id = text_bytes("session-id");
        const byte_vector secret = byte_vector(32, 0x5a);
        const byte_vector ticket = text_bytes("ticket");
        const byte_vector fingerprint = with_fingerprint ? byte_vector(32, 0x7c) : byte_vector();
        return tls_session::create(version, suite, const_byte_view(id.data(), id.size()),
                                   const_byte_view(secret.data(), secret.size()),
                                   const_byte_view(ticket.data(), ticket.size()), system_clock::now(), seconds(3600),
                                   false, age_add, const_byte_view(fingerprint.data(), fingerprint.size()));
    }

    bool receive_exact(tcp_socket& socket, const size_t size, byte_vector& buffer) {
        buffer.resize(size);
        size_t received = 0;
        while (received < size) {
            const ssize_t count = socket.receive({reinterpret_cast<char*>(buffer.data()) + received, size - received});
            if (count <= 0) {
                return false;
            }
            received += static_cast<size_t>(count);
        }
        return true;
    }

    bool receive_record(tcp_socket& socket, byte_vector& record) {
        byte_vector header;
        if (!receive_exact(socket, 5, header)) {
            return false;
        }
        const size_t length = (static_cast<size_t>(header[3]) << 8) | header[4];
        byte_vector payload;
        if (length > 0 && !receive_exact(socket, length, payload)) {
            return false;
        }
        record = header;
        record.insert(record.end(), payload.begin(), payload.end());
        return true;
    }

    byte_vector make_client_hello_without_key_share() {
        byte_vector extensions;
        {
            const byte_t data[3] = {0x02, 0x03, 0x04};
            append_extension(extensions, 0x002b, data, sizeof(data));
        }
        {
            const byte_t data[4] = {0x00, 0x02, 0x00, 0x1d};
            append_extension(extensions, 0x000a, data, sizeof(data));
        }
        {
            const byte_t data[4] = {0x00, 0x02, 0x04, 0x03};
            append_extension(extensions, 0x000d, data, sizeof(data));
        }

        byte_vector body;
        const byte_t version[2] = {0x03, 0x03};
        body.insert(body.end(), version, version + 2);
        const byte_vector random = byte_vector(32, 0x42);
        body.insert(body.end(), random.begin(), random.end());
        body.push_back(0);
        body.push_back(0x00);
        body.push_back(0x02);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(0x01);
        body.push_back(0x00);
        body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
        body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
        body.insert(body.end(), extensions.begin(), extensions.end());

        byte_vector handshake;
        handshake.push_back(1);
        handshake.push_back(0);
        handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
        handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
        handshake.insert(handshake.end(), body.begin(), body.end());

        byte_vector record;
        record.push_back(22);
        record.push_back(0x03);
        record.push_back(0x01);
        record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
        record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
        record.insert(record.end(), handshake.begin(), handshake.end());
        return record;
    }

    bool find_extension_value(const_byte_view extensions, const uint16_t wanted, const_byte_view& value) {
        const optional<vector<tls_extension>> parsed = tls_parse_extensions(extensions);
        return parsed.has_value() && tls_find_extension(*parsed, wanted, value);
    }

    struct client_hello_info {
        byte_vector random;
        byte_vector session_id;
        byte_vector suites;
        byte_vector extensions;
    };

    bool parse_client_hello_info(const_byte_view body, client_hello_info& info) {
        if (body.size() < 2 + 32 + 1) {
            return false;
        }
        info.random.assign(body.data() + 2, body.data() + 2 + 32);
        size_t offset = 2 + 32;
        const uint8_t session_length = body[offset++];
        if (offset + session_length > body.size()) {
            return false;
        }
        info.session_id.assign(body.data() + offset, body.data() + offset + session_length);
        offset += session_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t suites_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + suites_length > body.size()) {
            return false;
        }
        info.suites.assign(body.data() + offset, body.data() + offset + suites_length);
        offset += suites_length;
        if (offset + 1 > body.size()) {
            return false;
        }
        const uint8_t compression_length = body[offset++];
        if (offset + compression_length > body.size()) {
            return false;
        }
        offset += compression_length;
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t extensions_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + extensions_length != body.size()) {
            return false;
        }
        info.extensions.assign(body.data() + offset, body.data() + offset + extensions_length);
        return true;
    }

    bool parse_server_hello_body(const_byte_view body, const_byte_view& random, const_byte_view& extensions,
                                 uint16_t& cipher, uint8_t& compression) {
        if (body.size() < 2 + 32 + 1) {
            return false;
        }
        random = const_byte_view(body.data() + 2, 32);
        size_t offset = 2 + 32;
        const uint8_t session_length = body[offset++];
        if (offset + session_length > body.size()) {
            return false;
        }
        offset += session_length;
        if (offset + 3 > body.size()) {
            return false;
        }
        cipher = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        compression = body[offset++];
        if (offset + 2 > body.size()) {
            return false;
        }
        const uint16_t extensions_length = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
        offset += 2;
        if (offset + extensions_length != body.size()) {
            return false;
        }
        extensions = const_byte_view(body.data() + offset, extensions_length);
        return true;
    }

    byte_t hello_retry_random_bytes[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                           0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                           0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};

    bool read_text_file(const path& target, string& content) {
        file input;
        if (!input.open(target, false, file_access::read)) {
            return false;
        }
        content = input.read_binary();
        return true;
    }

    bool load_certificate_der(const path& cert_file, byte_vector& der) {
        string content;
        if (!read_text_file(cert_file, content)) {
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

    bool load_private_key(const path& key_file, private_key& key) {
        string content;
        if (!read_text_file(key_file, content)) {
            return false;
        }
        optional<private_key> parsed = private_key::parse_pem(content.view());
        if (!parsed) {
            return false;
        }
        key = move(*parsed);
        return true;
    }

    byte_vector make_tls_record(const byte_t type, const const_byte_view payload, const uint16_t version = 0x0303) {
        byte_vector record;
        byte_writer writer(record);
        writer.write_u8(type);
        writer.write_u8(static_cast<byte_t>((version >> 8) & 0xFF));
        writer.write_u8(static_cast<byte_t>(version & 0xFF));
        writer.write_be16(static_cast<uint16_t>(payload.size()));
        writer.write_bytes(payload);
        return record;
    }

    void send_tls_record(tcp_socket& socket, const byte_t type, const const_byte_view payload,
                         const uint16_t version = 0x0303) {
        const byte_vector record = make_tls_record(type, payload, version);
        socket.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
    }

    bool receive_tls_record(tcp_socket& socket, byte_t& type, byte_vector& payload) {
        byte_vector record;
        if (!receive_record(socket, record) || record.size() < 5) {
            return false;
        }
        type = record[0];
        payload.assign(record.begin() + 5, record.end());
        return true;
    }

    byte_vector build_handshake_message(const byte_t type, const const_byte_view body) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body.size()));
        writer.write_bytes(body);
        return message;
    }

    byte_vector tls12_client_hello_extensions() {
        byte_vector extensions;
        {
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
            append_extension(extensions, 0x000A, groups, sizeof(groups));
        }
        {
            const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x03};
            append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        }
        return extensions;
    }

    byte_vector tls13_client_hello_extensions() {
        byte_vector extensions;
        {
            const byte_t versions[3] = {0x02, 0x03, 0x04};
            append_extension(extensions, 0x002B, versions, sizeof(versions));
        }
        {
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
            append_extension(extensions, 0x000A, groups, sizeof(groups));
        }
        {
            const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x03};
            append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        }
        {
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(36);
            share_writer.write_be16(0x001D);
            share_writer.write_be16(32);
            share_writer.write_bytes(byte_vector(32, 0x55));
            append_extension(extensions, 0x0033, share.data(), share.size());
        }
        return extensions;
    }

    byte_vector build_client_hello_record(const byte_vector& extensions, const uint16_t suite,
                                          const uint16_t legacy_version = 0x0303) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(legacy_version);
        writer.write_bytes(byte_vector(32, 0x42));
        writer.write_u8(0);
        writer.write_be16(2);
        writer.write_be16(suite);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        const byte_vector handshake = build_handshake_message(1, body.view());
        return make_tls_record(static_cast<byte_t>(tls_content_type::handshake), handshake.view(), 0x0301);
    }

    byte_vector build_server_hello_body(const uint16_t legacy_version, const uint16_t suite,
                                        const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(legacy_version);
        writer.write_bytes(byte_vector(32, 0x33));
        writer.write_u8(0);
        writer.write_be16(suite);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    bool server_rejects_record_with_alert(const byte_vector& record, const byte_t expected_alert) {
        ssl_context context(ssl_method::tls_server);
        if (!context.load_certificate(server_cert, server_key)) {
            return false;
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return false;
        }
        atomic<bool> stop{false};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                try {
                    ssl_socket socket(move(*pending));
                    socket.init_server_ssl(context, milliseconds(2000));
                } catch (...) {
                }
            }
        });
        tcp_socket client;
        client.open();
        const bool connected = client.connect(*endpoint, milliseconds(5000));
        bool received = false;
        byte_t alert_type = 0;
        byte_vector alert_payload;
        if (connected) {
            client.set_receive_timeout(milliseconds(1500));
            client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
            received = receive_tls_record(client, alert_type, alert_payload);
        }
        stop.store(true);
        server_thread.join();
        client.close();
        return connected && received && alert_type == static_cast<byte_t>(tls_content_type::alert) &&
               alert_payload.size() == 2 && alert_payload[1] == expected_alert;
    }

    bool client_rejects_server_hello_with_alert(const byte_vector& server_hello, const tls_version target_version,
                                                const byte_t expected_alert) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return false;
        }
        atomic<bool> stop{false};
        atomic<bool> alert_received{false};
        atomic<int> alert_description{0};
        thread server_thread([&]() {
            while (!stop.load()) {
                auto pending = acceptor.accept_nonblock();
                if (!pending) {
                    this_thread::sleep_for(milliseconds(2));
                    continue;
                }
                tcp_socket client = move(*pending);
                byte_t record_type = 0;
                byte_vector payload;
                if (!receive_tls_record(client, record_type, payload)) {
                    continue;
                }
                const byte_vector handshake = build_handshake_message(2, server_hello.view());
                send_tls_record(client, 22, handshake.view());
                client.set_receive_timeout(milliseconds(2000));
                byte_t alert_type = 0;
                byte_vector alert_payload;
                if (receive_tls_record(client, alert_type, alert_payload) &&
                    alert_type == static_cast<byte_t>(tls_content_type::alert) && alert_payload.size() == 2) {
                    alert_received.store(true);
                    alert_description.store(alert_payload[1]);
                }
            }
        });
        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(ssl_verify::none);
        if (target_version == tls_version::tls_1_2) {
            context.set_max_version(tls_version::tls_1_2);
        } else {
            context.set_min_version(tls_version::tls_1_3);
        }
        tcp_socket socket;
        socket.open();
        const bool connected = socket.connect(*endpoint, milliseconds(5000));
        bool established = false;
        if (connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            established = stream.connect();
        }
        stop.store(true);
        server_thread.join();
        socket.close();
        return connected && !established && alert_received.load() &&
               alert_description.load() == static_cast<int>(expected_alert);
    }

    byte_vector build_client_hello_message(const byte_vector& random, const byte_vector& session_id,
                                           const byte_vector& suites, const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(random);
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(static_cast<uint16_t>(suites.size()));
        writer.write_bytes(suites);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return build_handshake_message(1, body.view());
    }

    tls_traffic_keys traffic_keys_for(const tls_cipher_suite suite, const const_byte_view secret) {
        const tls_hash hash = hash_for_suite(suite);
        const tls_cipher_traits traits = cipher_traits(suite);
        return tls_traffic_keys{suite, tls_hkdf_expand_label(hash, secret, "key", const_byte_view(), traits.key_length),
                                tls_hkdf_expand_label(hash, secret, "iv", const_byte_view(), traits.iv_length)};
    }

    struct tls13_state {
        tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
        tls_hash hash{tls_hash::sha256};
        byte_vector transcript;
        byte_vector handshake_secret;
        byte_vector client_handshake_secret;
        byte_vector server_handshake_secret;
        byte_vector client_application_secret;
        byte_vector server_application_secret;
        tls_record_layer client_handshake_read;
        tls_record_layer client_handshake_write;
        tls_record_layer server_handshake_read;
        tls_record_layer server_handshake_write;
        tls_record_layer client_application_read;
        tls_record_layer client_application_write;
        tls_record_layer server_application_read;
        tls_record_layer server_application_write;
    };

    void derive_handshake_secrets(tls13_state& state, const const_byte_view shared) {
        const size_t hash_size = tls_hash_size(state.hash);
        const byte_vector zeros(hash_size, 0);
        const byte_vector early = tls_hkdf_extract(state.hash, zeros.view(), zeros.view());
        const byte_vector derived = tls13_derive_secret(state.hash, early.view(), "derived", const_byte_view());
        state.handshake_secret = tls_hkdf_extract(state.hash, derived.view(), shared);
        state.client_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "c hs traffic", state.transcript.view());
        state.server_handshake_secret =
                tls13_derive_secret(state.hash, state.handshake_secret.view(), "s hs traffic", state.transcript.view());
    }

    void derive_application_secrets(tls13_state& state) {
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

    void rotate_secret(byte_vector& secret, tls_record_layer& layer, const tls_cipher_suite suite,
                       const tls_hash hash) {
        secret = tls_hkdf_expand_label(hash, secret.view(), "traffic upd", const_byte_view(), tls_hash_size(hash));
        layer.init(tls_version::tls_1_3, traffic_keys_for(suite, secret.view()), false);
    }

    bool fake_server_send_handshake(tcp_socket& socket, tls_record_layer& layer, const byte_t type,
                                    const const_byte_view body, byte_vector* transcript = nullptr) {
        const byte_vector message = build_handshake_message(type, body);
        if (transcript != nullptr) {
            transcript->insert(transcript->end(), message.begin(), message.end());
        }
        const byte_vector sealed = layer.seal(tls_content_type::handshake, message.view());
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    bool fake_server_send_application(tcp_socket& socket, tls_record_layer& layer, const const_byte_view data) {
        const byte_vector sealed = layer.seal(tls_content_type::application_data, data);
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    bool fake_server_send_alert(tcp_socket& socket, tls_record_layer& layer, const byte_t level,
                                const byte_t description) {
        const byte_t alert[2] = {level, description};
        const byte_vector sealed = layer.seal(tls_content_type::alert, const_byte_view(alert, 2));
        if (sealed.empty()) {
            return false;
        }
        send_tls_record(socket, 23, sealed.view());
        return true;
    }

    bool fake_tls13_server_accept(tcp_socket& socket, tls13_state& state) {
        byte_t record_type = 0;
        byte_vector record_payload;
        if (!receive_tls_record(socket, record_type, record_payload)) {
            return false;
        }
        if (record_type != 22 || record_payload.size() < 4 || record_payload[0] != 1) {
            return false;
        }
        const size_t body_length = (static_cast<size_t>(record_payload[1]) << 16) |
                                   (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
        if (body_length + 4 != record_payload.size()) {
            return false;
        }
        const_byte_view body(record_payload.data() + 4, body_length);
        client_hello_info info;
        if (!parse_client_hello_info(body, info)) {
            return false;
        }
        const_byte_view key_share{};
        if (!find_extension_value(const_byte_view(info.extensions.data(), info.extensions.size()), 0x0033, key_share)) {
            return false;
        }
        if (key_share.size() < 2 + 4 + 32) {
            return false;
        }
        const size_t list_length = (static_cast<size_t>(key_share[0]) << 8) | key_share[1];
        if (list_length + 2 != key_share.size() || list_length < 4 + 32) {
            return false;
        }
        const uint16_t group = static_cast<uint16_t>((key_share[2] << 8) | key_share[3]);
        const size_t entry_length = (static_cast<size_t>(key_share[4]) << 8) | key_share[5];
        if (group != 0x001d || entry_length != 32 || key_share.size() < 6 + 32) {
            return false;
        }
        bool offered = false;
        for (size_t offset = 0; offset + 1 < info.suites.size(); offset += 2) {
            if (static_cast<uint16_t>((info.suites[offset] << 8) | info.suites[offset + 1]) == 0x1301) {
                offered = true;
                break;
            }
        }
        if (!offered) {
            return false;
        }
        x25519_public_key client_public{};
        for (size_t index = 0; index < 32; ++index) {
            client_public[index] = key_share[6 + index];
        }
        state.suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
        state.hash = tls_hash::sha256;
        const x25519_private_key server_private = x25519::generate_private();
        const x25519_public_key server_public = x25519::public_from_private(server_private);
        const x25519_public_key shared_array = x25519::exchange(server_private, client_public);
        const byte_vector shared(shared_array.begin(), shared_array.end());
        const byte_vector server_random(32, 0x77);
        byte_vector sh_extensions;
        {
            const byte_t versions[2] = {0x03, 0x04};
            append_extension(sh_extensions, 0x002b, versions, sizeof(versions));
        }
        {
            byte_vector data;
            byte_writer writer(data);
            writer.write_be16(0x001d);
            writer.write_be16(32);
            writer.write_bytes(server_public);
            append_extension(sh_extensions, 0x0033, data.data(), data.size());
        }
        byte_vector sh_body;
        byte_writer sh_writer(sh_body);
        sh_writer.write_be16(0x0303);
        sh_writer.write_bytes(server_random);
        sh_writer.write_u8(static_cast<uint8_t>(info.session_id.size()));
        sh_writer.write_bytes(info.session_id);
        sh_writer.write_be16(0x1301);
        sh_writer.write_u8(0);
        sh_writer.write_be16(static_cast<uint16_t>(sh_extensions.size()));
        sh_writer.write_bytes(sh_extensions);
        const byte_vector sh_message = build_handshake_message(2, sh_body.view());
        state.transcript.insert(state.transcript.end(), record_payload.begin(), record_payload.end());
        state.transcript.insert(state.transcript.end(), sh_message.begin(), sh_message.end());
        send_tls_record(socket, 22, sh_message.view());
        derive_handshake_secrets(state, shared.view());
        state.server_handshake_write.init(tls_version::tls_1_3,
                                          traffic_keys_for(state.suite, state.server_handshake_secret.view()), false);
        state.client_handshake_read.init(tls_version::tls_1_3,
                                         traffic_keys_for(state.suite, state.client_handshake_secret.view()), false);
        return true;
    }

    struct fake_tls13_partial_options {
        byte_vector ee_extensions;
        bool send_certificate_request{false};
        byte_vector certificate_request_extensions;
        bool send_empty_certificate{false};
        bool send_certificate{false};
        byte_vector certificate_der;
        byte_vector certificate_entry_extension;
    };

    struct fake_tls13_server_result {
        bool connected{false};
        bool handshake_started{false};
        bool received_alert{false};
        byte_t alert_level{0};
        byte_t alert_description{0};
        bool response_received{false};
        bool client_data_received{false};
        string client_data;
        byte_vector exporter_master_secret;
    };

    void serve_fake_tls13_partial(tcp_socket socket, const fake_tls13_partial_options& options,
                                  fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state)) {
                return;
            }
            result.handshake_started = true;
            byte_vector ee_body;
            byte_writer ee_writer(ee_body);
            ee_writer.write_be16(static_cast<uint16_t>(options.ee_extensions.size()));
            ee_writer.write_bytes(options.ee_extensions);
            if (!fake_server_send_handshake(socket, state.server_handshake_write, 8, ee_body.view(),
                                            &state.transcript)) {
                return;
            }
            if (options.send_certificate_request) {
                byte_vector cr_body;
                byte_writer cr_writer(cr_body);
                cr_writer.write_u8(0);
                cr_writer.write_be16(static_cast<uint16_t>(options.certificate_request_extensions.size()));
                cr_writer.write_bytes(options.certificate_request_extensions);
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 13, cr_body.view(),
                                                &state.transcript)) {
                    return;
                }
            }
            if (options.send_empty_certificate) {
                const byte_t certificate_body[4] = {0, 0, 0, 0};
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 11,
                                                const_byte_view(certificate_body, 4), &state.transcript)) {
                    return;
                }
            }
            if (options.send_certificate) {
                byte_vector certificate_list;
                byte_writer list_writer(certificate_list);
                list_writer.write_be24(static_cast<uint32_t>(options.certificate_der.size()));
                list_writer.write_bytes(options.certificate_der);
                list_writer.write_be16(static_cast<uint16_t>(options.certificate_entry_extension.size()));
                list_writer.write_bytes(options.certificate_entry_extension);
                byte_vector certificate_body;
                byte_writer certificate_writer(certificate_body);
                certificate_writer.write_u8(0);
                certificate_writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
                certificate_writer.write_bytes(certificate_list);
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 11, certificate_body.view(),
                                                &state.transcript)) {
                    return;
                }
            }
            socket.set_receive_timeout(milliseconds(2000));
            byte_t record_type = 0;
            byte_vector record_payload;
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                return;
            }
            tls_content_type inner{};
            const optional<byte_vector> plaintext =
                    state.client_handshake_read.open(static_cast<tls_content_type>(record_type), inner,
                                                     const_byte_view(record_payload.data(), record_payload.size()));
            if (!plaintext || inner != tls_content_type::alert || plaintext->size() != 2) {
                return;
            }
            result.received_alert = true;
            result.alert_level = (*plaintext)[0];
            result.alert_description = (*plaintext)[1];
        } catch (...) {
        }
    }

    class fake_tls13_partial_server {
    public:
        explicit fake_tls13_partial_server(fake_tls13_partial_options options) :
        options_(move(options)) {
            acceptor_.open(ip_address::loopback());
            acceptor_.set_nonblocking(true);
            endpoint_ = acceptor_.local_endpoint();
        }

        ~fake_tls13_partial_server() { finish(); }

        bool valid() const { return endpoint_.has_value(); }

        const ip_address& endpoint() const { return *endpoint_; }

        void start() {
            worker_ = thread([this]() {
                while (!stop_.load()) {
                    auto pending = acceptor_.accept_nonblock();
                    if (!pending) {
                        this_thread::sleep_for(milliseconds(2));
                        continue;
                    }
                    tcp_socket client = move(*pending);
                    client.set_nonblocking(false);
                    serve_fake_tls13_partial(move(client), options_, result_);
                    return;
                }
            });
        }

        void finish() {
            stop_.store(true);
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        const fake_tls13_server_result& result() const { return result_; }

    private:
        fake_tls13_partial_options options_;
        tcp_acceptor acceptor_;
        optional<ip_address> endpoint_;
        thread worker_;
        atomic<bool> stop_{false};
        fake_tls13_server_result result_;
    };

    bool fake_tls13_server_finish(tcp_socket& socket, tls13_state& state, const byte_vector& certificate_der,
                                  const private_key& key, fake_tls13_server_result& result) {
        byte_vector ee_body;
        byte_writer ee_writer(ee_body);
        ee_writer.write_be16(0);
        if (!fake_server_send_handshake(socket, state.server_handshake_write, 8, ee_body.view(), &state.transcript)) {
            return false;
        }
        byte_vector certificate_list;
        byte_writer list_writer(certificate_list);
        list_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
        list_writer.write_bytes(certificate_der);
        list_writer.write_be16(0);
        byte_vector certificate_body;
        byte_writer certificate_writer(certificate_body);
        certificate_writer.write_u8(0);
        certificate_writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
        certificate_writer.write_bytes(certificate_list);
        if (!fake_server_send_handshake(socket, state.server_handshake_write, 11, certificate_body.view(),
                                        &state.transcript)) {
            return false;
        }
        const uint16_t scheme_code = key.type() == public_key::algorithm::rsa ? 0x0804 : 0x0403;
        const optional<signature_algorithm> algorithm = signature_from_code(scheme_code);
        if (!algorithm) {
            return false;
        }
        const byte_vector certificate_digest = tls_hash_digest(state.hash, state.transcript.view());
        const byte_vector content = make_certificate_verify_content("server", certificate_digest.view());
        const byte_vector signature = key.sign(*algorithm, content.view());
        byte_vector verify_body;
        byte_writer verify_writer(verify_body);
        verify_writer.write_be16(scheme_code);
        verify_writer.write_be16(static_cast<uint16_t>(signature.size()));
        verify_writer.write_bytes(signature);
        if (!fake_server_send_handshake(socket, state.server_handshake_write, 15, verify_body.view(),
                                        &state.transcript)) {
            return false;
        }
        const byte_vector finished_key =
                tls_hkdf_expand_label(state.hash, state.server_handshake_secret.view(), "finished", const_byte_view(),
                                      tls_hash_size(state.hash));
        const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
        const byte_vector verify_data = tls_hmac(state.hash, finished_key.view(), digest.view());
        if (!fake_server_send_handshake(socket, state.server_handshake_write, 20, verify_data.view(),
                                        &state.transcript)) {
            return false;
        }
        derive_application_secrets(state);
        {
            const size_t hash_size = tls_hash_size(state.hash);
            const byte_vector zeros(hash_size, 0);
            const byte_vector derived =
                    tls13_derive_secret(state.hash, state.handshake_secret.view(), "derived", const_byte_view());
            const byte_vector master = tls_hkdf_extract(state.hash, derived.view(), zeros.view());
            result.exporter_master_secret =
                    tls13_derive_secret(state.hash, master.view(), "exp master", state.transcript.view());
        }
        state.server_application_write.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_application_secret.view()), false);
        state.client_application_read.init(
                tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_application_secret.view()), false);
        byte_t record_type = 0;
        byte_vector record_payload;
        if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
            return false;
        }
        tls_content_type inner{};
        const optional<byte_vector> plaintext =
                state.client_handshake_read.open(static_cast<tls_content_type>(record_type), inner,
                                                 const_byte_view(record_payload.data(), record_payload.size()));
        if (!plaintext || inner != tls_content_type::handshake) {
            return false;
        }
        result.connected = true;
        return true;
    }

    void serve_fake_tls13_close_notify_ticket(tcp_socket socket, const byte_vector& certificate_der,
                                              const private_key& key, fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
            if (!fake_server_send_alert(socket, state.server_application_write, 1, 0)) {
                return;
            }
            byte_vector ticket_body;
            byte_writer ticket_writer(ticket_body);
            ticket_writer.write_be32(3600);
            ticket_writer.write_be32(0x12345678);
            ticket_writer.write_u8(8);
            const byte_vector nonce(8, 0x21);
            ticket_writer.write_bytes(nonce);
            const byte_vector ticket(4, 0x5a);
            ticket_writer.write_be16(static_cast<uint16_t>(ticket.size()));
            ticket_writer.write_bytes(ticket);
            ticket_writer.write_be16(0);
            if (!fake_server_send_handshake(socket, state.server_application_write, 4, ticket_body.view())) {
                return;
            }
            if (!fake_server_send_application(socket, state.server_application_write, text_bytes("leak").view())) {
                return;
            }
            this_thread::sleep_for(milliseconds(100));
        } catch (...) {
        }
    }

    void serve_fake_tls13_key_update(tcp_socket socket, const byte_vector& certificate_der, const private_key& key,
                                     fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
            const byte_t update_request[1] = {1};
            if (!fake_server_send_handshake(socket, state.server_application_write, 24,
                                            const_byte_view(update_request, 1))) {
                return;
            }
            rotate_secret(state.server_application_secret, state.server_application_write, state.suite, state.hash);
            socket.set_receive_timeout(milliseconds(3000));
            byte_t record_type = 0;
            byte_vector record_payload;
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                return;
            }
            tls_content_type inner{};
            const optional<byte_vector> response =
                    state.client_application_read.open(static_cast<tls_content_type>(record_type), inner,
                                                       const_byte_view(record_payload.data(), record_payload.size()));
            if (!response || inner != tls_content_type::handshake || response->size() != 5 || (*response)[0] != 24 ||
                (*response)[1] != 0 || (*response)[2] != 0 || (*response)[3] != 1 || (*response)[4] != 0) {
                return;
            }
            result.response_received = true;
            rotate_secret(state.client_application_secret, state.client_application_read, state.suite, state.hash);
            if (!fake_server_send_application(socket, state.server_application_write, text_bytes("ok").view())) {
                return;
            }
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                return;
            }
            const optional<byte_vector> data =
                    state.client_application_read.open(static_cast<tls_content_type>(record_type), inner,
                                                       const_byte_view(record_payload.data(), record_payload.size()));
            if (!data || inner != tls_content_type::application_data) {
                return;
            }
            result.client_data.assign(reinterpret_cast<const char*>(data->data()), data->size());
            result.client_data_received = true;
        } catch (...) {
        }
    }

    void serve_fake_tls13_complete(tcp_socket socket, const byte_vector& certificate_der, const private_key& key,
                                   fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
        } catch (...) {
        }
    }

    struct fake_tls13_client_options {
        bool include_certificate{false};
        bool send_certificate_message{true};
        bool send_finished{true};
        bool include_signature_algorithms{true};
        vector<uint16_t> signature_algorithms{0x0403, 0x0807};
        bool include_signature_algorithms_cert{false};
        vector<uint16_t> signature_algorithms_cert;
        bool request_status{false};
        bool capture_server_flight_only{false};
        string server_name;
        byte_vector certificate_entry_extension;
        byte_vector certificate_der;
    };

    struct fake_tls13_client_result {
        bool sent_certificate{false};
        bool received_alert{false};
        byte_t alert_level{0};
        byte_t alert_description{0};
        bool server_flight_captured{false};
        byte_vector server_certificate;
        vector<byte_vector> server_certificates;
        uint16_t certificate_verify_scheme{0};
        bool certificate_verify_verified{false};
        bool certificate_entry_extension_present{false};
        bool certificate_status_stapled{false};
    };

    void serve_fake_tls13_client(const ip_address& endpoint, const fake_tls13_client_options& options,
                                 fake_tls13_client_result& result) {
        try {
            tcp_socket socket;
            socket.open();
            if (!socket.connect(endpoint, milliseconds(3000))) {
                return;
            }
            socket.set_receive_timeout(milliseconds(3000));
            const x25519_private_key client_private = x25519::generate_private();
            const x25519_public_key client_public = x25519::public_from_private(client_private);
            const byte_vector client_random(32, 0x42);
            byte_vector extensions;
            {
                const byte_t versions[3] = {0x02, 0x03, 0x04};
                append_extension(extensions, 0x002b, versions, sizeof(versions));
            }
            {
                const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1d};
                append_extension(extensions, 0x000a, groups, sizeof(groups));
            }
            if (!options.server_name.empty()) {
                byte_vector name;
                byte_writer name_writer(name);
                name_writer.write_u8(0);
                name_writer.write_be16(static_cast<uint16_t>(options.server_name.size()));
                name_writer.write_bytes(reinterpret_cast<const byte_t*>(options.server_name.data()),
                                        options.server_name.size());
                byte_vector list;
                byte_writer list_writer(list);
                list_writer.write_be16(static_cast<uint16_t>(name.size()));
                list_writer.write_bytes(name);
                append_extension(extensions, 0x0000, list.data(), list.size());
            }
            const auto encode_schemes = [](const vector<uint16_t>& schemes) {
                byte_vector data;
                byte_writer writer(data);
                writer.write_be16(static_cast<uint16_t>(schemes.size() * 2));
                for (const uint16_t code: schemes) {
                    writer.write_be16(code);
                }
                return data;
            };
            if (options.include_signature_algorithms) {
                const byte_vector algorithms = encode_schemes(options.signature_algorithms);
                append_extension(extensions, extension_signature_algorithms, algorithms.data(), algorithms.size());
            }
            if (options.include_signature_algorithms_cert) {
                const byte_vector algorithms = encode_schemes(options.signature_algorithms_cert);
                append_extension(extensions, extension_signature_algorithms_cert, algorithms.data(), algorithms.size());
            }
            if (options.request_status) {
                const byte_vector status = make_status_request_extension_data();
                append_extension(extensions, extension_status_request, status.data(), status.size());
            }
            {
                byte_vector data;
                byte_writer writer(data);
                writer.write_be16(36);
                writer.write_be16(0x001d);
                writer.write_be16(32);
                writer.write_bytes(client_public);
                append_extension(extensions, 0x0033, data.data(), data.size());
            }
            byte_vector hello_body;
            byte_writer hello_writer(hello_body);
            hello_writer.write_be16(0x0303);
            hello_writer.write_bytes(client_random);
            hello_writer.write_u8(0);
            hello_writer.write_be16(2);
            hello_writer.write_be16(0x1301);
            hello_writer.write_u8(1);
            hello_writer.write_u8(0);
            hello_writer.write_be16(static_cast<uint16_t>(extensions.size()));
            hello_writer.write_bytes(extensions);
            const byte_vector hello = build_handshake_message(1, hello_body.view());
            send_tls_record(socket, 22, hello.view(), 0x0301);
            byte_t record_type = 0;
            byte_vector record_payload;
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 22 ||
                record_payload.size() < 4 || record_payload[0] != 2) {
                return;
            }
            const size_t hello_length = (static_cast<size_t>(record_payload[1]) << 16) |
                                        (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
            if (hello_length + 4 != record_payload.size()) {
                return;
            }
            const_byte_view server_hello_body(record_payload.data() + 4, hello_length);
            const_byte_view server_random{};
            const_byte_view server_extensions{};
            uint16_t cipher = 0;
            uint8_t compression = 0;
            if (!parse_server_hello_body(server_hello_body, server_random, server_extensions, cipher, compression)) {
                return;
            }
            if (cipher != 0x1301 || compression != 0) {
                return;
            }
            const_byte_view key_share{};
            if (!find_extension_value(server_extensions, 0x0033, key_share) || key_share.size() != 4 + 32) {
                return;
            }
            if (static_cast<uint16_t>((key_share[0] << 8) | key_share[1]) != 0x001d ||
                static_cast<uint16_t>((key_share[2] << 8) | key_share[3]) != 32) {
                return;
            }
            x25519_public_key server_public{};
            for (size_t index = 0; index < 32; ++index) {
                server_public[index] = key_share[4 + index];
            }
            tls13_state state;
            state.suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
            state.hash = tls_hash::sha256;
            state.transcript.insert(state.transcript.end(), hello.begin(), hello.end());
            state.transcript.insert(state.transcript.end(), record_payload.begin(), record_payload.end());
            const x25519_public_key shared_array = x25519::exchange(client_private, server_public);
            const byte_vector shared(shared_array.begin(), shared_array.end());
            derive_handshake_secrets(state, shared.view());
            state.server_handshake_read.init(
                    tls_version::tls_1_3, traffic_keys_for(state.suite, state.server_handshake_secret.view()), false);
            state.client_handshake_write.init(
                    tls_version::tls_1_3, traffic_keys_for(state.suite, state.client_handshake_secret.view()), false);
            bool finished_seen = false;
            byte_vector client_cert_context;
            while (!finished_seen) {
                if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                    return;
                }
                tls_content_type inner{};
                const optional<byte_vector> plaintext =
                        state.server_handshake_read.open(static_cast<tls_content_type>(record_type), inner,
                                                         const_byte_view(record_payload.data(), record_payload.size()));
                if (!plaintext || inner != tls_content_type::handshake || plaintext->size() < 4) {
                    return;
                }
                const byte_t message_type = (*plaintext)[0];
                const size_t message_length = (static_cast<size_t>((*plaintext)[1]) << 16) |
                                              (static_cast<size_t>((*plaintext)[2]) << 8) | (*plaintext)[3];
                if (message_length + 4 != plaintext->size()) {
                    return;
                }
                byte_vector certificate_verify_transcript;
                if (message_type == 15) {
                    certificate_verify_transcript = tls_hash_digest(state.hash, state.transcript.view());
                }
                state.transcript.insert(state.transcript.end(), plaintext->begin(), plaintext->end());
                const_byte_view message_body(plaintext->data() + 4, message_length);
                if (message_type == 13) {
                    if (plaintext->size() < 5) {
                        return;
                    }
                    const size_t context_length = (*plaintext)[4];
                    if (plaintext->size() < 5 + context_length) {
                        return;
                    }
                    client_cert_context.assign(plaintext->begin() + 5,
                                               plaintext->begin() + 5 + static_cast<ptrdiff_t>(context_length));
                } else if (message_type == 11) {
                    if (message_body.size() < 4) {
                        return;
                    }
                    size_t offset = 1;
                    const size_t context_length = message_body[0];
                    if (message_body.size() < offset + context_length + 3) {
                        return;
                    }
                    offset += context_length;
                    const size_t list_length = (static_cast<size_t>(message_body[offset]) << 16) |
                                               (static_cast<size_t>(message_body[offset + 1]) << 8) |
                                               message_body[offset + 2];
                    offset += 3;
                    if (offset + list_length != message_body.size()) {
                        return;
                    }
                    const size_t list_end = offset + list_length;
                    while (offset < list_end) {
                        if (offset + 3 > list_end) {
                            return;
                        }
                        const size_t cert_length = (static_cast<size_t>(message_body[offset]) << 16) |
                                                   (static_cast<size_t>(message_body[offset + 1]) << 8) |
                                                   message_body[offset + 2];
                        offset += 3;
                        if (offset + cert_length + 2 > list_end) {
                            return;
                        }
                        byte_vector der(message_body.data() + offset, message_body.data() + offset + cert_length);
                        offset += cert_length;
                        result.server_certificates.push_back(der);
                        if (result.server_certificate.empty()) {
                            result.server_certificate = der;
                        }
                        const size_t extension_length =
                                (static_cast<size_t>(message_body[offset]) << 8) | message_body[offset + 1];
                        offset += 2;
                        if (offset + extension_length > list_end) {
                            return;
                        }
                        if (extension_length != 0) {
                            result.certificate_entry_extension_present = true;
                            const optional<vector<tls_extension>> parsed = tls_parse_extensions(
                                    const_byte_view(message_body.data() + offset, extension_length));
                            if (parsed) {
                                const_byte_view status_value{};
                                if (tls_find_extension(*parsed, extension_status_request, status_value)) {
                                    result.certificate_status_stapled = true;
                                }
                            }
                        }
                        offset += extension_length;
                    }
                } else if (message_type == 15) {
                    if (message_body.size() < 4) {
                        return;
                    }
                    const uint16_t scheme = static_cast<uint16_t>((message_body[0] << 8) | message_body[1]);
                    const size_t signature_length = (static_cast<size_t>(message_body[2]) << 8) | message_body[3];
                    if (message_body.size() < 4 + signature_length || result.server_certificate.empty()) {
                        return;
                    }
                    result.certificate_verify_scheme = scheme;
                    const optional<signature_algorithm> algorithm = signature_from_code(scheme);
                    const optional<x509_cert> server_certificate = x509_cert::parse(
                            const_byte_view(result.server_certificate.data(), result.server_certificate.size()));
                    if (algorithm && server_certificate) {
                        const public_key leaf = server_certificate->subject_public_key();
                        const byte_vector content =
                                make_certificate_verify_content("server", certificate_verify_transcript.view());
                        const const_byte_view signature(message_body.data() + 4, signature_length);
                        result.certificate_verify_verified =
                                leaf.is_valid() && leaf.verify(*algorithm, content.view(), signature);
                    }
                } else if (message_type == 20) {
                    finished_seen = true;
                }
            }
            result.server_flight_captured = true;
            if (options.capture_server_flight_only) {
                return;
            }
            byte_vector sealed;
            if (options.send_certificate_message) {
                byte_vector certificate_body;
                byte_writer certificate_writer(certificate_body);
                certificate_writer.write_u8(static_cast<uint8_t>(client_cert_context.size()));
                certificate_writer.write_bytes(client_cert_context);
                byte_vector certificate_list;
                if (options.include_certificate) {
                    byte_writer list_writer(certificate_list);
                    list_writer.write_be24(static_cast<uint32_t>(options.certificate_der.size()));
                    list_writer.write_bytes(options.certificate_der);
                    list_writer.write_be16(static_cast<uint16_t>(options.certificate_entry_extension.size()));
                    list_writer.write_bytes(options.certificate_entry_extension);
                }
                certificate_writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
                certificate_writer.write_bytes(certificate_list);
                const byte_vector certificate_message = build_handshake_message(11, certificate_body.view());
                state.transcript.insert(state.transcript.end(), certificate_message.begin(), certificate_message.end());
                sealed = state.client_handshake_write.seal(tls_content_type::handshake, certificate_message.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
                result.sent_certificate = true;
            }
            if (options.send_finished && (!options.send_certificate_message || options.include_certificate)) {
                const byte_vector finished_key =
                        tls_hkdf_expand_label(state.hash, state.client_handshake_secret.view(), "finished",
                                              const_byte_view(), tls_hash_size(state.hash));
                const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
                const byte_vector verify_data = tls_hmac(state.hash, finished_key.view(), digest.view());
                const byte_vector finished_message = build_handshake_message(20, verify_data.view());
                sealed = state.client_handshake_write.seal(tls_content_type::handshake, finished_message.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
            }
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                return;
            }
            tls_content_type inner{};
            const optional<byte_vector> alert =
                    state.server_handshake_read.open(static_cast<tls_content_type>(record_type), inner,
                                                     const_byte_view(record_payload.data(), record_payload.size()));
            if (!alert || inner != tls_content_type::alert || alert->size() != 2) {
                return;
            }
            result.received_alert = true;
            result.alert_level = (*alert)[0];
            result.alert_description = (*alert)[1];
        } catch (...) {
        }
    }
    struct fake_tls12_server_options {
        enum class post_mode {
            none,
            empty_handshake_record,
            oversized_handshake_stream
        };
        post_mode mode{post_mode::none};
        bool send_certificate_status{false};
        bool omit_server_ccs{false};
        byte_vector certificate_status_body;
    };

    struct fake_tls12_server_result {
        bool handshake_completed{false};
        byte_vector client_random;
        byte_vector server_random;
        byte_vector master_secret;
    };

    void serve_fake_tls12_server(tcp_socket socket, const fake_tls12_server_options& options,
                                 const byte_vector& certificate_der, const private_key& key,
                                 fake_tls12_server_result& result) {
        try {
            byte_t record_type = 0;
            byte_vector record_payload;
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 22 ||
                record_payload.size() < 4 || record_payload[0] != 1) {
                return;
            }
            const size_t hello_length = (static_cast<size_t>(record_payload[1]) << 16) |
                                        (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
            if (hello_length + 4 != record_payload.size()) {
                return;
            }
            client_hello_info info;
            if (!parse_client_hello_info(const_byte_view(record_payload.data() + 4, hello_length), info)) {
                return;
            }
            bool offered = false;
            for (size_t offset = 0; offset + 1 < info.suites.size(); offset += 2) {
                if (static_cast<uint16_t>((info.suites[offset] << 8) | info.suites[offset + 1]) == 0xC02F) {
                    offered = true;
                    break;
                }
            }
            if (!offered) {
                return;
            }
            byte_vector transcript(record_payload);
            const x25519_private_key server_private = x25519::generate_private();
            const x25519_public_key server_public = x25519::public_from_private(server_private);
            const byte_vector server_random(32, 0x55);
            result.client_random = info.random;
            result.server_random = server_random;
            byte_vector hello_body;
            byte_writer hello_writer(hello_body);
            hello_writer.write_be16(0x0303);
            hello_writer.write_bytes(server_random);
            hello_writer.write_u8(0);
            hello_writer.write_be16(0xC02F);
            hello_writer.write_u8(0);
            hello_writer.write_be16(0);
            const byte_vector server_hello = build_handshake_message(2, hello_body.view());
            transcript.insert(transcript.end(), server_hello.begin(), server_hello.end());
            byte_vector certificate_list;
            byte_writer certificate_list_writer(certificate_list);
            certificate_list_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
            certificate_list_writer.write_bytes(certificate_der);
            byte_vector certificate_body;
            byte_writer certificate_writer(certificate_body);
            certificate_writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
            certificate_writer.write_bytes(certificate_list);
            const byte_vector certificate_message = build_handshake_message(11, certificate_body.view());
            transcript.insert(transcript.end(), certificate_message.begin(), certificate_message.end());
            byte_vector certificate_status_message;
            if (options.send_certificate_status) {
                certificate_status_message = build_handshake_message(22, options.certificate_status_body.view());
                transcript.insert(transcript.end(), certificate_status_message.begin(),
                                  certificate_status_message.end());
            }
            byte_vector params;
            byte_writer params_writer(params);
            params_writer.write_u8(3);
            params_writer.write_be16(0x001d);
            params_writer.write_u8(32);
            params_writer.write_bytes(server_public);
            byte_vector signed_data;
            signed_data.insert(signed_data.end(), info.random.begin(), info.random.end());
            signed_data.insert(signed_data.end(), server_random.begin(), server_random.end());
            signed_data.insert(signed_data.end(), params.begin(), params.end());
            const optional<signature_algorithm> algorithm = signature_from_code(0x0401);
            if (!algorithm) {
                return;
            }
            const byte_vector signature = key.sign(*algorithm, signed_data.view());
            byte_vector key_exchange_body;
            byte_writer key_exchange_writer(key_exchange_body);
            key_exchange_writer.write_bytes(params);
            key_exchange_writer.write_be16(0x0401);
            key_exchange_writer.write_be16(static_cast<uint16_t>(signature.size()));
            key_exchange_writer.write_bytes(signature);
            const byte_vector key_exchange = build_handshake_message(12, key_exchange_body.view());
            transcript.insert(transcript.end(), key_exchange.begin(), key_exchange.end());
            const byte_vector hello_done = build_handshake_message(14, const_byte_view());
            transcript.insert(transcript.end(), hello_done.begin(), hello_done.end());
            send_tls_record(socket, 22, server_hello.view());
            send_tls_record(socket, 22, certificate_message.view());
            if (options.send_certificate_status) {
                send_tls_record(socket, 22, certificate_status_message.view());
            }
            send_tls_record(socket, 22, key_exchange.view());
            send_tls_record(socket, 22, hello_done.view());
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 22 ||
                record_payload.size() < 4 || record_payload[0] != 16) {
                return;
            }
            const size_t exchange_length = (static_cast<size_t>(record_payload[1]) << 16) |
                                           (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
            if (exchange_length + 4 != record_payload.size() || exchange_length < 33 || record_payload[4] != 32) {
                return;
            }
            transcript.insert(transcript.end(), record_payload.begin(), record_payload.end());
            x25519_public_key client_public{};
            for (size_t index = 0; index < 32; ++index) {
                client_public[index] = record_payload[5 + index];
            }
            const x25519_public_key shared_array = x25519::exchange(server_private, client_public);
            const byte_vector pre_master(shared_array.begin(), shared_array.end());
            byte_vector master_seed(info.random);
            master_seed.insert(master_seed.end(), server_random.begin(), server_random.end());
            const byte_vector master =
                    tls12_prf(tls_hash::sha256, pre_master.view(), "master secret", master_seed.view(), 48);
            result.master_secret = master;
            byte_vector expansion_seed(server_random);
            expansion_seed.insert(expansion_seed.end(), info.random.begin(), info.random.end());
            const byte_vector key_block =
                    tls12_prf(tls_hash::sha256, master.view(), "key expansion", expansion_seed.view(), 40);
            tls_traffic_keys client_keys{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(),
                                         byte_vector()};
            tls_traffic_keys server_keys{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(),
                                         byte_vector()};
            client_keys.key.assign(key_block.begin(), key_block.begin() + 16);
            server_keys.key.assign(key_block.begin() + 16, key_block.begin() + 32);
            client_keys.iv.assign(key_block.begin() + 32, key_block.begin() + 36);
            server_keys.iv.assign(key_block.begin() + 36, key_block.begin() + 40);
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 20) {
                return;
            }
            tls_record_layer client_read;
            client_read.init(tls_version::tls_1_2, client_keys, false);
            if (!receive_tls_record(socket, record_type, record_payload) || record_type != 22) {
                return;
            }
            tls_content_type inner{};
            const optional<byte_vector> client_finished = client_read.open(
                    tls_content_type::handshake, inner, const_byte_view(record_payload.data(), record_payload.size()));
            if (!client_finished || inner != tls_content_type::handshake) {
                return;
            }
            transcript.insert(transcript.end(), client_finished->begin(), client_finished->end());
            const byte_t change_cipher_spec = 1;
            if (!options.omit_server_ccs) {
                send_tls_record(socket, 20, const_byte_view(&change_cipher_spec, 1));
            }
            tls_record_layer server_write;
            server_write.init(tls_version::tls_1_2, server_keys, false);
            const byte_vector transcript_digest = tls_hash_digest(tls_hash::sha256, transcript.view());
            const byte_vector server_finished =
                    tls12_prf(tls_hash::sha256, master.view(), "server finished", transcript_digest.view(), 12);
            const byte_vector finished_message = build_handshake_message(20, server_finished.view());
            const byte_vector sealed_finished = server_write.seal(tls_content_type::handshake, finished_message.view());
            if (sealed_finished.empty()) {
                return;
            }
            send_tls_record(socket, 22, sealed_finished.view());
            result.handshake_completed = true;
            if (options.mode == fake_tls12_server_options::post_mode::empty_handshake_record) {
                const byte_vector empty = server_write.seal(tls_content_type::handshake, const_byte_view());
                if (!empty.empty()) {
                    send_tls_record(socket, 22, empty.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::oversized_handshake_stream) {
                byte_vector chunk;
                chunk.reserve(16384);
                chunk.push_back(4);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                while (chunk.size() < 16384) {
                    chunk.push_back(0);
                }
                const byte_vector first = server_write.seal(tls_content_type::handshake, chunk.view());
                if (!first.empty()) {
                    send_tls_record(socket, 22, first.view());
                }
                const byte_vector filler(16384, 0);
                for (int index = 1; index < 257; ++index) {
                    const byte_vector sealed = server_write.seal(tls_content_type::handshake, filler.view());
                    if (sealed.empty()) {
                        break;
                    }
                    send_tls_record(socket, 22, sealed.view());
                }
            }
        } catch (...) {
        }
    }
    struct fake_tls12_client_options {
        vector<uint16_t> signature_algorithms;
        bool include_signature_algorithms_cert{false};
        vector<uint16_t> signature_algorithms_cert;
        bool request_status{false};
    };

    struct fake_tls12_client_result {
        bool received_server_hello{false};
        bool received_certificate{false};
        bool received_key_exchange{false};
        bool certificate_status_seen{false};
        uint16_t cipher{0};
        uint16_t signature_scheme{0};
        byte_vector server_certificate;
        vector<byte_vector> server_certificates;
    };

    void serve_fake_tls12_client_probe(const ip_address& endpoint, const fake_tls12_client_options& options,
                                       fake_tls12_client_result& result) {
        try {
            tcp_socket socket;
            socket.open();
            if (!socket.connect(endpoint, milliseconds(3000))) {
                return;
            }
            socket.set_receive_timeout(milliseconds(3000));
            const auto encode_schemes = [](const vector<uint16_t>& schemes) {
                byte_vector data;
                byte_writer writer(data);
                writer.write_be16(static_cast<uint16_t>(schemes.size() * 2));
                for (const uint16_t code: schemes) {
                    writer.write_be16(code);
                }
                return data;
            };
            byte_vector extensions;
            {
                const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1d};
                append_extension(extensions, 0x000a, groups, sizeof(groups));
            }
            if (!options.signature_algorithms.empty()) {
                const byte_vector algorithms = encode_schemes(options.signature_algorithms);
                append_extension(extensions, extension_signature_algorithms, algorithms.data(), algorithms.size());
            }
            if (options.include_signature_algorithms_cert) {
                const byte_vector algorithms = encode_schemes(options.signature_algorithms_cert);
                append_extension(extensions, extension_signature_algorithms_cert, algorithms.data(), algorithms.size());
            }
            if (options.request_status) {
                const byte_vector status = make_status_request_extension_data();
                append_extension(extensions, extension_status_request, status.data(), status.size());
            }
            byte_vector suites;
            byte_writer suite_writer(suites);
            suite_writer.write_be16(0xC02F);
            suite_writer.write_be16(0xC02B);
            suite_writer.write_be16(0xC030);
            suite_writer.write_be16(0xC02C);
            const byte_vector random(32, 0x42);
            const byte_vector hello = build_client_hello_message(random, byte_vector(), suites, extensions);
            send_tls_record(socket, 22, hello.view(), 0x0301);
            bool done = false;
            while (!done) {
                byte_t record_type = 0;
                byte_vector payload;
                if (!receive_tls_record(socket, record_type, payload)) {
                    return;
                }
                if (record_type != 22 || payload.size() < 4) {
                    return;
                }
                const byte_t message_type = payload[0];
                const size_t message_length =
                        (static_cast<size_t>(payload[1]) << 16) | (static_cast<size_t>(payload[2]) << 8) | payload[3];
                if (message_length + 4 != payload.size()) {
                    return;
                }
                const_byte_view body(payload.data() + 4, message_length);
                if (message_type == 2) {
                    const_byte_view server_random{};
                    const_byte_view server_extensions{};
                    uint16_t cipher = 0;
                    uint8_t compression = 0;
                    if (!parse_server_hello_body(body, server_random, server_extensions, cipher, compression)) {
                        return;
                    }
                    result.cipher = cipher;
                    result.received_server_hello = true;
                } else if (message_type == 11) {
                    if (body.size() < 3) {
                        return;
                    }
                    const size_t list_length =
                            (static_cast<size_t>(body[0]) << 16) | (static_cast<size_t>(body[1]) << 8) | body[2];
                    if (list_length + 3 != body.size()) {
                        return;
                    }
                    size_t offset = 3;
                    while (offset < body.size()) {
                        if (offset + 3 > body.size()) {
                            return;
                        }
                        const size_t cert_length = (static_cast<size_t>(body[offset]) << 16) |
                                                   (static_cast<size_t>(body[offset + 1]) << 8) | body[offset + 2];
                        offset += 3;
                        if (offset + cert_length > body.size()) {
                            return;
                        }
                        byte_vector der(body.data() + offset, body.data() + offset + cert_length);
                        offset += cert_length;
                        result.server_certificates.push_back(der);
                        if (result.server_certificate.empty()) {
                            result.server_certificate = der;
                        }
                    }
                    result.received_certificate = true;
                } else if (message_type == 22) {
                    result.certificate_status_seen = true;
                } else if (message_type == 12) {
                    if (body.size() < 4) {
                        return;
                    }
                    size_t offset = 0;
                    const uint8_t curve_type = body[offset++];
                    offset += 2;
                    if (curve_type != 3 || offset >= body.size()) {
                        return;
                    }
                    const uint8_t public_length = body[offset++];
                    if (offset + public_length + 4 > body.size()) {
                        return;
                    }
                    offset += public_length;
                    result.signature_scheme = static_cast<uint16_t>((body[offset] << 8) | body[offset + 1]);
                    result.received_key_exchange = true;
                } else if (message_type == 14) {
                    done = true;
                }
            }
        } catch (...) {
        }
    }
} // namespace


TEST(TlsResidualTest, ExtensionParserRejectsDuplicatesAndTruncation) {
    const byte_t valid[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x2b, 0x00, 0x00};
    const optional<vector<tls_extension>> parsed = tls_parse_extensions(const_byte_view(valid, sizeof(valid)));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->size(), 2u);

    const byte_t duplicate[8] = {0x00, 0x2b, 0x00, 0x00, 0x00, 0x2b, 0x00, 0x00};
    EXPECT_FALSE(tls_parse_extensions(const_byte_view(duplicate, sizeof(duplicate))).has_value());

    const byte_t truncated[6] = {0x00, 0x2b, 0x00, 0x04, 0x01, 0x02};
    EXPECT_FALSE(tls_parse_extensions(const_byte_view(truncated, sizeof(truncated))).has_value());

    const_byte_view value{};
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(tls_find_extension(*parsed, 0x002b, value));
    EXPECT_TRUE(value.empty());
    EXPECT_FALSE(tls_find_extension(*parsed, 0x0033, value));
}

TEST(TlsResidualTest, TicketAgeRoundTripAndWindow) {
    const uint32_t age_add = 0xFFFFF000U;
    EXPECT_EQ(tls_obfuscated_ticket_age(age_add, -1), age_add);
    const uint32_t obfuscated = tls_obfuscated_ticket_age(age_add, 1500);
    EXPECT_EQ(obfuscated, static_cast<uint32_t>(age_add + 1500U));
    EXPECT_TRUE(tls_ticket_age_valid(obfuscated, age_add, 1500, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, 1500 + 120000, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, -5, 60000));
    const uint32_t wrapped = tls_obfuscated_ticket_age(0xFFFFFF00U, 512);
    EXPECT_TRUE(tls_ticket_age_valid(wrapped, 0xFFFFFF00U, 512, 1000));
}

TEST(TlsResidualTest, SessionCarriesAgeAddAndClientCertificateFingerprint) {
    const optional<tls_session> session =
            make_session(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, 0x12345678U, true);
    ASSERT_TRUE(session.has_value());
    EXPECT_EQ(session->age_add(), 0x12345678U);
    ASSERT_EQ(session->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(session->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector serialized = session->serialize();
    const optional<tls_session> restored =
            tls_session::deserialize(const_byte_view(serialized.data(), serialized.size()));
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->age_add(), 0x12345678U);
    ASSERT_EQ(restored->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(restored->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector secret = byte_vector(32, 0x33);
    const byte_vector invalid_fingerprint = byte_vector(17, 0x44);
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                     system_clock::now(), seconds(60), false, 0,
                                     const_byte_view(invalid_fingerprint.data(), invalid_fingerprint.size()))
                         .has_value());
}

TEST(TlsResidualTest, SessionCacheOwnsAndReleasesSessions) {
    ssl_session_cache cache;
    for (int index = 0; index < 40; ++index) {
        cache.store("example.com", ports(443), make_shared<tls_session>(*make_session()));
    }
    const auto stats = cache.get_stats();
    EXPECT_EQ(stats.stored, 40u);
    EXPECT_EQ(stats.evicted, 8u);
    {
        const shared_ptr<tls_session> handle = cache.acquire("example.com", ports(443));
        EXPECT_TRUE(static_cast<bool>(handle));
    }
    cache.clear();
    EXPECT_EQ(cache.acquire("example.com", ports(443)), nullptr);
}

TEST(TlsResidualTest, SessionCachePurgesExpiredEntries) {
    ssl_session_cache cache;
    const byte_vector secret = byte_vector(32, 0x11);
    const optional<tls_session> expired =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                const_byte_view(), const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                system_clock::now() - time_cast<system_clock::duration>(seconds(120)), seconds(60));
    ASSERT_TRUE(expired.has_value());
    cache.store("example.com", ports(443), make_shared<tls_session>(*expired));
    EXPECT_EQ(cache.get_stats().expired, 0u);

    cache.store("example.com", ports(443), make_shared<tls_session>(*make_session()));
    EXPECT_EQ(cache.get_stats().expired, 1u);
    const shared_ptr<tls_session> acquired = cache.acquire("example.com", ports(443));
    ASSERT_NE(acquired, nullptr);
    EXPECT_EQ(cache.acquire("example.com", ports(443)), nullptr);
}

TEST(TlsResidualTest, AcceptorUsesSniManagerToSelectContext) {
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    default_context.set_alpn_protos({"http/1.1"});

    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    special_context.set_alpn_protos({"h3"});

    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    sni->set_default_context(default_context.share());

    ssl_acceptor acceptor;
    acceptor.set_ssl_context(move(default_context));
    acceptor.set_sni_manager(sni);
    EXPECT_TRUE(acceptor.has_sni_manager());
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());

    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            try {
                auto completed = acceptor.accept_ssl_nonblock();
                if (!completed) {
                    this_thread::sleep_for(milliseconds(5));
                    continue;
                }
                char buffer[8];
                (void) completed->receive({buffer, sizeof(buffer)});
                completed->close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"http/1.1", "h3"});
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "special.example");
        EXPECT_EQ(client.get_alpn_negotiated(), "h3");
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "unknown.example");
        EXPECT_EQ(client.get_alpn_negotiated(), "http/1.1");
        client.close();
    }
    stop.store(true);
    server_thread.join();
    acceptor.clear_sni_manager();
    EXPECT_FALSE(acceptor.has_sni_manager());
}

TEST(TlsResidualTest, ClientSocketVerifiesReferenceIdentitySeparatelyFromSni) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(certificate, key));
    reactor io;
    ssl_server server(ports(0u), io, 4);
    server.set_ssl_context(move(context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::loopback(server.port());
    ssl_context trust(ssl_method::tls_client);
    ASSERT_TRUE(trust.load_verify_locations(certificate, path{}));
    ssl_socket wrong;
    wrong.open();
    ASSERT_TRUE(wrong.connect(endpoint, milliseconds(1000)));
    EXPECT_THROW(wrong.init_client_ssl(trust, "wrong.example", nullptr, milliseconds(1500), "localhost"),
                 ssl_exception);
    EXPECT_FALSE(wrong.is_open());
    ssl_socket correct;
    correct.open();
    ASSERT_TRUE(correct.connect(endpoint, milliseconds(1000)));
    EXPECT_NO_THROW(correct.init_client_ssl(trust, "127.0.0.1", nullptr, milliseconds(1500)));
    server.stop();
}

TEST(TlsResidualTest, PlainTunnelUsesOriginContextWithoutOverridingPolicy) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(certificate, key));
    reactor server_io;
    ssl_server server(ports(0u), server_io, 2);
    server.set_ssl_context(move(context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    reactor client_io;
    tcp_client client(client_io);
    ssl_context origin(ssl_method::tls_client);
    ASSERT_TRUE(origin.load_verify_locations(certificate, path{}));
    origin.set_max_version(tls_version::tls_1_2);
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.upgrade_to_ssl_for_origin(origin.clone(), "localhost"));
    EXPECT_EQ(static_cast<ssl_socket&>(client.socket()).get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    client.disconnect();
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    EXPECT_FALSE(client.upgrade_to_ssl_for_origin(origin.clone(), "unrelated.example"));
    EXPECT_FALSE(client.is_connected());
    server.stop();
}

TEST(TlsResidualTest, Tls13OnlyListenerRejectsTls12AndAcceptsTls13) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(certificate, key));
    server_context.set_min_version(tls_version::tls_1_3);
    reactor io;
    ssl_server server(ports(0u), io, 2);
    server.set_ssl_context(move(server_context));
    server.set_client_handler([](unique_ptr<tcp_socket>) {});
    ASSERT_TRUE(server.start());
    const auto endpoint = ip_address::loopback(server.port());
    ssl_context tls12(ssl_method::tls_client);
    tls12.set_verify_mode(ssl_verify::none);
    tls12.set_max_version(tls_version::tls_1_2);
    ssl_socket legacy;
    legacy.open();
    ASSERT_TRUE(legacy.connect(endpoint, milliseconds(1000)));
    EXPECT_THROW(legacy.init_client_ssl(tls12, "localhost", nullptr, milliseconds(1500)), ssl_exception);
    ssl_context tls13(ssl_method::tls_client);
    tls13.set_verify_mode(ssl_verify::none);
    tls13.set_min_version(tls_version::tls_1_3);
    ssl_socket current;
    current.open();
    ASSERT_TRUE(current.connect(endpoint, milliseconds(1000)));
    ASSERT_NO_THROW(current.init_client_ssl(tls13, "localhost", nullptr, milliseconds(1500)));
    EXPECT_EQ(current.get_ssl_stream().protocol_version(), tls_version::tls_1_3);
    server.stop();
}

TEST(TlsResidualTest, AuthenticatedTls13CloseIsReportedAsEof) {
    path certificate;
    path key;
    ASSERT_TRUE(test::resolve_test_certificate(certificate, key));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(certificate, key));
    reactor io;
    ssl_server server(ports(0u), io, 2);
    server.set_ssl_context(move(server_context));
    server.set_client_handler([](unique_ptr<tcp_socket> socket) {
        socket->send_all(memory_view<const char>("ok", 2));
        static_cast<ssl_socket&>(*socket).get_ssl_stream().shutdown();
        socket->close();
    });
    ASSERT_TRUE(server.start());
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    ssl_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(ip_address::loopback(server.port()), milliseconds(1000)));
    ASSERT_NO_THROW(socket.init_client_ssl(client_context, "localhost", nullptr, milliseconds(1500)));
    char data[16];
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 2);
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 0);
    EXPECT_EQ(socket.receive(memory_view<char>(data, sizeof(data))), 0);
    server.stop();
}

TEST(TlsResidualTest, TlsClientDeadlineClosesAnUnresponsivePeer) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const auto endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(1000)));
    auto peer = acceptor.accept();
    ASSERT_TRUE(peer.is_open());
    ssl_context context(ssl_method::tls_client);
    const auto start = steady_clock::now();
    EXPECT_THROW(client.init_client_ssl(context, "localhost", nullptr, milliseconds(100)), ssl_exception);
    EXPECT_FALSE(client.is_open());
    EXPECT_LT(time_cast<milliseconds>(steady_clock::now() - start).count(), 1000);
}

TEST(TlsResidualTest, Tls13MutualAuthTicketBindsClientCertificate) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.require_client_certificate();
    server_context.enable_session_reuse(true);

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));
    client_context.enable_session_reuse(true);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            EXPECT_TRUE(session->resumable());
            exported = session;
        }
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.init_client_ssl(client_context, "localhost", exported);
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls12MutualAuthSessionIsNotResumed) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.require_client_certificate();

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            exported = session;
        }
        client.close();
    }

    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.init_client_ssl(client_context, "localhost", exported);
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    stop.store(true);
    server_thread.join();
}


TEST(TlsResidualTest, Tls13TicketIssuedWithoutClientCertificateFallsBackToFullHandshake) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.enable_session_reuse(true);

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<int> served{0};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
                served.fetch_add(1);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                socket.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(client_context.load_certificate(server_cert, server_key));
    client_context.enable_session_reuse(true);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost");
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        EXPECT_NE(session, nullptr);
        if (session != nullptr) {
            exported = session;
        }
        client.close();
    }

    server_context.require_client_certificate();

    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost", exported);
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    if (exported != nullptr) {
    }
    stop.store(true);
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}


TEST(TlsResidualTest, Tls13ServerRejectsEarlyDataExtension) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<bool> failed{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto client = acceptor.accept_nonblock();
            if (!client) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*client));
                socket.init_server_ssl(server_context);
            } catch (...) {
                failed.store(true);
            }
        }
    });

    byte_vector extensions;
    {
        const byte_t data[3] = {0x02, 0x03, 0x04};
        append_extension(extensions, 0x002b, data, sizeof(data));
    }
    {
        const byte_t data[2] = {0x00, 0x1d};
        append_extension(extensions, 0x001d, data, sizeof(data));
    }
    {
        const byte_vector key_share = byte_vector(32, 0x55);
        append_extension(extensions, 0x0033, key_share.data(), key_share.size());
    }
    {
        const byte_t data[4] = {0x00, 0x00, 0x00, 0x00};
        append_extension(extensions, 0x002a, data, sizeof(data));
    }

    byte_vector body;
    const byte_t version[2] = {0x03, 0x03};
    body.insert(body.end(), version, version + 2);
    const byte_vector random = byte_vector(32, 0x42);
    body.insert(body.end(), random.begin(), random.end());
    body.push_back(0);
    body.push_back(0x00);
    body.push_back(0x02);
    body.push_back(0x13);
    body.push_back(0x01);
    body.push_back(0x01);
    body.push_back(0x00);
    body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
    body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
    body.insert(body.end(), extensions.begin(), extensions.end());
    byte_vector handshake;
    handshake.push_back(1);
    handshake.push_back(0);
    handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
    handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
    handshake.insert(handshake.end(), body.begin(), body.end());
    byte_vector record;
    record.push_back(22);
    record.push_back(0x03);
    record.push_back(0x01);
    record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
    record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
    record.insert(record.end(), handshake.begin(), handshake.end());

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
    for (int attempt = 0; attempt < 200 && !failed.load(); ++attempt) {
        this_thread::sleep_for(milliseconds(10));
    }
    client.close();
    stop.store(true);
    server_thread.join();
    EXPECT_TRUE(failed.load());
}

TEST(TlsResidualTest, Tls13ServerEmitsHelloRetryRequestWithoutKeyShare) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));

    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            try {
                ssl_socket socket(move(*pending));
                socket.set_nonblocking(false);
                socket.init_server_ssl(server_context);
            } catch (...) {
            }
        }
    });

    tcp_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    const byte_vector hello = make_client_hello_without_key_share();
    client.send_all({reinterpret_cast<const char*>(hello.data()), hello.size()});

    byte_vector record;
    ASSERT_TRUE(receive_record(client, record));
    ASSERT_GE(record.size(), 9u);
    EXPECT_EQ(record[0], 22);
    EXPECT_EQ(record[5], 2);
    const_byte_view body(record.data() + 9, record.size() - 9);
    const_byte_view random{};
    const_byte_view extensions{};
    uint16_t cipher = 0;
    uint8_t compression = 0;
    ASSERT_TRUE(parse_server_hello_body(body, random, extensions, cipher, compression));
    ASSERT_EQ(random.size(), 32u);
    EXPECT_EQ(memcmp(random.data(), hello_retry_random_bytes, 32), 0);
    EXPECT_EQ(cipher, 0x1301);
    EXPECT_EQ(compression, 0);
    const_byte_view key_share{};
    ASSERT_TRUE(find_extension_value(extensions, 0x0033, key_share));
    ASSERT_EQ(key_share.size(), 2u);
    EXPECT_EQ(key_share[0], 0x00);
    EXPECT_EQ(key_share[1], 0x1d);
    const_byte_view cookie{};
    ASSERT_TRUE(find_extension_value(extensions, 0x002c, cookie));
    EXPECT_FALSE(cookie.empty());
    client.close();
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientAnswersHelloRetryRequest) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    const byte_vector cookie = text_bytes("hrr-cookie-value");
    bool cookie_echoed = false;
    bool key_share_resent = false;
    bool fields_preserved = false;

    atomic<bool> stop{false};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(5));
                continue;
            }
            tcp_socket client = move(*pending);
            client.set_nonblocking(false);
            try {
                byte_vector first_record;
                if (!receive_record(client, first_record) || first_record.size() < 9) {
                    return;
                }
                const_byte_view first_body(first_record.data() + 9, first_record.size() - 9);
                client_hello_info first;
                if (!parse_client_hello_info(first_body, first)) {
                    return;
                }
                byte_vector hrr_body;
                hrr_body.push_back(0x03);
                hrr_body.push_back(0x03);
                hrr_body.insert(hrr_body.end(), hello_retry_random_bytes,
                                hello_retry_random_bytes + sizeof(hello_retry_random_bytes));
                hrr_body.push_back(static_cast<byte_t>(first.session_id.size()));
                hrr_body.insert(hrr_body.end(), first.session_id.begin(), first.session_id.end());
                hrr_body.push_back(first.suites.empty() ? 0x13 : first.suites[0]);
                hrr_body.push_back(first.suites.size() < 2 ? 0x01 : first.suites[1]);
                hrr_body.push_back(0);
                byte_vector extensions;
                const byte_t versions[2] = {0x03, 0x04};
                append_extension(extensions, 0x002b, versions, sizeof(versions));
                const byte_t group[2] = {0x00, 0x1d};
                append_extension(extensions, 0x0033, group, sizeof(group));
                append_extension(extensions, 0x002c, cookie.data(), cookie.size());
                hrr_body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
                hrr_body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
                hrr_body.insert(hrr_body.end(), extensions.begin(), extensions.end());

                byte_vector hrr_message;
                hrr_message.push_back(2);
                hrr_message.push_back(static_cast<byte_t>((hrr_body.size() >> 16) & 0xFF));
                hrr_message.push_back(static_cast<byte_t>((hrr_body.size() >> 8) & 0xFF));
                hrr_message.push_back(static_cast<byte_t>(hrr_body.size() & 0xFF));
                hrr_message.insert(hrr_message.end(), hrr_body.begin(), hrr_body.end());
                byte_vector hrr_record;
                hrr_record.push_back(22);
                hrr_record.push_back(0x03);
                hrr_record.push_back(0x03);
                hrr_record.push_back(static_cast<byte_t>((hrr_message.size() >> 8) & 0xFF));
                hrr_record.push_back(static_cast<byte_t>(hrr_message.size() & 0xFF));
                hrr_record.insert(hrr_record.end(), hrr_message.begin(), hrr_message.end());
                client.send_all({reinterpret_cast<const char*>(hrr_record.data()), hrr_record.size()});

                byte_vector second_record;
                if (!receive_record(client, second_record) || second_record.size() < 9) {
                    return;
                }
                const_byte_view second_body(second_record.data() + 9, second_record.size() - 9);
                client_hello_info second;
                if (!parse_client_hello_info(second_body, second)) {
                    return;
                }
                fields_preserved =
                        first.random.size() == second.random.size() &&
                        memcmp(first.random.data(), second.random.data(), first.random.size()) == 0 &&
                        first.session_id.size() == second.session_id.size() &&
                        memcmp(first.session_id.data(), second.session_id.data(), first.session_id.size()) == 0 &&
                        first.suites.size() == second.suites.size() &&
                        memcmp(first.suites.data(), second.suites.data(), first.suites.size()) == 0;
                const_byte_view extensions_view(second.extensions.data(), second.extensions.size());
                const_byte_view echoed{};
                cookie_echoed = find_extension_value(extensions_view, 0x002c, echoed) &&
                                echoed.size() == cookie.size() &&
                                memcmp(echoed.data(), cookie.data(), cookie.size()) == 0;
                const_byte_view share{};
                key_share_resent = find_extension_value(extensions_view, 0x0033, share) && share.size() >= 6 &&
                                   share[2] == 0x00 && share[3] == 0x1d;
                client.close();
            } catch (...) {
            }
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    EXPECT_THROW(client.init_client_ssl(client_context, "localhost"), ssl_exception);
    client.close();
    stop.store(true);
    server_thread.join();
    EXPECT_TRUE(cookie_echoed);
    EXPECT_TRUE(key_share_resent);
    EXPECT_TRUE(fields_preserved);
}

TEST(TlsResidualTest, Tls12ClientRejectsServerHelloWithoutUncompressedPointFormats) {
    struct point_format_case {
        const char* name;
        byte_t formats[2];
        bool rejected;
    };
    const point_format_case cases[] = {{"compressed_only", {1, 1}, true}, {"uncompressed", {1, 0}, false}};
    for (const point_format_case& item: cases) {
        SCOPED_TRACE(item.name);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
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
                byte_vector hello;
                if (!receive_record(client, hello)) {
                    return;
                }
                byte_vector body;
                const byte_t version[2] = {0x03, 0x03};
                body.insert(body.end(), version, version + 2);
                const byte_vector random = byte_vector(32, 0x33);
                body.insert(body.end(), random.begin(), random.end());
                body.push_back(0x00);
                const byte_t cipher[2] = {0xC0, 0x2F};
                body.insert(body.end(), cipher, cipher + 2);
                body.push_back(0x00);
                byte_vector extensions;
                append_extension(extensions, 0x000B, item.formats, sizeof(item.formats));
                body.push_back(static_cast<byte_t>((extensions.size() >> 8) & 0xFF));
                body.push_back(static_cast<byte_t>(extensions.size() & 0xFF));
                body.insert(body.end(), extensions.begin(), extensions.end());

                byte_vector handshake;
                handshake.push_back(2);
                handshake.push_back(static_cast<byte_t>((body.size() >> 16) & 0xFF));
                handshake.push_back(static_cast<byte_t>((body.size() >> 8) & 0xFF));
                handshake.push_back(static_cast<byte_t>(body.size() & 0xFF));
                handshake.insert(handshake.end(), body.begin(), body.end());

                byte_vector record;
                record.push_back(static_cast<byte_t>(tls_content_type::handshake));
                record.push_back(0x03);
                record.push_back(0x03);
                record.push_back(static_cast<byte_t>((handshake.size() >> 8) & 0xFF));
                record.push_back(static_cast<byte_t>(handshake.size() & 0xFF));
                record.insert(record.end(), handshake.begin(), handshake.end());
                client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                this_thread::sleep_for(milliseconds(100));
                client.close();
                return;
            }
        });

        ssl_context context(ssl_method::tls_client);
        context.set_max_version(tls_version::tls_1_2);
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
        ssl_stream stream(context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        const bool established = stream.connect();
        const string error = stream.last_error();
        stop.store(true);
        server_thread.join();
        EXPECT_FALSE(established);
        if (item.rejected) {
            EXPECT_NE(error.find("ec_point_formats"), string::npos) << error.data();
        } else {
            EXPECT_EQ(error.find("ec_point_formats"), string::npos) << error.data();
        }
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsEmptyPostHandshakeHandshakeRecord) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.mode = fake_tls12_server_options::post_mode::empty_handshake_record;
    fake_tls12_server_result result;
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls12_server(move(client), options, certificate_der, key, result);
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    ASSERT_TRUE(stream.connect());
    char buffer[8];
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(stream.last_error().find("empty handshake record"), string::npos) << stream.last_error().data();
    server_thread.join();
    EXPECT_TRUE(result.handshake_completed);
}

TEST(TlsResidualTest, Tls12ClientRejectsOversizedPostHandshakeHandshakeBuffer) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.mode = fake_tls12_server_options::post_mode::oversized_handshake_stream;
    fake_tls12_server_result result;
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls12_server(move(client), options, certificate_der, key, result);
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    ASSERT_TRUE(stream.connect());
    char buffer[8];
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(stream.last_error().find("handshake buffer limit exceeded"), string::npos) << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientRejectsEmptyServerCertificateList) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        byte_t record_type = 0;
        byte_vector payload;
        if (!receive_tls_record(client, record_type, payload)) {
            return;
        }
        byte_vector extensions;
        byte_vector hello_body;
        byte_writer hello_writer(hello_body);
        hello_writer.write_be16(0x0303);
        const byte_vector random(32, 0x44);
        hello_writer.write_bytes(random);
        hello_writer.write_u8(0);
        hello_writer.write_be16(0xC02F);
        hello_writer.write_u8(0);
        hello_writer.write_be16(static_cast<uint16_t>(extensions.size()));
        hello_writer.write_bytes(extensions);
        const byte_vector hello = build_handshake_message(2, hello_body.view());
        const byte_t empty_list[3] = {0, 0, 0};
        const byte_vector certificate = build_handshake_message(11, const_byte_view(empty_list, 3));
        send_tls_record(client, 22, hello.view());
        send_tls_record(client, 22, certificate.view());
        this_thread::sleep_for(milliseconds(100));
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("certificate list is empty"), string::npos) << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientRejectsTls12DowngradeSentinel) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> alert_received{false};
    atomic<int> alert_description{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        byte_t record_type = 0;
        byte_vector payload;
        if (!receive_tls_record(client, record_type, payload)) {
            return;
        }
        byte_vector random(32, 0x11);
        for (size_t index = 0; index < sizeof(tls12_downgrade_sentinel); ++index) {
            random[random.size() - sizeof(tls12_downgrade_sentinel) + index] = tls12_downgrade_sentinel[index];
        }
        byte_vector hello_body;
        byte_writer hello_writer(hello_body);
        hello_writer.write_be16(0x0303);
        hello_writer.write_bytes(random);
        hello_writer.write_u8(0);
        hello_writer.write_be16(0xC02F);
        hello_writer.write_u8(0);
        hello_writer.write_be16(0);
        const byte_vector hello = build_handshake_message(2, hello_body.view());
        send_tls_record(client, 22, hello.view());
        client.set_receive_timeout(milliseconds(2000));
        byte_t alert_type = 0;
        byte_vector alert_payload;
        if (receive_tls_record(client, alert_type, alert_payload) && alert_type == 21 && alert_payload.size() == 2) {
            alert_received.store(true);
            alert_description.store(alert_payload[1]);
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("downgrade sentinel"), string::npos) << stream.last_error().data();
    server_thread.join();
    EXPECT_TRUE(alert_received.load());
    EXPECT_EQ(alert_description.load(), static_cast<int>(tls_alert::illegal_parameter));
}

TEST(TlsResidualTest, Tls12ServerEmitsDowngradeSentinelWhenTls13Enabled) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    (void) certificate_der;
    (void) key;
    struct sentinel_case {
        bool tls13_enabled;
        bool expect_sentinel;
    };
    const sentinel_case cases[] = {{true, true}, {false, false}};
    for (const sentinel_case& item: cases) {
        SCOPED_TRACE(item.tls13_enabled);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        if (!item.tls13_enabled) {
            server_context.set_max_version(tls_version::tls_1_2);
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(1500));
            } catch (...) {
            }
        });
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        byte_vector suites;
        byte_writer suite_writer(suites);
        suite_writer.write_be16(0xC02F);
        const byte_vector random(32, 0x33);
        const byte_vector hello = build_client_hello_message(random, byte_vector(), suites, byte_vector());
        send_tls_record(client, 22, hello.view(), 0x0301);
        byte_t record_type = 0;
        byte_vector payload;
        ASSERT_TRUE(receive_tls_record(client, record_type, payload));
        ASSERT_EQ(record_type, 22);
        ASSERT_GE(payload.size(), 4u);
        ASSERT_EQ(payload[0], 2);
        const size_t hello_length =
                (static_cast<size_t>(payload[1]) << 16) | (static_cast<size_t>(payload[2]) << 8) | payload[3];
        ASSERT_EQ(hello_length + 4, payload.size());
        const_byte_view server_random{};
        const_byte_view extensions{};
        uint16_t cipher = 0;
        uint8_t compression = 0;
        ASSERT_TRUE(parse_server_hello_body(const_byte_view(payload.data() + 4, hello_length), server_random,
                                            extensions, cipher, compression));
        ASSERT_EQ(server_random.size(), 32u);
        const bool has_sentinel = has_tls12_downgrade_sentinel(server_random);
        EXPECT_EQ(has_sentinel, item.expect_sentinel);
        client.close();
        server_thread.join();
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsUnrequestedEncryptedExtensions) {
    const uint16_t extension_types[] = {0x0034, 0x0022, 0x003A};
    for (const uint16_t type: extension_types) {
        SCOPED_TRACE(type);
        fake_tls13_partial_options options;
        const byte_t dummy = 0;
        append_extension(options.ee_extensions, type, &dummy, 0);
        fake_tls13_partial_server server(options);
        ASSERT_TRUE(server.valid());
        server.start();
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find("unrequested extension"), string::npos) << stream.last_error().data();
        server.finish();
        EXPECT_TRUE(server.result().handshake_started);
        EXPECT_TRUE(server.result().received_alert);
        EXPECT_EQ(static_cast<int>(server.result().alert_description),
                  static_cast<int>(tls_alert::unsupported_extension));
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsUnofferedAlpnInEncryptedExtensions) {
    fake_tls13_partial_options options;
    byte_vector alpn_value;
    byte_writer alpn_writer(alpn_value);
    alpn_writer.write_be16(5);
    alpn_writer.write_u8(4);
    const char protocol[] = "evil";
    alpn_writer.write_bytes(reinterpret_cast<const byte_t*>(protocol), 4);
    append_extension(options.ee_extensions, 0x0010, alpn_value.data(), alpn_value.size());
    fake_tls13_partial_server server(options);
    ASSERT_TRUE(server.valid());
    server.start();
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"http/1.1"});
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("ALPN"), string::npos) << stream.last_error().data();
    server.finish();
    EXPECT_TRUE(server.result().received_alert);
    EXPECT_EQ(static_cast<int>(server.result().alert_description),
              static_cast<int>(tls_alert::no_application_protocol));
}

TEST(TlsResidualTest, Tls12ClientRejectsUnofferedAlpnInServerHello) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> alert_received{false};
    atomic<int> alert_description{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        byte_t record_type = 0;
        byte_vector payload;
        if (!receive_tls_record(client, record_type, payload)) {
            return;
        }
        byte_vector extensions;
        byte_vector alpn_value;
        byte_writer alpn_writer(alpn_value);
        alpn_writer.write_be16(5);
        alpn_writer.write_u8(4);
        alpn_writer.write_bytes(reinterpret_cast<const byte_t*>("evil"), 4);
        append_extension(extensions, 0x0010, alpn_value.data(), alpn_value.size());
        byte_vector hello_body;
        byte_writer hello_writer(hello_body);
        hello_writer.write_be16(0x0303);
        const byte_vector random(32, 0x44);
        hello_writer.write_bytes(random);
        hello_writer.write_u8(0);
        hello_writer.write_be16(0xC02F);
        hello_writer.write_u8(0);
        hello_writer.write_be16(static_cast<uint16_t>(extensions.size()));
        hello_writer.write_bytes(extensions);
        const byte_vector hello = build_handshake_message(2, hello_body.view());
        send_tls_record(client, 22, hello.view());
        client.set_receive_timeout(milliseconds(2000));
        byte_t alert_type = 0;
        byte_vector alert_payload;
        if (receive_tls_record(client, alert_type, alert_payload) && alert_type == 21 && alert_payload.size() == 2) {
            alert_received.store(true);
            alert_description.store(alert_payload[1]);
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"http/1.1"});
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("ALPN"), string::npos) << stream.last_error().data();
    server_thread.join();
    EXPECT_TRUE(alert_received.load());
    EXPECT_EQ(alert_description.load(), static_cast<int>(tls_alert::no_application_protocol));
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedCertificateAuthorities) {
    struct authority_case {
        const char* name;
        byte_vector data;
    };
    const authority_case cases[] = {{"empty_vector", byte_vector{0x00, 0x00}},
                                    {"short_vector", byte_vector{0x00, 0x02, 0x00, 0x01}},
                                    {"trailing_byte", byte_vector{0x00, 0x03, 0x00, 0x01, 0x2A, 0x00}},
                                    {"truncated_name", byte_vector{0x00, 0x03, 0x00, 0x05, 0x01}}};
    for (const authority_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.send_certificate_request = true;
        const byte_t algorithms[6] = {0x00, 0x04, 0x04, 0x03, 0x08, 0x07};
        append_extension(options.certificate_request_extensions, 0x000D, algorithms, sizeof(algorithms));
        append_extension(options.certificate_request_extensions, 0x002F, item.data.data(), item.data.size());
        fake_tls13_partial_server server(options);
        ASSERT_TRUE(server.valid());
        server.start();
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find("certificate_authorities"), string::npos) << stream.last_error().data();
        server.finish();
        EXPECT_TRUE(server.result().received_alert);
        EXPECT_EQ(static_cast<int>(server.result().alert_description), static_cast<int>(tls_alert::illegal_parameter));
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedOidFilters) {
    fake_tls13_partial_options options;
    options.send_certificate_request = true;
    const byte_t algorithms[6] = {0x00, 0x04, 0x04, 0x03, 0x08, 0x07};
    append_extension(options.certificate_request_extensions, 0x000D, algorithms, sizeof(algorithms));
    const byte_t filters[4] = {0x00, 0x02, 0x00, 0x00};
    append_extension(options.certificate_request_extensions, 0x0030, filters, sizeof(filters));
    fake_tls13_partial_server server(options);
    ASSERT_TRUE(server.valid());
    server.start();
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("oid_filters"), string::npos) << stream.last_error().data();
    server.finish();
    EXPECT_TRUE(server.result().received_alert);
}

TEST(TlsResidualTest, CertificateRequestExtensionValidatorsRequireStrictSyntax) {
    const byte_t valid_authorities[] = {0x00, 0x03, 0x00, 0x01, 0x2A};
    EXPECT_TRUE(validate_certificate_authorities(const_byte_view(valid_authorities, sizeof(valid_authorities))));
    EXPECT_FALSE(validate_certificate_authorities(const_byte_view()));
    const byte_t empty_authorities[] = {0x00, 0x00};
    EXPECT_FALSE(validate_certificate_authorities(const_byte_view(empty_authorities, sizeof(empty_authorities))));
    const byte_t short_authorities[] = {0x00, 0x02, 0x00, 0x01};
    EXPECT_FALSE(validate_certificate_authorities(const_byte_view(short_authorities, sizeof(short_authorities))));
    const byte_t trailing_authorities[] = {0x00, 0x03, 0x00, 0x01, 0x2A, 0x00};
    EXPECT_FALSE(validate_certificate_authorities(const_byte_view(trailing_authorities, sizeof(trailing_authorities))));
    const byte_t zero_name[] = {0x00, 0x03, 0x00, 0x00, 0x00};
    EXPECT_FALSE(validate_certificate_authorities(const_byte_view(zero_name, sizeof(zero_name))));
    const byte_t empty_filters[] = {0x00, 0x00};
    EXPECT_TRUE(validate_oid_filters(const_byte_view(empty_filters, sizeof(empty_filters))));
    const byte_t valid_filters[] = {0x00, 0x04, 0x01, 0x2A, 0x00, 0x00};
    EXPECT_TRUE(validate_oid_filters(const_byte_view(valid_filters, sizeof(valid_filters))));
    const byte_t trailing_filters[] = {0x00, 0x04, 0x01, 0x2A, 0x00, 0x00, 0x00};
    EXPECT_FALSE(validate_oid_filters(const_byte_view(trailing_filters, sizeof(trailing_filters))));
    const byte_t zero_oid[] = {0x00, 0x03, 0x00, 0x00, 0x00};
    EXPECT_FALSE(validate_oid_filters(const_byte_view(zero_oid, sizeof(zero_oid))));
}

TEST(TlsResidualTest, Tls13ServerRequiresClientAuthentication) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    (void) key;
    struct client_case {
        const char* name;
        bool send_certificate_message;
        bool include_certificate;
        byte_vector extension;
        int expected_alert;
    };
    const client_case cases[] = {{"missing_certificate_message", false, false, byte_vector(), 116},
                                 {"empty_certificate_list", true, false, byte_vector(), 116},
                                 {"certificate_without_certificate_verify", true, true, byte_vector(), 51},
                                 {"certificate_entry_extension", true, true, byte_vector{0x00, 0x1C, 0x00, 0x00}, 110}};
    for (const client_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
        server_context.require_client_certificate();
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
            } catch (...) {
            }
        });
        fake_tls13_client_options options;
        options.signature_algorithms = {0x0401, 0x0804};
        options.send_certificate_message = item.send_certificate_message;
        options.include_certificate = item.include_certificate;
        options.certificate_entry_extension = item.extension;
        options.certificate_der = certificate_der;
        if (!item.extension.empty()) {
            options.send_finished = false;
        }
        fake_tls13_client_result result;
        serve_fake_tls13_client(*endpoint, options, result);
        server_thread.join();
        EXPECT_EQ(result.sent_certificate, item.send_certificate_message);
        EXPECT_TRUE(result.received_alert);
        EXPECT_EQ(static_cast<int>(result.alert_description), item.expected_alert);
    }
}

TEST(TlsResidualTest, Tls13ClientWithoutCertificateFailsMutualAuth) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.require_client_certificate();
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_rejected{false};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
            server_rejected.store(true);
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    EXPECT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    server_thread.join();
    EXPECT_TRUE(server_rejected.load());
    char byte = 0;
    EXPECT_EQ(client.get_ssl_stream().read(&byte, 1), -1);
    client.close();
}

TEST(TlsResidualTest, Tls13ServerRejectsMalformedSniWithUnrecognizedName) {
    struct sni_case {
        const char* name;
        bool tls13;
        byte_vector sni_data;
    };
    auto sni_data_of = [](const string& hostname) {
        byte_vector name;
        byte_writer name_writer(name);
        name_writer.write_u8(0);
        name_writer.write_be16(static_cast<uint16_t>(hostname.size()));
        name_writer.write_bytes(reinterpret_cast<const byte_t*>(hostname.data()), hostname.size());
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        return list;
    };
    vector<sni_case> cases;
    cases.push_back({"empty_hostname", true, byte_vector{0x00, 0x03, 0x00, 0x00, 0x00}});
    cases.push_back({"invalid_characters", true, sni_data_of("bad host")});
    cases.push_back({"tls12_invalid_characters", false, sni_data_of("bad host")});
    for (const sni_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        if (!item.tls13) {
            server_context.set_max_version(tls_version::tls_1_2);
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(2000));
            } catch (...) {
            }
        });
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        byte_vector extensions;
        append_extension(extensions, 0x0000, item.sni_data.data(), item.sni_data.size());
        const byte_vector random(32, 0x42);
        if (item.tls13) {
            const byte_t versions[3] = {0x02, 0x03, 0x04};
            append_extension(extensions, 0x002B, versions, sizeof(versions));
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
            append_extension(extensions, 0x000A, groups, sizeof(groups));
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(36);
            share_writer.write_be16(0x001D);
            share_writer.write_be16(32);
            share_writer.write_bytes(byte_vector(32, 0x55));
            append_extension(extensions, 0x0033, share.data(), share.size());
        }
        byte_vector suites;
        byte_writer suite_writer(suites);
        suite_writer.write_be16(item.tls13 ? 0x1301 : 0xC02F);
        const byte_vector hello = build_client_hello_message(random, byte_vector(), suites, extensions);
        send_tls_record(client, 22, hello.view(), 0x0301);
        client.set_receive_timeout(milliseconds(2000));
        byte_t alert_type = 0;
        byte_vector alert_payload;
        ASSERT_TRUE(receive_tls_record(client, alert_type, alert_payload));
        EXPECT_EQ(alert_type, 21);
        ASSERT_EQ(alert_payload.size(), 2u);
        EXPECT_EQ(alert_payload[1], static_cast<byte_t>(tls_alert::unrecognized_name));
        client.close();
        server_thread.join();
    }
}

TEST(TlsResidualTest, TlsClientRejectsServerCertificateWithoutServerAuthEku) {
    const path certificate = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!certificate.exists() || !key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "EKU certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(certificate, key_path));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    ASSERT_TRUE(client_context.load_verify_locations(ca_path, path()));
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("client-rsa.localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("certificate verification failed"), string::npos) << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientHandshakeOffersConfiguredCipherSuites) {
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.set_cipher_list("TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384");
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    byte_vector captured_suites;
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        byte_t record_type = 0;
        byte_vector payload;
        if (!receive_tls_record(client, record_type, payload) || record_type != 22 || payload.size() < 4) {
            return;
        }
        const size_t hello_length =
                (static_cast<size_t>(payload[1]) << 16) | (static_cast<size_t>(payload[2]) << 8) | payload[3];
        if (hello_length + 4 != payload.size()) {
            return;
        }
        client_hello_info info;
        if (!parse_client_hello_info(const_byte_view(payload.data() + 4, hello_length), info)) {
            return;
        }
        captured_suites = info.suites;
        const byte_t alert[2] = {2, 40};
        send_tls_record(client, 21, const_byte_view(alert, 2));
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    server_thread.join();
    ASSERT_EQ(captured_suites.size(), 2u);
    EXPECT_EQ(static_cast<uint16_t>((captured_suites[0] << 8) | captured_suites[1]),
              static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384));
}

TEST(TlsResidualTest, Tls12ServerRejectsUnconfiguredCipherSuite) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.set_cipher_list("TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256");
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_rejected{false};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
            server_rejected.store(true);
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.set_cipher_list("TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256");
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    EXPECT_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)), ssl_exception);
    server_thread.join();
    EXPECT_TRUE(server_rejected.load());
}

TEST(TlsResidualTest, Tls12ClientAndServerUseConfiguredCipherSuite) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.set_cipher_list("TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384");
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.set_cipher_list("TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384");
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[8];
            if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                socket.send_all({buffer, 4});
            }
            socket.close();
        } catch (...) {
        }
    });
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    EXPECT_EQ(client.get_ssl_stream().cipher_name(), "TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384");
    client.send_all({"ping", 4});
    char buffer[16];
    EXPECT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientRejectsPlaintextRecordsAfterHandshake) {
    const byte_t injection_types[] = {22, 21};
    for (const byte_t injection_type: injection_types) {
        SCOPED_TRACE(static_cast<int>(injection_type));
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                byte_vector payload;
                if (injection_type == 22) {
                    payload = byte_vector{4, 0, 0, 0};
                } else {
                    payload = byte_vector{2, 40};
                }
                const byte_vector record = make_tls_record(injection_type, payload.view(), 0x0303);
                tcp_socket& raw = socket;
                (void) raw.tcp_socket::send(
                        memory_view<const char>(reinterpret_cast<const char*>(record.data()), record.size()));
                this_thread::sleep_for(milliseconds(100));
                socket.close();
            } catch (...) {
            }
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        ASSERT_TRUE(stream.connect());
        char buffer[8];
        EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
        EXPECT_NE(stream.last_error().find("unexpected plaintext record in TLS 1.3"), string::npos)
                << stream.last_error().data();
        server_thread.join();
    }
}

TEST(TlsResidualTest, Tls13ClientIgnoresNewSessionTicketAfterCloseNotify) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    fake_tls13_server_result result;
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls13_close_notify_ticket(move(client), certificate_der, key, result);
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    stream.set_io_deadline(steady_clock::now() + milliseconds(3000));
    ASSERT_TRUE(stream.connect());
    stream.set_io_deadline(none);
    char buffer[8];
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
    server_thread.join();
    EXPECT_TRUE(result.connected);
    EXPECT_EQ(stream.session(), nullptr);
    stream.poll_session_tickets();
    EXPECT_EQ(stream.session(), nullptr);
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
    EXPECT_EQ(stream.session(), nullptr);
}

TEST(TlsResidualTest, Tls13ClientHandlesKeyUpdateRequest) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    fake_tls13_server_result result;
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls13_key_update(move(client), certificate_der, key, result);
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    stream.set_io_deadline(steady_clock::now() + milliseconds(3000));
    ASSERT_TRUE(stream.connect());
    stream.set_io_deadline(none);
    char buffer[8];
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 2);
    EXPECT_EQ(string_view(buffer, 2), "ok");
    EXPECT_EQ(stream.write("ping", 4), 4);
    server_thread.join();
    EXPECT_TRUE(result.connected);
    EXPECT_TRUE(result.response_received);
    EXPECT_TRUE(result.client_data_received);
    EXPECT_EQ(result.client_data, string("ping"));
}

TEST(TlsResidualTest, Tls13ServerRejectsMalformedClientCertificateWithBadCertificateAlert) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(server_cert, path()));
    server_context.require_client_certificate();
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.signature_algorithms = {0x0401, 0x0804};
    options.send_certificate_message = true;
    options.include_certificate = true;
    options.send_finished = false;
    options.certificate_der = byte_vector{1, 2, 3};
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    EXPECT_TRUE(result.received_alert);
    EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(tls_alert::bad_certificate));
}


TEST(TlsResidualTest, Tls13ClientRejectsEmptyServerCertificateList) {
    fake_tls13_partial_options options;
    options.send_empty_certificate = true;
    fake_tls13_partial_server server(options);
    ASSERT_TRUE(server.valid());
    server.start();
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("certificate list is empty"), string::npos) << stream.last_error().data();
    server.finish();
    EXPECT_TRUE(server.result().received_alert);
    EXPECT_EQ(static_cast<int>(server.result().alert_description), static_cast<int>(tls_alert::certificate_required));
}

TEST(TlsResidualTest, Tls13ExporterMatchesRfc8446AndBothEndpoints) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    const string label("exporter-label");
    const byte_vector context = text_bytes("client context");
    const size_t length = 32;
    byte_vector server_export;
    atomic<bool> server_ok{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_export = socket.get_ssl_stream().export_keying_material(label.view(), context.view(), length);
            server_ok.store(server_export.size() == length);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    ASSERT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_3);
    const byte_vector exported = client.get_ssl_stream().export_keying_material(label.view(), context.view(), length);
    ASSERT_EQ(exported.size(), length);
    EXPECT_EQ(client.export_keying_material(label.view(), context.view(), length), exported);
    const string other_label("other-label");
    const byte_vector other_context = text_bytes("other context");
    EXPECT_NE(client.get_ssl_stream().export_keying_material(other_label.view(), context.view(), length), exported);
    EXPECT_NE(client.get_ssl_stream().export_keying_material(label.view(), other_context.view(), length), exported);
    EXPECT_NE(client.get_ssl_stream().export_keying_material(label.view(), const_byte_view(), length), exported);
    EXPECT_TRUE(client.get_ssl_stream().export_keying_material(label.view(), context.view(), 0).empty());
    const size_t max_length = 255u * tls_hash_size(tls_hash::sha256);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(label.view(), context.view(), max_length).size(),
              max_length);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(label.view(), context.view(), max_length + 1),
                 value_exception);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(label.view(), context.view(),
                                                                         static_cast<size_t>(-1)),
                 value_exception);
    const string long_label(250, 'a');
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(long_label.view(), context.view(), 4),
                 value_exception);
    const string max_label(249, 'a');
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(max_label.view(), context.view(), 4).size(), 4u);
    const byte_vector large_context(65536, 0x5a);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(label.view(), large_context.view(), 4).size(), 4u);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(string_view(), context.view(), 4).size(), 4u);
    client.close();
    EXPECT_THROW(ignore = client.export_keying_material(label.view(), context.view(), length), ssl_exception);
    server_thread.join();
    EXPECT_TRUE(server_ok.load());
    EXPECT_EQ(exported, server_export);
}

TEST(TlsResidualTest, Tls13ExporterMatchesDirectDerivation) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    const string label("direct derivation label");
    const byte_vector context = text_bytes("direct derivation context");
    const size_t length = 48;
    fake_tls13_server_result result;
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket socket = move(pending);
        serve_fake_tls13_complete(move(socket), certificate_der, key, result);
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    ASSERT_TRUE(stream.connect());
    const byte_vector exported = stream.export_keying_material(label.view(), context.view(), length);
    server_thread.join();
    ASSERT_TRUE(result.connected);
    ASSERT_EQ(result.exporter_master_secret.size(), 32u);
    const tls_hash hash = tls_hash::sha256;
    const byte_vector derived =
            tls13_derive_secret(hash, result.exporter_master_secret.view(), label.view(), const_byte_view());
    const byte_vector context_hash = tls_hash_digest(hash, context.view());
    const byte_vector expected = tls_hkdf_expand_label(hash, derived.view(), "exporter", context_hash.view(), length);
    EXPECT_EQ(exported, expected);
}

TEST(TlsResidualTest, Tls12ExporterMatchesRfc5705AndBothEndpoints) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    const string label("exporter-label");
    const byte_vector context = text_bytes("client context");
    const size_t length = 32;
    byte_vector server_export;
    atomic<bool> server_ok{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_export = socket.get_ssl_stream().export_keying_material(label.view(), context.view(), length);
            server_ok.store(server_export.size() == length);
            socket.close();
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
    ASSERT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    const byte_vector exported = client.get_ssl_stream().export_keying_material(label.view(), context.view(), length);
    ASSERT_EQ(exported.size(), length);
    EXPECT_EQ(client.export_keying_material(label.view(), context.view(), length), exported);
    const string other_label("other-label");
    const byte_vector other_context = text_bytes("other context");
    EXPECT_NE(client.get_ssl_stream().export_keying_material(other_label.view(), context.view(), length), exported);
    EXPECT_NE(client.get_ssl_stream().export_keying_material(label.view(), other_context.view(), length), exported);
    EXPECT_NE(client.get_ssl_stream().export_keying_material(label.view(), const_byte_view(), length), exported);
    const byte_vector prefix = client.get_ssl_stream().export_keying_material(label.view(), context.view(), 16);
    ASSERT_EQ(prefix.size(), 16u);
    EXPECT_EQ(memcmp(prefix.data(), exported.data(), prefix.size()), 0);
    EXPECT_TRUE(client.get_ssl_stream().export_keying_material(label.view(), context.view(), 0).empty());
    const size_t max_length = 255u * tls_hash_size(tls_hash::sha256);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(label.view(), context.view(), max_length).size(),
              max_length);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(label.view(), context.view(), max_length + 1),
                 value_exception);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(label.view(), context.view(),
                                                                         static_cast<size_t>(-1)),
                 value_exception);
    const byte_vector max_context(65535, 0x41);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(label.view(), max_context.view(), 1).size(), 1u);
    const byte_vector oversized_context(65536, 0x41);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(label.view(), oversized_context.view(), 1),
                 value_exception);
    const string oversized_label(65536, 'a');
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(oversized_label.view(), context.view(), 1),
                 value_exception);
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(string_view(), context.view(), 4).size(), 4u);
    client.close();
    EXPECT_THROW(ignore = client.export_keying_material(label.view(), context.view(), length), ssl_exception);
    server_thread.join();
    EXPECT_TRUE(server_ok.load());
    EXPECT_EQ(exported, server_export);
}

TEST(TlsResidualTest, Tls12ExporterMatchesDirectPrf) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    const string label("tls12-direct-label");
    const byte_vector context = text_bytes("tls12 direct context");
    const size_t length = 48;
    fake_tls12_server_options options;
    fake_tls12_server_result result;
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls12_server(move(client), options, certificate_der, key, result);
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    ASSERT_TRUE(stream.connect());
    const byte_vector exported = stream.export_keying_material(label.view(), context.view(), length);
    server_thread.join();
    ASSERT_TRUE(result.handshake_completed);
    ASSERT_EQ(result.master_secret.size(), 48u);
    ASSERT_EQ(result.client_random.size(), 32u);
    ASSERT_EQ(result.server_random.size(), 32u);
    string full_label("EXPORTER-");
    full_label.append(label.view());
    byte_vector seed;
    seed.insert(seed.end(), result.client_random.begin(), result.client_random.end());
    seed.insert(seed.end(), result.server_random.begin(), result.server_random.end());
    const auto context_length = static_cast<uint16_t>(context.size());
    seed.push_back(static_cast<byte_t>((context_length >> 8) & 0xFFU));
    seed.push_back(static_cast<byte_t>(context_length & 0xFFU));
    seed.insert(seed.end(), context.begin(), context.end());
    const byte_vector expected =
            tls12_prf(tls_hash::sha256, result.master_secret.view(), full_label.view(), seed.view(), length);
    EXPECT_EQ(exported, expected);
}

namespace {
    byte_vector ocsp_status_request_extension(const const_byte_view response) {
        const byte_vector body = make_certificate_status_body(response);
        byte_vector extension;
        append_extension(extension, 0x0005, body.data(), body.size());
        return extension;
    }

    byte_vector ocsp_status_request_extension_from_body(const byte_vector& body) {
        byte_vector extension;
        append_extension(extension, 0x0005, body.data(), body.size());
        return extension;
    }
} // namespace

TEST(TlsResidualTest, Tls13ServerSendsIndexedOcspStaplingResponses) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    const byte_vector revoked = read_file("tests/resource/crypto/ocsp_revoked_sha256.der");
    ASSERT_FALSE(good.empty());
    ASSERT_FALSE(revoked.empty());
    string cert_pem;
    string key_pem;
    ASSERT_TRUE(read_text_file(server_cert, cert_pem));
    ASSERT_TRUE(read_text_file(server_key, key_pem));

    string chain_pem = cert_pem;
    chain_pem.append("\n");
    chain_pem.append(cert_pem);
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({good, revoked}));
    server_context.set_min_version(tls_version::tls_1_3);
    ssl_context server_clone = server_context.clone();

    atomic<bool> server_done{false};
    atomic<bool> server_responses_empty{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_clone, milliseconds(3000));
            server_responses_empty.store(socket.get_ssl_stream().peer_ocsp_responses().empty());
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });

    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    ASSERT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_3);
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 2u);
    EXPECT_EQ(responses[0].der(), good);
    EXPECT_EQ(responses[1].der(), revoked);
    EXPECT_TRUE(responses[0].is_successful());
    EXPECT_EQ(client.get_ssl_stream().peer_ocsp_responses().size(), 2u);
    client.get_ssl_stream().reset(client_context);
    EXPECT_TRUE(client.get_ssl_stream().peer_ocsp_responses().empty());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
    EXPECT_TRUE(server_responses_empty.load());
}

TEST(TlsResidualTest, Tls13ServerOmitsOcspStaplingWhenClientDoesNotRequest) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_NO_THROW(server_context.set_ocsp_response(const_byte_view(good.data(), good.size())));
    server_context.set_min_version(tls_version::tls_1_3);
    atomic<bool> server_done{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_TRUE(client.peer_ocsp_responses().empty());
    EXPECT_TRUE(client.get_ssl_stream().peer_ocsp_responses().empty());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls13OcspStaplingIsOptionalWhenServerHasNoResponse) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_min_version(tls_version::tls_1_3);
    atomic<bool> server_done{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_TRUE(client.peer_ocsp_responses().empty());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls12ServerSendsOcspCertificateStatus) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_NO_THROW(server_context.set_ocsp_response(const_byte_view(good.data(), good.size())));
    server_context.set_max_version(tls_version::tls_1_2);
    atomic<bool> server_done{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    ASSERT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0].der(), good);
    EXPECT_TRUE(responses[0].is_successful());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls12OcspStaplingIsNotSentWhenClientDoesNotRequestOrServerHasNoResponse) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    for (int mode = 0; mode < 2; ++mode) {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        if (mode == 0) {
            ASSERT_NO_THROW(server_context.set_ocsp_response(const_byte_view(good.data(), good.size())));
        }
        server_context.set_max_version(tls_version::tls_1_2);
        atomic<bool> server_done{false};
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                server_done.store(true);
                socket.close();
            } catch (...) {
            }
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        if (mode == 1) {
            client_context.enable_ocsp_stapling();
        }
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_TRUE(client.peer_ocsp_responses().empty());
        client.close();
        server_thread.join();
        EXPECT_TRUE(server_done.load());
    }
}

TEST(TlsResidualTest, Tls13OcspStaplingUsesSniSelectedCredentials) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    ASSERT_NO_THROW(special_context.set_ocsp_response(const_byte_view(good.data(), good.size())));
    special_context.set_min_version(tls_version::tls_1_3);
    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    atomic<bool> server_done{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(default_context, milliseconds(3000), sni.get());
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "special.example", nullptr, milliseconds(3000)));
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0].der(), good);
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedCertificateEntryStatusRequest) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    byte_vector certificate_der;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    struct entry_case {
        const char* name;
        bool request;
        byte_vector extension;
        int alert;
        const char* error;
    };
    const byte_vector valid_body = make_certificate_status_body(const_byte_view(good.data(), good.size()));
    byte_vector truncated_body = {1, 0, 0, 0x10, 0x30};
    byte_vector bad_status_type = {2, 0, 0, 1, 0x30};
    byte_vector empty_response = {1, 0, 0, 0};
    byte_vector trailing_body = valid_body;
    trailing_body.push_back(0);
    byte_vector non_der_body = {1, 0, 0, 3, 0x30, 0x01, 0x02};
    byte_vector duplicate_extension = ocsp_status_request_extension(const_byte_view(good.data(), good.size()));
    const byte_vector second_extension = duplicate_extension;
    duplicate_extension.insert(duplicate_extension.end(), second_extension.begin(), second_extension.end());
    byte_vector other_extension;
    const byte_t empty_extension_data = 0;
    append_extension(other_extension, 0x001C, &empty_extension_data, 0);
    const entry_case cases[] = {
            {"unrequested", false, ocsp_status_request_extension(const_byte_view(good.data(), good.size())), 110,
             "certificate entry extension"},
            {"truncated", true, ocsp_status_request_extension_from_body(truncated_body), 50, "status_request"},
            {"bad_status_type", true, ocsp_status_request_extension_from_body(bad_status_type), 50, "status_request"},
            {"empty_response", true, ocsp_status_request_extension_from_body(empty_response), 50, "status_request"},
            {"trailing", true, ocsp_status_request_extension_from_body(trailing_body), 50, "status_request"},
            {"non_der", true, ocsp_status_request_extension_from_body(non_der_body), 113, "OCSP"},
            {"duplicate", true, duplicate_extension, 50, "certificate entry extensions"},
            {"other_extension", true, other_extension, 110, "certificate entry extension"}};
    for (const entry_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.send_certificate = true;
        options.certificate_der = certificate_der;
        options.certificate_entry_extension = item.extension;
        fake_tls13_partial_server server(options);
        ASSERT_TRUE(server.valid());
        server.start();
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_min_version(tls_version::tls_1_3);
        if (item.request) {
            client_context.enable_ocsp_stapling();
        }
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(server.endpoint(), milliseconds(5000)));
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find(item.error), string::npos) << stream.last_error().data();
        server.finish();
        EXPECT_TRUE(server.result().received_alert);
        EXPECT_EQ(static_cast<int>(server.result().alert_description), item.alert);
    }
}

TEST(TlsResidualTest, CertificateStatusParserRequiresStrictOcspLayout) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    const byte_vector valid_body = make_certificate_status_body(const_byte_view(good.data(), good.size()));
    const_byte_view response{};
    EXPECT_TRUE(parse_certificate_status(valid_body.view(), response));
    EXPECT_EQ(byte_vector(response.data(), response.size()), good);
    EXPECT_FALSE(parse_certificate_status(valid_body.view(0, valid_body.size() - 1), response));
    EXPECT_FALSE(parse_certificate_status(const_byte_view(), response));
    byte_vector trailing = valid_body;
    trailing.push_back(0x00);
    EXPECT_FALSE(parse_certificate_status(trailing.view(), response));
    byte_vector bad_type = valid_body;
    bad_type[0] = 2;
    EXPECT_FALSE(parse_certificate_status(bad_type.view(), response));
    byte_vector zero_length = valid_body;
    zero_length[1] = 0;
    zero_length[2] = 0;
    zero_length[3] = 0;
    EXPECT_FALSE(parse_certificate_status(zero_length.view(), response));
    bool requested = true;
    const byte_vector valid_request = make_status_request_extension_data();
    EXPECT_TRUE(parse_status_request_client_extension(valid_request.view(), requested));
    EXPECT_TRUE(requested);
    requested = true;
    const byte_t other_type[5] = {2, 0, 0, 0, 0};
    EXPECT_TRUE(parse_status_request_client_extension(const_byte_view(other_type, sizeof(other_type)), requested));
    EXPECT_FALSE(requested);
    const byte_t truncated_request[3] = {1, 0, 0};
    EXPECT_FALSE(parse_status_request_client_extension(const_byte_view(truncated_request, sizeof(truncated_request)),
                                                       requested));
    const byte_t trailing_request[6] = {1, 0, 0, 0, 0, 0};
    EXPECT_FALSE(parse_status_request_client_extension(const_byte_view(trailing_request, sizeof(trailing_request)),
                                                       requested));
}

TEST(TlsResidualTest, Tls12ClientRejectsMalformedCertificateStatus) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    struct status_case {
        const char* name;
        byte_vector body;
    };
    byte_vector truncated = {1, 0, 0, 0x10, 0x30};
    byte_vector bad_type = {2, 0, 0, 1, 0x30};
    byte_vector non_der = {1, 0, 0, 3, 0x30, 0x01, 0x02};
    const status_case cases[] = {{"truncated", truncated}, {"bad_type", bad_type}, {"non_der", non_der}};
    for (const status_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls12_server_options options;
        options.send_certificate_status = true;
        options.certificate_status_body = item.body;
        fake_tls12_server_result result;
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            tcp_socket client = move(pending);
            serve_fake_tls12_server(move(client), options, certificate_der, key, result);
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.enable_ocsp_stapling();
        tcp_socket socket;
        socket.open();
        ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
        ssl_stream stream(client_context);
        stream.set_fd(socket.native_handle());
        stream.set_peer_identity("localhost");
        EXPECT_FALSE(stream.connect());
        EXPECT_NE(stream.last_error().find("CertificateStatus"), string::npos) << stream.last_error().data();
        server_thread.join();
        EXPECT_FALSE(result.handshake_completed);
    }
}

TEST(TlsResidualTest, Tls13OcspStaplingKeepsChainIndexPlaceholders) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    string cert_pem;
    string key_pem;
    ASSERT_TRUE(read_text_file(server_cert, cert_pem));
    ASSERT_TRUE(read_text_file(server_key, key_pem));
    string chain_pem = cert_pem;
    chain_pem.append("\n");
    chain_pem.append(cert_pem);
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({byte_vector(), good}));
    server_context.set_min_version(tls_version::tls_1_3);
    atomic<bool> server_done{false};
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_done.store(true);
            socket.close();
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 2u);
    EXPECT_FALSE(responses[0].is_valid());
    EXPECT_EQ(responses[1].der(), good);
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls13ServerSelectsAdditionalEcCertificateForEcdsaClient) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.signature_algorithms = {0x0403};
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.server_flight_captured);
    EXPECT_TRUE(result.certificate_verify_verified);
    EXPECT_FALSE(result.server_certificate.empty());
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_EQ(result.certificate_verify_scheme, static_cast<uint16_t>(0x0403));
}

TEST(TlsResidualTest, Tls13ServerSelectsCredentialBySignatureAlgorithmsCert) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector primary_der;
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(server_cert, primary_der));
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    struct cert_selection_case {
        const char* name;
        vector<uint16_t> cert_schemes;
        bool expect_ec;
    };
    const cert_selection_case cases[] = {{"ecdsa_cert_only", {0x0403}, true}, {"rsa_cert_only", {0x0401}, false}};
    for (const cert_selection_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
            } catch (...) {
            }
        });
        fake_tls13_client_options options;
        options.signature_algorithms = {0x0804, 0x0403, 0x0401};
        options.include_signature_algorithms_cert = true;
        options.signature_algorithms_cert = item.cert_schemes;
        options.capture_server_flight_only = true;
        fake_tls13_client_result result;
        serve_fake_tls13_client(*endpoint, options, result);
        server_thread.join();
        ASSERT_TRUE(result.server_flight_captured);
        EXPECT_TRUE(result.certificate_verify_verified);
        EXPECT_EQ(result.server_certificate, item.expect_ec ? ec_der : primary_der);
        EXPECT_EQ(result.certificate_verify_scheme, static_cast<uint16_t>(item.expect_ec ? 0x0403 : 0x0804));
    }
}

TEST(TlsResidualTest, Tls13ServerSelectsPrimaryCredentialForRsaOnlyClient) {
    if (!test::resource_path("crypto/ecc-dtls/server-ec.crt").exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    byte_vector primary_der;
    ASSERT_TRUE(load_certificate_der(server_cert, primary_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.include_signature_algorithms = true;
    options.signature_algorithms = {0x0804, 0x0401};
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.server_flight_captured);
    EXPECT_TRUE(result.certificate_verify_verified);
    EXPECT_EQ(result.server_certificate, primary_der);
    EXPECT_EQ(result.certificate_verify_scheme, static_cast<uint16_t>(0x0804));
}

TEST(TlsResidualTest, Tls13ServerRejectsMissingOrUnmatchedSignatureAlgorithms) {
    if (!test::resource_path("crypto/ecc-dtls/server-ec.crt").exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    struct rejection_case {
        const char* name;
        bool include_sigalgs;
        vector<uint16_t> schemes;
    };
    const rejection_case cases[] = {{"missing_signature_algorithms", false, {}}, {"unmatched_schemes", true, {0x0807}}};
    for (const rejection_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
            } catch (...) {
            }
        });
        fake_tls13_client_options options;
        options.include_signature_algorithms = item.include_sigalgs;
        options.signature_algorithms = item.schemes;
        options.capture_server_flight_only = true;
        fake_tls13_client_result result;
        serve_fake_tls13_client(*endpoint, options, result);
        server_thread.join();
        EXPECT_FALSE(result.server_flight_captured);
        EXPECT_TRUE(result.server_certificates.empty());
    }
}

TEST(TlsResidualTest, Tls13ServerRejectsUnmatchedCertificateSignatureAlgorithms) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.signature_algorithms = {0x0804, 0x0403, 0x0401};
    options.include_signature_algorithms_cert = true;
    options.signature_algorithms_cert = {0x0807};
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    EXPECT_FALSE(result.server_flight_captured);
    EXPECT_TRUE(result.server_certificates.empty());
}

TEST(TlsResidualTest, Tls13AdditionalCredentialDoesNotStaplePrimaryOcsp) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({good}));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.signature_algorithms = {0x0403};
    options.request_status = true;
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.server_flight_captured);
    EXPECT_TRUE(result.certificate_verify_verified);
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_FALSE(result.certificate_status_stapled);
    EXPECT_FALSE(result.certificate_entry_extension_present);
}

TEST(TlsResidualTest, Tls12ServerSelectsAdditionalEcCertificateForEcdsaClient) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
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
        } catch (...) {
        }
    });
    fake_tls12_client_options options;
    options.signature_algorithms = {0x0403};
    fake_tls12_client_result result;
    serve_fake_tls12_client_probe(*endpoint, options, result);
    server_thread.join();
    EXPECT_TRUE(result.received_server_hello);
    EXPECT_TRUE(result.received_certificate);
    EXPECT_TRUE(result.received_key_exchange);
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_EQ(result.cipher, static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256));
    EXPECT_EQ(result.signature_scheme, static_cast<uint16_t>(0x0403));
}

TEST(TlsResidualTest, Tls12ServerSelectsPrimaryRsaCertificateForRsaOnlyClient) {
    byte_vector primary_der;
    ASSERT_TRUE(load_certificate_der(server_cert, primary_der));
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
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
        } catch (...) {
        }
    });
    fake_tls12_client_options options;
    options.signature_algorithms = {0x0804, 0x0401};
    fake_tls12_client_result result;
    serve_fake_tls12_client_probe(*endpoint, options, result);
    server_thread.join();
    EXPECT_TRUE(result.received_server_hello);
    EXPECT_TRUE(result.received_key_exchange);
    EXPECT_EQ(result.server_certificate, primary_der);
    EXPECT_EQ(result.cipher, static_cast<uint16_t>(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256));
    EXPECT_EQ(result.signature_scheme, static_cast<uint16_t>(0x0401));
}

TEST(TlsResidualTest, Tls12ServerRejectsUnmatchedSignatureAlgorithms) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    struct rejection_case {
        const char* name;
        vector<uint16_t> schemes;
    };
    const rejection_case cases[] = {{"unmatched_schemes", {0x0807}}, {"missing_signature_algorithms", {}}};
    for (const rejection_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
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
            } catch (...) {
            }
        });
        fake_tls12_client_options options;
        options.signature_algorithms = item.schemes;
        fake_tls12_client_result result;
        serve_fake_tls12_client_probe(*endpoint, options, result);
        server_thread.join();
        if (item.schemes.empty()) {
            EXPECT_TRUE(result.received_server_hello);
            EXPECT_TRUE(result.received_key_exchange);
        } else {
            EXPECT_FALSE(result.received_server_hello);
            EXPECT_FALSE(result.received_certificate);
            EXPECT_FALSE(result.received_key_exchange);
        }
    }
}

TEST(TlsResidualTest, Tls12AdditionalCredentialDoesNotStaplePrimaryOcsp) {
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({good}));
    ASSERT_TRUE(server_context.add_certificate(ec_cert_path, ec_key_path));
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
        } catch (...) {
        }
    });
    fake_tls12_client_options options;
    options.signature_algorithms = {0x0403};
    options.request_status = true;
    fake_tls12_client_result result;
    serve_fake_tls12_client_probe(*endpoint, options, result);
    server_thread.join();
    EXPECT_TRUE(result.received_server_hello);
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_FALSE(result.certificate_status_seen);
}

TEST(TlsResidualTest, Tls13SniSelectedContextUsesItsOwnAdditionalCredential) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(special_context.add_certificate(ec_cert_path, ec_key_path));
    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(default_context, milliseconds(3000), sni.get());
        } catch (...) {
        }
    });
    fake_tls13_client_options options;
    options.server_name = "special.example";
    options.signature_algorithms = {0x0403};
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.server_flight_captured);
    EXPECT_TRUE(result.certificate_verify_verified);
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_EQ(result.certificate_verify_scheme, static_cast<uint16_t>(0x0403));
}

TEST(TlsResidualTest, TlsServerRejectsInvalidInitialRecordHeadersBeforePayload) {
    struct record_case {
        const char* name;
        byte_vector record;
        byte_t alert;
    };
    const vector<record_case> cases{{"plaintext_http", text_bytes("GET / HTTP/1.1\r\nHost: example.com\r\n\r\n"),
                                     static_cast<byte_t>(tls_alert::protocol_version)},
                                    {"unknown_content_type", byte_vector{0x47, 0x03, 0x03, 0x00, 0x20},
                                     static_cast<byte_t>(tls_alert::unexpected_message)},
                                    {"bad_record_version", byte_vector{0x16, 0x02, 0x00, 0x00, 0x20},
                                     static_cast<byte_t>(tls_alert::protocol_version)},
                                    {"application_data_before_client_hello",
                                     make_tls_record(static_cast<byte_t>(tls_content_type::application_data),
                                                     byte_vector(4, 0xCD).view(), 0x0303),
                                     static_cast<byte_t>(tls_alert::unexpected_message)},
                                    {"change_cipher_spec_before_client_hello",
                                     make_tls_record(static_cast<byte_t>(tls_content_type::change_cipher_spec),
                                                     byte_vector{0x01}.view(), 0x0303),
                                     static_cast<byte_t>(tls_alert::unexpected_message)}};
    for (const record_case& item: cases) {
        SCOPED_TRACE(item.name);
        EXPECT_TRUE(server_rejects_record_with_alert(item.record, item.alert));
    }
}

TEST(TlsResidualTest, TlsServerRejectsNonZeroPaddingExtension) {
    for (const bool tls13: {false, true}) {
        SCOPED_TRACE(tls13 ? "tls13" : "tls12");
        byte_vector extensions = tls13 ? tls13_client_hello_extensions() : tls12_client_hello_extensions();
        const byte_t formats[2] = {0x01, 0x00};
        append_extension(extensions, 0x000B, formats, sizeof(formats));
        const byte_t padding[2] = {0x00, 0x01};
        append_extension(extensions, 0x0021, padding, sizeof(padding));
        const byte_vector record = build_client_hello_record(extensions, tls13 ? 0x1301 : 0xC02F);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
}

TEST(TlsResidualTest, TlsServerRejectsClientHelloPointFormatsWithoutUncompressed) {
    for (const bool tls13: {false, true}) {
        SCOPED_TRACE(tls13 ? "tls13" : "tls12");
        byte_vector extensions = tls13 ? tls13_client_hello_extensions() : tls12_client_hello_extensions();
        const byte_t formats[2] = {0x01, 0x01};
        append_extension(extensions, 0x000B, formats, sizeof(formats));
        const byte_vector record = build_client_hello_record(extensions, tls13 ? 0x1301 : 0xC02F);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsEccExtensionsWithoutEccCipherSuite) {
    byte_vector extensions = tls12_client_hello_extensions();
    const byte_t formats[2] = {0x01, 0x00};
    append_extension(extensions, 0x000B, formats, sizeof(formats));
    const byte_vector record = build_client_hello_record(extensions, 0x002F);
    EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
}

TEST(TlsResidualTest, TlsServerRejectsUnsupportedClientHelloLegacyVersion) {
    for (const bool tls13: {false, true}) {
        SCOPED_TRACE(tls13 ? "tls13" : "tls12");
        const byte_vector extensions = tls13 ? tls13_client_hello_extensions() : tls12_client_hello_extensions();
        const byte_vector record = build_client_hello_record(extensions, tls13 ? 0x1301 : 0xC02F, 0x0301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::protocol_version)));
    }
}

TEST(TlsResidualTest, TlsClientUsesProtocolVersionAlertForUnsupportedServerHelloLegacyVersion) {
    struct version_case {
        const char* name;
        tls_version target_version;
        uint16_t legacy_version;
    };
    const version_case cases[] = {{"tls12_client", tls_version::tls_1_2, 0x0301},
                                  {"tls13_client", tls_version::tls_1_3, 0x0301}};
    const byte_vector no_extensions;
    for (const version_case& item: cases) {
        SCOPED_TRACE(item.name);
        const byte_vector body = build_server_hello_body(item.legacy_version, 0xC02F, no_extensions);
        EXPECT_TRUE(client_rejects_server_hello_with_alert(body, item.target_version,
                                                           static_cast<byte_t>(tls_alert::protocol_version)));
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsUnrequestedEncryptThenMacWithAeadSuite) {
    byte_vector extensions;
    const byte_t empty[1] = {0x00};
    append_extension(extensions, 0x0016, empty, 0);
    const byte_vector body = build_server_hello_body(0x0303, 0xC02F, extensions);
    EXPECT_TRUE(client_rejects_server_hello_with_alert(body, tls_version::tls_1_2,
                                                       static_cast<byte_t>(tls_alert::unsupported_extension)));
}

TEST(TlsResidualTest, Tls12ClientRejectsMissingServerChangeCipherSpec) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.omit_server_ccs = true;
    fake_tls12_server_result result;
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        tcp_socket client = move(pending);
        serve_fake_tls12_server(move(client), options, certificate_der, key, result);
    });
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_peer_identity("localhost");
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("expected ChangeCipherSpec"), string::npos) << stream.last_error().data();
    server_thread.join();
}
