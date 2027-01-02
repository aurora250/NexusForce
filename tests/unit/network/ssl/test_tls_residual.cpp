#include "../../../../src/network/ssl/ssl_internal.hpp"
#include "../../../../src/network/ssl/ssl_revocation.hpp"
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
#if defined(NEFORCE_PLATFORM_LINUX) && defined(__has_include)
#    if __has_include(<valgrind/valgrind.h>)
#        include <valgrind/valgrind.h>
#        define NEFORCE_TEST_VALGRIND_HEADER 1
#    endif
#endif
using namespace neforce;
using neforce::test::append_extension;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    bool running_on_valgrind() noexcept {
#ifdef NEFORCE_TEST_VALGRIND_HEADER
        return RUNNING_ON_VALGRIND != 0;
#else
        return false;
#endif
    }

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
            try {
                client.set_receive_timeout(milliseconds(1500));
                client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                received = receive_tls_record(client, alert_type, alert_payload);
            } catch (...) {
            }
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
        bool use_raw_ee_body{false};
        byte_vector raw_ee_body;
        bool use_raw_certificate_request{false};
        byte_vector raw_certificate_request;
        bool use_raw_certificate_body{false};
        byte_vector raw_certificate_body;
        bool send_certificate_verify{false};
        byte_vector certificate_verify_body;
        bool send_valid_finished{false};
        bool use_raw_finished{false};
        byte_vector raw_finished_body;
        bool send_raw_handshake{false};
        byte_t raw_handshake_type{0};
        byte_vector raw_handshake_body;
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
            if (options.use_raw_ee_body) {
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 8, options.raw_ee_body.view(),
                                                &state.transcript)) {
                    return;
                }
            } else {
                byte_vector ee_body;
                byte_writer ee_writer(ee_body);
                ee_writer.write_be16(static_cast<uint16_t>(options.ee_extensions.size()));
                ee_writer.write_bytes(options.ee_extensions);
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 8, ee_body.view(),
                                                &state.transcript)) {
                    return;
                }
            }
            if (options.send_certificate_request) {
                byte_vector cr_body;
                if (options.use_raw_certificate_request) {
                    cr_body = options.raw_certificate_request;
                } else {
                    byte_writer cr_writer(cr_body);
                    cr_writer.write_u8(0);
                    cr_writer.write_be16(static_cast<uint16_t>(options.certificate_request_extensions.size()));
                    cr_writer.write_bytes(options.certificate_request_extensions);
                }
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
                byte_vector certificate_body;
                if (options.use_raw_certificate_body) {
                    certificate_body = options.raw_certificate_body;
                } else {
                    byte_vector certificate_list;
                    byte_writer list_writer(certificate_list);
                    list_writer.write_be24(static_cast<uint32_t>(options.certificate_der.size()));
                    list_writer.write_bytes(options.certificate_der);
                    list_writer.write_be16(static_cast<uint16_t>(options.certificate_entry_extension.size()));
                    list_writer.write_bytes(options.certificate_entry_extension);
                    byte_writer certificate_writer(certificate_body);
                    certificate_writer.write_u8(0);
                    certificate_writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
                    certificate_writer.write_bytes(certificate_list);
                }
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 11, certificate_body.view(),
                                                &state.transcript)) {
                    return;
                }
            }
            if (options.send_certificate_verify) {
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 15,
                                                options.certificate_verify_body.view(), &state.transcript)) {
                    return;
                }
            }
            if (options.send_raw_handshake) {
                if (!fake_server_send_handshake(socket, state.server_handshake_write, options.raw_handshake_type,
                                                options.raw_handshake_body.view(), &state.transcript)) {
                    return;
                }
            }
            if (options.use_raw_finished) {
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 20,
                                                options.raw_finished_body.view(), &state.transcript)) {
                    return;
                }
            } else if (options.send_valid_finished) {
                const byte_vector finished_key =
                        tls_hkdf_expand_label(state.hash, state.server_handshake_secret.view(), "finished",
                                              const_byte_view(), tls_hash_size(state.hash));
                const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
                const byte_vector verify = tls_hmac(state.hash, finished_key.view(), digest.view());
                if (!fake_server_send_handshake(socket, state.server_handshake_write, 20, verify.view(),
                                                &state.transcript)) {
                    return;
                }
            }
            socket.set_receive_timeout(milliseconds(1200));
            for (int attempt = 0; attempt < 4; ++attempt) {
                byte_t record_type = 0;
                byte_vector record_payload;
                if (!receive_tls_record(socket, record_type, record_payload) || record_type != 23) {
                    return;
                }
                tls_content_type inner{};
                const optional<byte_vector> plaintext =
                        state.client_handshake_read.open(static_cast<tls_content_type>(record_type), inner,
                                                         const_byte_view(record_payload.data(), record_payload.size()));
                if (!plaintext) {
                    return;
                }
                if (inner == tls_content_type::alert && plaintext->size() == 2) {
                    result.received_alert = true;
                    result.alert_level = (*plaintext)[0];
                    result.alert_description = (*plaintext)[1];
                    return;
                }
            }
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
                                  const private_key& key, fake_tls13_server_result& result,
                                  const byte_vector& certificate_entry_extension = byte_vector()) {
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
        list_writer.write_be16(static_cast<uint16_t>(certificate_entry_extension.size()));
        list_writer.write_bytes(certificate_entry_extension);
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
        if (!plaintext) {
            return false;
        }
        if (inner == tls_content_type::alert && plaintext->size() == 2) {
            result.received_alert = true;
            result.alert_level = (*plaintext)[0];
            result.alert_description = (*plaintext)[1];
            return false;
        }
        if (inner != tls_content_type::handshake) {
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

    void serve_fake_tls13_with_compat_ccs(tcp_socket socket, const byte_vector& certificate_der, const private_key& key,
                                          fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state)) {
                return;
            }
            result.handshake_started = true;
            const byte_t ccs = 1;
            send_tls_record(socket, 20, const_byte_view(&ccs, 1));
            (void) fake_tls13_server_finish(socket, state, certificate_der, key, result);
        } catch (...) {
        }
    }

    void serve_fake_tls13_with_post_plaintext_ccs(tcp_socket socket, const byte_vector& certificate_der,
                                                  const private_key& key, fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
            const byte_t ccs = 1;
            send_tls_record(socket, 20, const_byte_view(&ccs, 1));
            this_thread::sleep_for(milliseconds(100));
        } catch (...) {
        }
    }

    void serve_fake_tls13_with_empty_post_handshake(tcp_socket socket, const byte_vector& certificate_der,
                                                    const private_key& key, fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
            (void) fake_server_send_handshake(socket, state.server_application_write, 4, const_byte_view());
            this_thread::sleep_for(milliseconds(100));
        } catch (...) {
        }
    }

    void serve_fake_tls13_with_exact_post_handshake_buffer(tcp_socket socket, const byte_vector& certificate_der,
                                                           const private_key& key, fake_tls13_server_result& result) {
        try {
            tls13_state state;
            if (!fake_tls13_server_accept(socket, state) ||
                !fake_tls13_server_finish(socket, state, certificate_der, key, result)) {
                return;
            }
            byte_vector chunk;
            chunk.reserve(16384);
            chunk.push_back(4);
            chunk.push_back(0xFF);
            chunk.push_back(0xFF);
            chunk.push_back(0xFF);
            while (chunk.size() < 16384) {
                chunk.push_back(0);
            }
            for (int index = 0; index < 256; ++index) {
                const byte_vector sealed =
                        state.server_application_write.seal(tls_content_type::handshake, chunk.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
            }
            this_thread::sleep_for(milliseconds(100));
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
        bool use_raw_certificate_body{false};
        byte_vector raw_certificate_body;
        bool send_certificate_verify{false};
        byte_vector certificate_verify_body;
        bool use_raw_finished{false};
        byte_vector raw_finished_body;
        bool send_unknown_handshake{false};
        byte_t unknown_handshake_type{0};
        byte_vector unknown_handshake_body;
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
        byte_vector certificate_request_context;
        bool certificate_request_seen{false};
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
                    result.certificate_request_context = client_cert_context;
                    result.certificate_request_seen = true;
                    if (options.capture_server_flight_only) {
                        result.server_flight_captured = true;
                        return;
                    }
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
                if (options.use_raw_certificate_body) {
                    certificate_body = options.raw_certificate_body;
                } else {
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
                }
                const byte_vector certificate_message = build_handshake_message(11, certificate_body.view());
                state.transcript.insert(state.transcript.end(), certificate_message.begin(), certificate_message.end());
                sealed = state.client_handshake_write.seal(tls_content_type::handshake, certificate_message.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
                result.sent_certificate = true;
            }
            if (options.send_certificate_verify) {
                const byte_vector verify_message = build_handshake_message(15, options.certificate_verify_body.view());
                state.transcript.insert(state.transcript.end(), verify_message.begin(), verify_message.end());
                sealed = state.client_handshake_write.seal(tls_content_type::handshake, verify_message.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
            }
            if (options.send_unknown_handshake) {
                const byte_vector unknown_message =
                        build_handshake_message(options.unknown_handshake_type, options.unknown_handshake_body.view());
                sealed = state.client_handshake_write.seal(tls_content_type::handshake, unknown_message.view());
                if (sealed.empty()) {
                    return;
                }
                send_tls_record(socket, 23, sealed.view());
            }
            if (options.send_finished && (!options.send_certificate_message || options.include_certificate)) {
                byte_vector finished_body;
                if (options.use_raw_finished) {
                    finished_body = options.raw_finished_body;
                } else {
                    const byte_vector finished_key =
                            tls_hkdf_expand_label(state.hash, state.client_handshake_secret.view(), "finished",
                                                  const_byte_view(), tls_hash_size(state.hash));
                    const byte_vector digest = tls_hash_digest(state.hash, state.transcript.view());
                    finished_body = tls_hmac(state.hash, finished_key.view(), digest.view());
                }
                const byte_vector finished_message = build_handshake_message(20, finished_body.view());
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
            oversized_handshake_stream,
            exact_handshake_buffer_stream,
            empty_application_record,
            fatal_alert,
            close_notify_alert,
            warning_alert,
            one_byte_alert,
            ccs_flood,
            ccs_at_limit,
            unexpected_post_handshake_message,
            session_ticket_ignored,
            malformed_key_update,
            key_update_missing_secret
        };
        post_mode mode{post_mode::none};
        bool send_certificate_status{false};
        bool omit_server_ccs{false};
        bool corrupt_server_finished{false};
        bool tamper_server_finished_record{false};
        byte_vector server_session_id;
        byte_vector certificate_status_body;
        byte_vector early_alert;
        bool overflow_handshake_buffer{false};
        bool exact_handshake_buffer{false};
        int handshake_ccs{0};
        bool send_pre_finished_message{false};
        bool send_certificate_request{false};
        bool capture_client_alert{false};
    };

    struct fake_tls12_server_result {
        bool handshake_completed{false};
        byte_vector client_random;
        byte_vector server_random;
        byte_vector master_secret;
        bool client_alert_received{false};
        byte_t client_alert_level{0};
        byte_t client_alert_description{0};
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
            if (!options.early_alert.empty()) {
                send_tls_record(socket, 21, const_byte_view(options.early_alert.data(), options.early_alert.size()));
                return;
            }
            if (options.overflow_handshake_buffer) {
                byte_vector chunk;
                chunk.reserve(16384);
                chunk.push_back(4);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                while (chunk.size() < 16384) {
                    chunk.push_back(0);
                }
                for (int index = 0; index < 257; ++index) {
                    send_tls_record(socket, 22, chunk.view());
                }
                return;
            }
            if (options.exact_handshake_buffer) {
                byte_vector chunk;
                chunk.reserve(16384);
                chunk.push_back(4);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                chunk.push_back(0xFF);
                while (chunk.size() < 16384) {
                    chunk.push_back(0);
                }
                for (int index = 0; index < 256; ++index) {
                    send_tls_record(socket, 22, chunk.view());
                }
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
            hello_writer.write_u8(static_cast<uint8_t>(options.server_session_id.size()));
            hello_writer.write_bytes(options.server_session_id);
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
            byte_vector certificate_request_message;
            if (options.send_certificate_request) {
                byte_vector request_body;
                byte_writer request_writer(request_body);
                request_writer.write_u8(1);
                request_writer.write_u8(1);
                request_writer.write_be16(2);
                request_writer.write_be16(0x0503);
                request_writer.write_be16(0);
                certificate_request_message = build_handshake_message(13, request_body.view());
                transcript.insert(transcript.end(), certificate_request_message.begin(),
                                  certificate_request_message.end());
            }
            const byte_vector hello_done = build_handshake_message(14, const_byte_view());
            transcript.insert(transcript.end(), hello_done.begin(), hello_done.end());
            send_tls_record(socket, 22, server_hello.view());
            if (options.handshake_ccs > 0) {
                const byte_t ccs_record = 1;
                for (int index = 0; index < options.handshake_ccs; ++index) {
                    send_tls_record(socket, 20, const_byte_view(&ccs_record, 1));
                }
            }
            send_tls_record(socket, 22, certificate_message.view());
            if (options.send_certificate_status) {
                send_tls_record(socket, 22, certificate_status_message.view());
            }
            send_tls_record(socket, 22, key_exchange.view());
            if (options.send_certificate_request) {
                send_tls_record(socket, 22, certificate_request_message.view());
            }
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
            if (options.send_pre_finished_message) {
                const byte_vector extra = build_handshake_message(4, const_byte_view());
                const byte_vector sealed_extra = server_write.seal(tls_content_type::handshake, extra.view());
                if (!sealed_extra.empty()) {
                    send_tls_record(socket, 22, sealed_extra.view());
                }
            }
            const byte_vector transcript_digest = tls_hash_digest(tls_hash::sha256, transcript.view());
            byte_vector server_finished =
                    tls12_prf(tls_hash::sha256, master.view(), "server finished", transcript_digest.view(), 12);
            if (options.corrupt_server_finished && !server_finished.empty()) {
                server_finished[0] ^= 0x01;
            }
            const byte_vector finished_message = build_handshake_message(20, server_finished.view());
            byte_vector sealed_finished = server_write.seal(tls_content_type::handshake, finished_message.view());
            if (sealed_finished.empty()) {
                return;
            }
            if (options.tamper_server_finished_record && !sealed_finished.empty()) {
                sealed_finished.back() ^= 0x01;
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
            } else if (options.mode == fake_tls12_server_options::post_mode::exact_handshake_buffer_stream) {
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
                for (int index = 1; index < 256; ++index) {
                    const byte_vector sealed = server_write.seal(tls_content_type::handshake, filler.view());
                    if (sealed.empty()) {
                        break;
                    }
                    send_tls_record(socket, 22, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::empty_application_record) {
                const byte_vector sealed = server_write.seal(tls_content_type::application_data, const_byte_view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 23, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::fatal_alert) {
                const byte_t alert_body[2] = {0x02, 0x28};
                const byte_vector sealed = server_write.seal(tls_content_type::alert, const_byte_view(alert_body, 2));
                if (!sealed.empty()) {
                    send_tls_record(socket, 21, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::close_notify_alert) {
                const byte_t alert_body[2] = {0x01, 0x00};
                const byte_vector sealed = server_write.seal(tls_content_type::alert, const_byte_view(alert_body, 2));
                if (!sealed.empty()) {
                    send_tls_record(socket, 21, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::warning_alert) {
                const byte_t alert_body[2] = {0x01, 0x28};
                const byte_vector sealed = server_write.seal(tls_content_type::alert, const_byte_view(alert_body, 2));
                if (!sealed.empty()) {
                    send_tls_record(socket, 21, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::one_byte_alert) {
                const byte_t alert_body[1] = {0x01};
                const byte_vector sealed = server_write.seal(tls_content_type::alert, const_byte_view(alert_body, 1));
                if (!sealed.empty()) {
                    send_tls_record(socket, 21, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::ccs_flood) {
                const byte_t ccs = 1;
                for (int index = 0; index < 33; ++index) {
                    send_tls_record(socket, 20, const_byte_view(&ccs, 1));
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::ccs_at_limit) {
                const byte_t ccs = 1;
                for (int index = 0; index < 32; ++index) {
                    send_tls_record(socket, 20, const_byte_view(&ccs, 1));
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::unexpected_post_handshake_message) {
                const byte_vector empty_body;
                const byte_vector message = build_handshake_message(99, empty_body.view());
                const byte_vector sealed = server_write.seal(tls_content_type::handshake, message.view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 22, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::session_ticket_ignored) {
                const byte_vector body = {0, 0, 0, 1, 0, 0, 0, 2};
                const byte_vector message = build_handshake_message(4, body.view());
                const byte_vector sealed = server_write.seal(tls_content_type::handshake, message.view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 22, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::malformed_key_update) {
                const byte_vector body = {0x02};
                const byte_vector message = build_handshake_message(24, body.view());
                const byte_vector sealed = server_write.seal(tls_content_type::handshake, message.view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 22, sealed.view());
                }
            } else if (options.mode == fake_tls12_server_options::post_mode::key_update_missing_secret) {
                const byte_vector body = {0x00};
                const byte_vector message = build_handshake_message(24, body.view());
                const byte_vector sealed = server_write.seal(tls_content_type::handshake, message.view());
                if (!sealed.empty()) {
                    send_tls_record(socket, 22, sealed.view());
                }
            }
            if (options.capture_client_alert) {
                socket.set_receive_timeout(milliseconds(2000));
                if (receive_tls_record(socket, record_type, record_payload) &&
                    record_type == static_cast<byte_t>(tls_content_type::alert)) {
                    tls_content_type inner{};
                    const optional<byte_vector> alert =
                            client_read.open(tls_content_type::alert, inner,
                                             const_byte_view(record_payload.data(), record_payload.size()));
                    if (alert && inner == tls_content_type::alert && alert->size() == 2) {
                        result.client_alert_received = true;
                        result.client_alert_level = (*alert)[0];
                        result.client_alert_description = (*alert)[1];
                    }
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

    byte_vector make_key_share_data(const uint16_t group = 0x001D, const byte_vector& key = byte_vector(32, 0x55)) {
        byte_vector entry;
        byte_writer entry_writer(entry);
        entry_writer.write_be16(group);
        entry_writer.write_be16(static_cast<uint16_t>(key.size()));
        entry_writer.write_bytes(key);
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(entry.size()));
        writer.write_bytes(entry);
        return data;
    }

    byte_vector make_tls13_ch_extensions_custom(const byte_vector& groups_data, const bool include_groups,
                                                const bool include_share, const byte_vector& share_data,
                                                const byte_vector& extra) {
        byte_vector extensions;
        const byte_t versions[3] = {0x02, 0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        if (include_groups) {
            append_extension(extensions, 0x000A, groups_data.data(), groups_data.size());
        }
        const byte_t algorithms[6] = {0x00, 0x04, 0x08, 0x04, 0x04, 0x03};
        append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        if (include_share) {
            append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        }
        extensions.insert(extensions.end(), extra);
        return extensions;
    }

    byte_vector make_tls13_ch_default_extensions(const bool include_share = true,
                                                 const byte_vector& extra = byte_vector()) {
        const byte_vector groups = {0x00, 0x02, 0x00, 0x1D};
        return make_tls13_ch_extensions_custom(groups, true, include_share, make_key_share_data(), extra);
    }

    byte_vector make_custom_client_hello_record(const byte_vector& random, const byte_vector& session_id,
                                                const byte_vector& suites, const byte_t compression_length,
                                                const byte_vector& compression, const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(0x0303);
        writer.write_bytes(random);
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(static_cast<uint16_t>(suites.size()));
        writer.write_bytes(suites);
        writer.write_u8(compression_length);
        writer.write_bytes(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        const byte_vector message = build_handshake_message(1, body.view());
        return make_tls_record(22, message.view(), 0x0301);
    }

    bool server_custom_context_rejects_record(ssl_context& context, const byte_vector& record,
                                              const byte_t expected_alert) {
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
            try {
                client.set_receive_timeout(milliseconds(1500));
                client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                received = receive_tls_record(client, alert_type, alert_payload);
            } catch (...) {
            }
        }
        stop.store(true);
        server_thread.join();
        client.close();
        return connected && received && alert_type == static_cast<byte_t>(tls_content_type::alert) &&
               alert_payload.size() == 2 && alert_payload[1] == expected_alert;
    }

    struct hrr_server_probe_result {
        bool reply_received{false};
        byte_t reply_type{0};
        byte_t handshake_type{0};
        byte_t alert{0};
    };

    void probe_tls13_server_hrr(const int variant, hrr_server_probe_result& result) {
        ssl_context server_context(ssl_method::tls_server);
        if (!server_context.load_certificate(server_cert, server_key)) {
            return;
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                    socket.init_server_ssl(server_context, milliseconds(2500));
                } catch (...) {
                }
                return;
            }
        });
        tcp_socket client;
        client.open();
        if (!client.connect(*endpoint, milliseconds(5000))) {
            stop.store(true);
            server_thread.join();
            return;
        }
        byte_vector base_extensions;
        {
            const byte_t versions[3] = {0x02, 0x03, 0x04};
            append_extension(base_extensions, 0x002B, versions, sizeof(versions));
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
            append_extension(base_extensions, 0x000A, groups, sizeof(groups));
            const byte_t algorithms[8] = {0x00, 0x06, 0x08, 0x04, 0x04, 0x03, 0x04, 0x01};
            append_extension(base_extensions, 0x000D, algorithms, sizeof(algorithms));
        }
        const byte_vector ch1 = make_custom_client_hello_record(
                byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x00}, base_extensions);
        client.send_all({reinterpret_cast<const char*>(ch1.data()), ch1.size()});
        byte_vector record;
        if (!receive_record(client, record) || record.size() < 9) {
            client.close();
            stop.store(true);
            server_thread.join();
            return;
        }
        const_byte_view hrr_body(record.data() + 9, record.size() - 9);
        const_byte_view hrr_random{};
        const_byte_view hrr_extensions{};
        uint16_t hrr_cipher = 0;
        uint8_t hrr_compression = 0;
        byte_vector cookie;
        if (parse_server_hello_body(hrr_body, hrr_random, hrr_extensions, hrr_cipher, hrr_compression)) {
            const_byte_view cookie_view{};
            if (find_extension_value(hrr_extensions, 0x002C, cookie_view)) {
                cookie = byte_vector(cookie_view.data(), cookie_view.size());
            }
        }
        byte_vector ch2_extensions = base_extensions;
        if (variant != 12) {
            const byte_vector share = make_key_share_data();
            append_extension(ch2_extensions, 0x0033, share.data(), share.size());
        }
        if (variant == 10) {
            const byte_t wrong_cookie[2] = {0x01, 0x02};
            append_extension(ch2_extensions, 0x002C, wrong_cookie, sizeof(wrong_cookie));
        } else if (variant != 9) {
            append_extension(ch2_extensions, 0x002C, cookie.data(), cookie.size());
        }
        byte_vector ch2_record;
        const auto send_second_body = [&](const byte_vector& body) {
            const byte_vector message = build_handshake_message(1, body.view());
            ch2_record = make_tls_record(22, message.view(), 0x0301);
        };
        const auto make_second_body = [](const uint16_t legacy, const byte_vector& suites,
                                         const byte_vector& compression, const byte_vector& extensions) {
            byte_vector body;
            byte_writer writer(body);
            writer.write_be16(legacy);
            writer.write_bytes(byte_vector(32, 0x42));
            writer.write_u8(0);
            writer.write_be16(static_cast<uint16_t>(suites.size()));
            writer.write_bytes(suites);
            writer.write_u8(static_cast<uint8_t>(compression.size()));
            writer.write_bytes(compression);
            writer.write_be16(static_cast<uint16_t>(extensions.size()));
            writer.write_bytes(extensions);
            return body;
        };
        switch (variant) {
            case 0: {
                const byte_vector body = {0x03, 0x03};
                const byte_vector message = build_handshake_message(2, body.view());
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 1: {
                const byte_vector body = {0x03};
                const byte_vector message = build_handshake_message(1, body.view());
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 2: {
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector{0xAA},
                                                                       byte_vector{0x13, 0x01}, ch2_extensions);
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 3: {
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(),
                                                                       byte_vector{0x13, 0x01}, byte_vector{0xFF});
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 4: {
                byte_vector extensions = ch2_extensions;
                const byte_t padding[2] = {0x00, 0x01};
                append_extension(extensions, 0x0021, padding, sizeof(padding));
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(),
                                                                       byte_vector{0x13, 0x01}, extensions);
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 5: {
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x43), byte_vector(),
                                                                       byte_vector{0x13, 0x01}, ch2_extensions);
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 6:
            case 7:
            case 8:
            case 11: {
                byte_vector extensions;
                if (variant == 6) {
                    const byte_t versions[3] = {0x02, 0x03, 0x03};
                    append_extension(extensions, 0x002B, versions, sizeof(versions));
                    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
                    append_extension(extensions, 0x000A, groups, sizeof(groups));
                    const byte_t algorithms[8] = {0x00, 0x06, 0x08, 0x04, 0x04, 0x03, 0x04, 0x01};
                    append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
                } else {
                    const byte_t versions[3] = {0x02, 0x03, 0x04};
                    append_extension(extensions, 0x002B, versions, sizeof(versions));
                    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
                    append_extension(extensions, 0x000A, groups, sizeof(groups));
                    const byte_t algorithms[8] = {0x00, 0x06, 0x08, 0x04, 0x04, 0x03, 0x04, 0x01};
                    append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
                }
                const byte_vector share = make_key_share_data();
                append_extension(extensions, 0x0033, share.data(), share.size());
                append_extension(extensions, 0x002C, cookie.data(), cookie.size());
                if (variant == 7) {
                    byte_vector name;
                    byte_writer name_writer(name);
                    name_writer.write_u8(0);
                    name_writer.write_be16(9);
                    name_writer.write_bytes(reinterpret_cast<const byte_t*>("localhost"), 9);
                    byte_vector list;
                    byte_writer list_writer(list);
                    list_writer.write_be16(static_cast<uint16_t>(name.size()));
                    list_writer.write_bytes(name);
                    append_extension(extensions, 0x0000, list.data(), list.size());
                } else if (variant == 8) {
                    const byte_t algorithms[4] = {0x00, 0x02, 0x08, 0x04};
                    append_extension(extensions, 0x0032, algorithms, sizeof(algorithms));
                } else if (variant == 11) {
                    const byte_t dummy = 0;
                    append_extension(extensions, 0x002A, &dummy, 0);
                }
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(),
                                                                       byte_vector{0x13, 0x01}, extensions);
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
            case 15:
                send_second_body(byte_vector());
                break;
            case 16:
                send_second_body(byte_vector{0x03, 0x03});
                break;
            case 17:
                send_second_body(byte_vector{0x03, 0x03, 0x42, 0x42});
                break;
            case 18: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                send_second_body(body);
                break;
            }
            case 19: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                body.push_back(0x00);
                body.push_back(0x02);
                send_second_body(body);
                break;
            }
            case 20: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                body.push_back(0x00);
                body.push_back(0x02);
                body.push_back(0x13);
                body.push_back(0x01);
                send_second_body(body);
                break;
            }
            case 21: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                body.push_back(0x00);
                body.push_back(0x02);
                body.push_back(0x13);
                body.push_back(0x01);
                body.push_back(0x01);
                send_second_body(body);
                break;
            }
            case 22: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                body.push_back(0x00);
                body.push_back(0x02);
                body.push_back(0x13);
                body.push_back(0x01);
                body.push_back(0x01);
                body.push_back(0x00);
                send_second_body(body);
                break;
            }
            case 23: {
                byte_vector body{0x03, 0x03};
                body.insert(body.end(), 32, 0x42);
                body.push_back(0);
                body.push_back(0x00);
                body.push_back(0x02);
                body.push_back(0x13);
                body.push_back(0x01);
                body.push_back(0x01);
                body.push_back(0x00);
                body.push_back(0x00);
                body.push_back(0x04);
                send_second_body(body);
                break;
            }
            case 24: {
                byte_vector body = make_second_body(0x0303, byte_vector{0x13, 0x01}, byte_vector{0x00}, ch2_extensions);
                body.push_back(0xAA);
                send_second_body(body);
                break;
            }
            case 25:
                send_second_body(make_second_body(0x0304, byte_vector{0x13, 0x01}, byte_vector{0x00}, ch2_extensions));
                break;
            case 26:
                send_second_body(make_second_body(0x0303, byte_vector{0x13, 0x02}, byte_vector{0x00}, ch2_extensions));
                break;
            case 27:
                send_second_body(
                        make_second_body(0x0303, byte_vector{0x13, 0x01}, byte_vector{0x00, 0x00}, ch2_extensions));
                break;
            case 28: {
                byte_vector extensions = ch2_extensions;
                const byte_t alpn[5] = {0x00, 0x03, 0x02, 'h', '2'};
                append_extension(extensions, 0x0010, alpn, sizeof(alpn));
                send_second_body(make_second_body(0x0303, byte_vector{0x13, 0x01}, byte_vector{0x00}, extensions));
                break;
            }
            case 29: {
                byte_vector extensions;
                const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
                append_extension(extensions, 0x000A, groups, sizeof(groups));
                const byte_t algorithms[8] = {0x00, 0x06, 0x08, 0x04, 0x04, 0x03, 0x04, 0x01};
                append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
                const byte_vector share = make_key_share_data();
                append_extension(extensions, 0x0033, share.data(), share.size());
                append_extension(extensions, 0x002C, cookie.data(), cookie.size());
                send_second_body(make_second_body(0x0303, byte_vector{0x13, 0x01}, byte_vector{0x00}, extensions));
                break;
            }
            case 30: {
                byte_vector extensions;
                const byte_t versions[3] = {0x02, 0x03, 0x04};
                append_extension(extensions, 0x002B, versions, sizeof(versions));
                const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
                append_extension(extensions, 0x000A, groups, sizeof(groups));
                const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x01};
                append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
                const byte_vector share = make_key_share_data();
                append_extension(extensions, 0x0033, share.data(), share.size());
                append_extension(extensions, 0x002C, cookie.data(), cookie.size());
                send_second_body(make_second_body(0x0303, byte_vector{0x13, 0x01}, byte_vector{0x00}, extensions));
                break;
            }
            default: {
                const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(),
                                                                       byte_vector{0x13, 0x01}, ch2_extensions);
                ch2_record = make_tls_record(22, message.view(), 0x0301);
                break;
            }
        }
        client.send_all({reinterpret_cast<const char*>(ch2_record.data()), ch2_record.size()});
        client.set_receive_timeout(milliseconds(1500));
        byte_t reply_type = 0;
        byte_vector payload;
        if (receive_tls_record(client, reply_type, payload)) {
            result.reply_received = true;
            result.reply_type = reply_type;
            if (reply_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                result.alert = payload[1];
            } else if (reply_type == static_cast<byte_t>(tls_content_type::handshake) && payload.size() >= 1) {
                result.handshake_type = payload[0];
            }
        }
        client.close();
        stop.store(true);
        server_thread.join();
    }

    byte_vector make_tls13_sh_body(const uint16_t legacy_version, const uint16_t suite, const uint8_t compression,
                                   const byte_vector& session_id, const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(legacy_version);
        writer.write_bytes(byte_vector(32, 0x33));
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_be16(suite);
        writer.write_u8(compression);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    byte_vector make_tls13_sh_key_share_extension(const uint16_t group, const byte_vector& key_share) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(group);
        writer.write_be16(static_cast<uint16_t>(key_share.size()));
        writer.write_bytes(key_share);
        return data;
    }

    byte_vector make_tls13_sh_valid_extensions() {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        const byte_vector share_data = make_tls13_sh_key_share_extension(0x001D, byte_vector(32, 0x66));
        append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        return extensions;
    }

    struct tls13_server_hello_probe_result {
        bool connected{false};
        bool established{false};
        bool alert_received{false};
        byte_t alert{0};
        string error;
    };

    void probe_tls13_server_hello(const byte_vector& server_hello_body, const shared_ptr<tls_session>& session,
                                  const bool min_tls13, tls13_server_hello_probe_result& result) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                byte_t record_type = 0;
                byte_vector payload;
                if (!receive_tls_record(client, record_type, payload)) {
                    return;
                }
                byte_vector response_body = server_hello_body;
                if (payload.size() >= 4 + 35 && payload[0] == 1 && response_body.size() >= 35 &&
                    response_body[34] == 0) {
                    const size_t sid_length = payload[4 + 34];
                    if (payload.size() >= 4 + 35 + sid_length && sid_length <= 32) {
                        byte_vector patched;
                        for (size_t i = 0; i < 35; ++i) {
                            patched.push_back(response_body[i]);
                        }
                        patched[34] = static_cast<byte_t>(sid_length);
                        for (size_t i = 0; i < sid_length; ++i) {
                            patched.push_back(payload[4 + 35 + i]);
                        }
                        for (size_t i = 35; i < response_body.size(); ++i) {
                            patched.push_back(response_body[i]);
                        }
                        response_body = move(patched);
                    }
                }
                const byte_vector handshake = build_handshake_message(2, response_body.view());
                send_tls_record(client, 22, handshake.view());
                client.set_receive_timeout(milliseconds(1200));
                if (receive_tls_record(client, record_type, payload) &&
                    record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                    result.alert_received = true;
                    result.alert = payload[1];
                }
                return;
            }
        });
        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(ssl_verify::none);
        if (session) {
            context.enable_session_reuse(true);
        }
        if (min_tls13) {
            context.set_min_version(tls_version::tls_1_3);
        }
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            if (session) {
                stream.set_session(session);
            }
            result.established = stream.connect();
            result.error = stream.last_error();
        }
        stop.store(true);
        server_thread.join();
        socket.close();
    }

    struct tls13_hrr_probe_result {
        bool connected{false};
        bool established{false};
        bool alert_received{false};
        byte_t alert{0};
        string error;
    };

    void probe_tls13_client_hrr(const int variant, const bool min_tls13, tls13_hrr_probe_result& result) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                byte_t record_type = 0;
                byte_vector payload;
                if (!receive_tls_record(client, record_type, payload) || record_type != 22 || payload.size() < 4) {
                    return;
                }
                const size_t hello_length =
                        (static_cast<size_t>(payload[1]) << 16) | (static_cast<size_t>(payload[2]) << 8) | payload[3];
                client_hello_info info;
                if (hello_length + 4 != payload.size() ||
                    !parse_client_hello_info(const_byte_view(payload.data() + 4, hello_length), info)) {
                    return;
                }
                if (variant >= 15) {
                    byte_vector body;
                    const auto add_prefix = [&]() {
                        body.push_back(0x03);
                        body.push_back(0x03);
                        body.insert(body.end(), hello_retry_random_bytes,
                                    hello_retry_random_bytes + sizeof(hello_retry_random_bytes));
                        body.push_back(static_cast<byte_t>(info.session_id.size()));
                        body.insert(body.end(), info.session_id.begin(), info.session_id.end());
                    };
                    switch (variant) {
                        case 15:
                            break;
                        case 16:
                            body.push_back(0x03);
                            break;
                        case 17:
                            body.push_back(0x03);
                            body.push_back(0x03);
                            body.insert(body.end(), hello_retry_random_bytes,
                                        hello_retry_random_bytes + sizeof(hello_retry_random_bytes));
                            break;
                        case 18:
                            body.push_back(0x03);
                            body.push_back(0x03);
                            body.insert(body.end(), hello_retry_random_bytes,
                                        hello_retry_random_bytes + sizeof(hello_retry_random_bytes));
                            body.push_back(static_cast<byte_t>(info.session_id.size()));
                            body.insert(body.end(), info.session_id.begin(), info.session_id.end());
                            break;
                        case 19:
                            add_prefix();
                            body.push_back(0x13);
                            body.push_back(0x01);
                            break;
                        case 20:
                            add_prefix();
                            body.push_back(0x13);
                            body.push_back(0x01);
                            body.push_back(0x00);
                            break;
                        default:
                            break;
                    }
                    send_tls_record(client, 22, build_handshake_message(2, body.view()).view());
                    client.set_receive_timeout(milliseconds(1200));
                    if (receive_tls_record(client, record_type, payload) &&
                        record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                        result.alert_received = true;
                        result.alert = payload[1];
                    }
                    return;
                }
                byte_vector extensions;
                const byte_t versions_valid[2] = {0x03, 0x04};
                const byte_t versions_wrong[2] = {0x03, 0x03};
                const byte_t key_share_group[2] = {0x00, 0x1D};
                const byte_t cookie_data[2] = {0xCA, 0xFE};
                switch (variant) {
                    case 8:
                        append_extension(extensions, 0x002B, versions_valid, sizeof(versions_valid));
                        append_extension(extensions, 0x0033, key_share_group, sizeof(key_share_group));
                        {
                            const byte_t dummy = 0;
                            append_extension(extensions, 0x0010, &dummy, 0);
                        }
                        break;
                    case 9:
                        append_extension(extensions, 0x0033, key_share_group, sizeof(key_share_group));
                        break;
                    case 10:
                        append_extension(extensions, 0x002B, versions_wrong, sizeof(versions_wrong));
                        append_extension(extensions, 0x0033, key_share_group, sizeof(key_share_group));
                        break;
                    case 11:
                        append_extension(extensions, 0x002B, versions_valid, sizeof(versions_valid));
                        break;
                    case 12:
                        append_extension(extensions, 0x002B, versions_valid, sizeof(versions_valid));
                        append_extension(extensions, 0x0033, key_share_group, sizeof(key_share_group));
                        {
                            const byte_t dummy = 0;
                            append_extension(extensions, 0x002C, &dummy, 0);
                        }
                        break;
                    case 7:
                        extensions.push_back(0xFF);
                        break;
                    default:
                        append_extension(extensions, 0x002B, versions_valid, sizeof(versions_valid));
                        append_extension(extensions, 0x0033, key_share_group, sizeof(key_share_group));
                        if (variant == 13 || variant == 14) {
                            append_extension(extensions, 0x002C, cookie_data, sizeof(cookie_data));
                        }
                        break;
                }
                byte_vector hrr_body;
                byte_writer hrr_writer(hrr_body);
                hrr_writer.write_be16(variant == 3 ? 0x0301 : 0x0303);
                hrr_writer.write_bytes(byte_vector(hello_retry_random_bytes, hello_retry_random_bytes + 32));
                if (variant != 0) {
                    hrr_writer.write_u8(static_cast<uint8_t>(info.session_id.size()));
                    hrr_writer.write_bytes(info.session_id);
                    if (variant != 1) {
                        uint16_t cipher = 0x1301;
                        if (variant == 5 || variant == 6) {
                            cipher = 0xC02F;
                        }
                        hrr_writer.write_be16(cipher);
                        hrr_writer.write_u8(variant == 4 ? 1 : 0);
                        if (variant != 2) {
                            if (variant == 2) {
                                hrr_writer.write_be16(6);
                            } else {
                                hrr_writer.write_be16(static_cast<uint16_t>(extensions.size()));
                                hrr_writer.write_bytes(extensions);
                            }
                        } else {
                            hrr_writer.write_be16(6);
                            hrr_writer.write_bytes(byte_vector{0x00, 0x1D});
                        }
                    }
                }
                if (variant == 2) {
                    byte_vector truncated;
                    byte_writer writer(truncated);
                    writer.write_be16(0x0303);
                    writer.write_bytes(byte_vector(hello_retry_random_bytes, hello_retry_random_bytes + 32));
                    writer.write_u8(static_cast<uint8_t>(info.session_id.size()));
                    writer.write_bytes(info.session_id);
                    writer.write_be16(0x1301);
                    writer.write_u8(0);
                    writer.write_be16(6);
                    writer.write_bytes(byte_vector{0x00, 0x1D});
                    hrr_body = move(truncated);
                }
                byte_vector hrr_message = build_handshake_message(2, hrr_body.view());
                send_tls_record(client, 22, hrr_message.view());
                if (variant == 21) {
                    const byte_vector message = build_handshake_message(20, const_byte_view());
                    send_tls_record(client, 22, message.view());
                }
                if (variant == 13 || variant == 14) {
                    byte_vector next_payload;
                    if (!receive_tls_record(client, record_type, next_payload)) {
                        return;
                    }
                    if (variant == 13) {
                        send_tls_record(client, 22, hrr_message.view());
                    } else {
                        const byte_vector empty_body;
                        const byte_vector message = build_handshake_message(11, empty_body.view());
                        send_tls_record(client, 22, message.view());
                    }
                }
                client.set_receive_timeout(milliseconds(1200));
                if (receive_tls_record(client, record_type, payload) &&
                    record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                    result.alert_received = true;
                    result.alert = payload[1];
                }
                return;
            }
        });
        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(ssl_verify::none);
        if (min_tls13) {
            context.set_min_version(tls_version::tls_1_3);
        }
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            result.established = stream.connect();
            result.error = stream.last_error();
        }
        stop.store(true);
        server_thread.join();
        socket.close();
    }

    struct raw_handshake_message {
        byte_t type;
        byte_vector body;
    };

    struct tls12_client_flight_result {
        bool connected{false};
        bool established{false};
        bool alert_received{false};
        byte_t alert{0};
        string error;
    };

    void probe_tls12_client_flight(const vector<raw_handshake_message>& messages, const bool enable_ocsp,
                                   tls12_client_flight_result& result) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                byte_t record_type = 0;
                byte_vector payload;
                if (!receive_tls_record(client, record_type, payload)) {
                    return;
                }
                try {
                    for (const raw_handshake_message& message: messages) {
                        const byte_vector encoded = build_handshake_message(message.type, message.body.view());
                        send_tls_record(client, 22, encoded.view());
                    }
                } catch (...) {
                }
                client.set_receive_timeout(milliseconds(1500));
                if (receive_tls_record(client, record_type, payload) &&
                    record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                    result.alert_received = true;
                    result.alert = payload[1];
                }
                return;
            }
        });
        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(ssl_verify::none);
        context.set_max_version(tls_version::tls_1_2);
        if (enable_ocsp) {
            context.enable_ocsp_stapling();
        }
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            result.established = stream.connect();
            result.error = stream.last_error();
        }
        stop.store(true);
        server_thread.join();
        socket.close();
    }

    byte_vector make_tls12_certificate_body(const byte_vector& der) {
        byte_vector list;
        byte_writer writer(list);
        writer.write_be24(static_cast<uint32_t>(der.size()));
        writer.write_bytes(der);
        byte_vector body;
        byte_writer body_writer(body);
        body_writer.write_be24(static_cast<uint32_t>(list.size()));
        body_writer.write_bytes(list);
        return body;
    }

    byte_vector make_tls12_ske_body(const bool include_params, const bool include_signature_header,
                                    const bool include_signature, const byte_t curve_type = 3,
                                    const uint16_t curve = 0x001D, const uint16_t scheme = 0x0401,
                                    const uint8_t public_length = 32) {
        byte_vector body;
        byte_writer writer(body);
        if (include_params) {
            writer.write_u8(curve_type);
            writer.write_be16(curve);
            writer.write_u8(public_length);
            writer.write_bytes(byte_vector(public_length, 0x55));
        }
        if (include_signature_header) {
            writer.write_be16(scheme);
            writer.write_be16(static_cast<uint16_t>(include_signature ? 4 : 0));
            if (include_signature) {
                writer.write_bytes(byte_vector{0x01, 0x02, 0x03, 0x04});
            }
        }
        return body;
    }

    byte_vector resource_server_der() {
        byte_vector der;
        load_certificate_der(test::resource_path("crypto/ecc-dtls/server-rsa.crt"), der);
        return der;
    }

    bool resource_mtls_available() {
        return test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists() &&
               test::resource_path("crypto/ecc-dtls/server-rsa.key").exists() &&
               test::resource_path("crypto/ecc-dtls/client-rsa.crt").exists() &&
               test::resource_path("crypto/ecc-dtls/client-rsa.key").exists() &&
               test::resource_path("crypto/ecc-dtls/ca.crt").exists();
    }

    struct tls12_client_resume_result {
        bool connected{false};
        bool established{false};
        bool session_reused{false};
        bool alert_received{false};
        byte_t alert{0};
        string error;
    };

    void probe_tls12_client_resume(const shared_ptr<tls_session>& session, const int mode, const bool include_ems,
                                   tls12_client_resume_result& result) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                byte_t record_type = 0;
                byte_vector record_payload;
                if (!receive_tls_record(client, record_type, record_payload) || record_type != 22 ||
                    record_payload.size() < 4 || record_payload[0] != 1) {
                    return;
                }
                const size_t hello_length = (static_cast<size_t>(record_payload[1]) << 16) |
                                            (static_cast<size_t>(record_payload[2]) << 8) | record_payload[3];
                client_hello_info info;
                if (hello_length + 4 != record_payload.size() ||
                    !parse_client_hello_info(const_byte_view(record_payload.data() + 4, hello_length), info)) {
                    return;
                }
                const byte_vector server_random(32, 0x44);
                byte_vector sh_extensions;
                if (include_ems) {
                    const byte_t dummy = 0;
                    append_extension(sh_extensions, 0x0017, &dummy, 0);
                }
                byte_vector sh_body;
                byte_writer writer(sh_body);
                writer.write_be16(0x0303);
                writer.write_bytes(server_random);
                writer.write_u8(static_cast<uint8_t>(info.session_id.size()));
                writer.write_bytes(info.session_id);
                writer.write_be16(0xC02F);
                writer.write_u8(0);
                writer.write_be16(static_cast<uint16_t>(sh_extensions.size()));
                writer.write_bytes(sh_extensions);
                const byte_vector sh_message = build_handshake_message(2, sh_body.view());
                send_tls_record(client, 22, sh_message.view());
                if (mode <= 2) {
                    client.set_receive_timeout(milliseconds(1200));
                    if (receive_tls_record(client, record_type, record_payload) &&
                        record_type == static_cast<byte_t>(tls_content_type::alert) && record_payload.size() == 2) {
                        result.alert_received = true;
                        result.alert = record_payload[1];
                    }
                    return;
                }
                constexpr byte_t ccs = 1;
                if (mode == 3) {
                    byte_vector alert_body = {0x02, 0x28};
                    send_tls_record(client, 21, const_byte_view(alert_body.data(), alert_body.size()));
                    client.set_receive_timeout(milliseconds(1200));
                    if (receive_tls_record(client, record_type, record_payload) &&
                        record_type == static_cast<byte_t>(tls_content_type::alert) && record_payload.size() == 2) {
                        result.alert_received = true;
                        result.alert = record_payload[1];
                    }
                    return;
                }
                byte_vector transcript = record_payload;
                transcript.insert(transcript.end(), sh_message.begin(), sh_message.end());
                const byte_vector master(session->secret().begin(), session->secret().end());
                const tls_hash hash = tls_hash::sha256;
                const tls_cipher_traits traits = cipher_traits(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
                byte_vector seed = server_random;
                seed.insert(seed.end(), info.random);
                const byte_vector key_block =
                        tls12_prf(hash, master.view(), "key expansion", seed.view(), traits.key_length * 2 + 4 * 2);
                tls_traffic_keys server_keys{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(),
                                             byte_vector()};
                server_keys.key.assign(key_block.begin() + static_cast<ptrdiff_t>(traits.key_length),
                                       key_block.begin() + static_cast<ptrdiff_t>(traits.key_length * 2));
                server_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(traits.key_length * 2 + 4),
                                      key_block.begin() + static_cast<ptrdiff_t>(traits.key_length * 2 + 8));
                send_tls_record(client, 20, const_byte_view(&ccs, 1));
                tls_record_layer server_write;
                server_write.init(tls_version::tls_1_2, server_keys, false);
                const byte_vector transcript_digest = tls_hash_digest(hash, transcript.view());
                const byte_vector server_finished =
                        tls12_prf(hash, master.view(), "server finished", transcript_digest.view(), 12);
                byte_vector finished_message;
                if (mode == 4) {
                    const byte_vector body = {0, 0, 0, 0};
                    finished_message = build_handshake_message(11, body.view());
                } else if (mode == 5) {
                    const byte_vector body(12, 0x00);
                    finished_message = build_handshake_message(20, body.view());
                } else {
                    finished_message = build_handshake_message(20, server_finished.view());
                }
                const byte_vector sealed = server_write.seal(tls_content_type::handshake, finished_message.view());
                send_tls_record(client, 22, sealed.view());
                if (mode == 6) {
                    client.set_receive_timeout(milliseconds(1200));
                    (void) receive_tls_record(client, record_type, record_payload);
                    (void) receive_tls_record(client, record_type, record_payload);
                }
                return;
            }
        });
        ssl_context context(ssl_method::tls_client);
        context.set_verify_mode(ssl_verify::none);
        context.set_max_version(tls_version::tls_1_2);
        context.enable_tls12_short_connection_acceleration(true);
        context.enable_session_reuse(true);
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            stream.set_session(session);
            result.established = stream.connect();
            result.error = stream.last_error();
            result.session_reused = stream.session_reused();
        }
        stop.store(true);
        server_thread.join();
        socket.close();
    }

    shared_ptr<tls_session> make_tls12_resume_session(const byte_t ems_flag, const byte_t secret_byte,
                                                      const bool invalid_peer_chain = false) {
        const byte_vector id = byte_vector(32, 0x5A);
        const byte_vector secret = byte_vector(secret_byte == 0 ? 32 : 48, secret_byte == 0 ? 0x3C : 0x5A);
        const optional<tls_session> created = tls_session::create(
                tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, id.view(), secret.view(),
                const_byte_view(), system_clock::now(), seconds(3600), ems_flag != 0);
        if (!created) {
            return nullptr;
        }
        tls_session session = *created;
        if (invalid_peer_chain) {
            vector<byte_vector> bad_chain;
            bad_chain.push_back(byte_vector{0x01, 0x02, 0x03});
            session = session.with_peer_certificates(bad_chain);
        }
        return make_shared<tls_session>(session);
    }

    byte_vector tls12_valid_client_extensions() {
        byte_vector extensions;
        {
            const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
            append_extension(extensions, 0x000A, groups, sizeof(groups));
        }
        {
            const byte_t algorithms[6] = {0x00, 0x04, 0x04, 0x01, 0x04, 0x03};
            append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        }
        {
            const byte_t formats[2] = {0x01, 0x00};
            append_extension(extensions, 0x000B, formats, sizeof(formats));
        }
        {
            const byte_t dummy = 0;
            append_extension(extensions, 0x0017, &dummy, 0);
        }
        return extensions;
    }

    byte_vector tls12_valid_client_hello_record() {
        return make_custom_client_hello_record(byte_vector(32, 0x42), byte_vector(), byte_vector{0xC0, 0x2F}, 1,
                                               byte_vector{0x00}, tls12_valid_client_extensions());
    }

    byte_vector tls12_handshake_record(const byte_t type, const byte_vector& body) {
        const byte_vector message = build_handshake_message(type, body.view());
        return make_tls_record(22, message.view(), 0x0303);
    }

    byte_vector resource_client_der() {
        byte_vector der;
        load_certificate_der(test::resource_path("crypto/ecc-dtls/client-rsa.crt"), der);
        return der;
    }

    struct tls12_server_raw_flight_result {
        bool connected{false};
        bool reached_server_hello_done{false};
        bool alert_received{false};
        byte_t alert{0};
        byte_vector server_hello_extensions;
    };

    void probe_tls12_server_raw_flight(ssl_context& context, const byte_vector& hello_record,
                                       const vector<byte_vector>& records, tls12_server_raw_flight_result& result) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        acceptor.set_nonblocking(true);
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return;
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
                    socket.init_server_ssl(context, milliseconds(2500));
                } catch (...) {
                }
                return;
            }
        });
        tcp_socket client;
        client.open();
        result.connected = client.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            try {
                client.send_all({reinterpret_cast<const char*>(hello_record.data()), hello_record.size()});
                client.set_receive_timeout(milliseconds(2000));
                bool done = false;
                for (int attempt = 0; attempt < 10 && !done; ++attempt) {
                    byte_t record_type = 0;
                    byte_vector payload;
                    if (!receive_tls_record(client, record_type, payload)) {
                        break;
                    }
                    if (record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                        result.alert_received = true;
                        result.alert = payload[1];
                        done = true;
                        break;
                    }
                    if (record_type == static_cast<byte_t>(tls_content_type::handshake) && payload.size() >= 4 &&
                        payload[0] == 2) {
                        const size_t hello_length = (static_cast<size_t>(payload[1]) << 16) |
                                                    (static_cast<size_t>(payload[2]) << 8) | payload[3];
                        if (hello_length + 4 <= payload.size()) {
                            const_byte_view random{};
                            const_byte_view server_extensions{};
                            uint16_t cipher = 0;
                            uint8_t compression = 0;
                            if (parse_server_hello_body(const_byte_view(payload.data() + 4, hello_length), random,
                                                        server_extensions, cipher, compression)) {
                                result.server_hello_extensions.assign(server_extensions.begin(),
                                                                      server_extensions.end());
                            }
                        }
                    }
                    if (record_type == static_cast<byte_t>(tls_content_type::handshake) && payload.size() >= 4 &&
                        payload[0] == 14) {
                        result.reached_server_hello_done = true;
                        break;
                    }
                }
                if (result.reached_server_hello_done) {
                    for (const byte_vector& record: records) {
                        client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
                    }
                    if (!records.empty()) {
                        byte_t record_type = 0;
                        byte_vector payload;
                        if (receive_tls_record(client, record_type, payload) &&
                            record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
                            result.alert_received = true;
                            result.alert = payload[1];
                        }
                    }
                }
            } catch (...) {
            }
        }
        stop.store(true);
        server_thread.join();
        client.close();
    }

    byte_vector make_tls12_client_key_exchange_body() {
        byte_vector body;
        body.push_back(32);
        body.insert(body.end(), byte_vector(32, 0x55));
        return body;
    }

    struct partial_client_probe_result {
        bool connected{false};
        bool established{false};
        bool alert_received{false};
        byte_t alert{0};
        string error;
    };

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

    void run_partial_client(const fake_tls13_partial_options& options, const bool verify_none, const string& sni,
                            const path* client_cert, const path* client_key, partial_client_probe_result& result) {
        fake_tls13_partial_server server(options);
        if (!server.valid()) {
            return;
        }
        server.start();
        ssl_context context(ssl_method::tls_client);
        if (verify_none) {
            context.set_verify_mode(ssl_verify::none);
        }
        context.set_min_version(tls_version::tls_1_3);
        if (client_cert != nullptr && client_key != nullptr) {
            if (!context.load_certificate(*client_cert, *client_key)) {
                server.finish();
                return;
            }
        }
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(server.endpoint(), milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            if (!sni.empty()) {
                stream.set_sni_hostname(sni);
            }
            result.established = stream.connect();
            result.error = stream.last_error();
        }
        socket.close();
        server.finish();
        result.alert_received = server.result().received_alert;
        result.alert = server.result().alert_description;
    }

    byte_vector make_raw_certificate_body(const byte_vector& certificate_list) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(static_cast<uint32_t>(certificate_list.size()));
        writer.write_bytes(certificate_list);
        return body;
    }

    byte_vector make_raw_certificate_request_body(const byte_vector& extensions) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    string server_record_error(ssl_context& context, const byte_vector& record) {
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        if (!endpoint) {
            return string();
        }
        string error;
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(context, milliseconds(1500));
            } catch (const ssl_exception& e) {
                error = e.what();
            } catch (...) {
            }
        });
        tcp_socket client;
        client.open();
        if (client.connect(*endpoint, milliseconds(5000))) {
            try {
                client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
            } catch (...) {
            }
            this_thread::sleep_for(milliseconds(50));
            client.close();
        }
        server_thread.join();
        return error;
    }

    byte_vector server_rsa_ocsp_hex(const string_view hex) {
        const optional<byte_vector> decoded = from_hex(hex);
        return decoded ? *decoded : byte_vector();
    }

    const byte_vector& server_rsa_ocsp_good() {
        static const byte_vector value = server_rsa_ocsp_hex(
                "308201410a0100a082013a3082013606092b060105050730010104820127308201233081cba121301f311d301b06035504030c"
                "144e65466f7263652044544c532054657374204341180f32303236313232363034323432315a3081943081913069300d060960"
                "864801650304020105000420489e562b16ac5ae3cb5151c08c8dd085047add9ac768672c76a2dce50f2fdbd004204313c3fc8c"
                "1e02ec9d34e804a37eff2e5003cb224c0844eafb2267fbfc66a92f02142fa1ceae0497369f774e8014c0239810187d63fd8000"
                "180f32303230303130313030303030305aa011180f32303335303130313030303030305a300a06082a8648ce3d040302034700"
                "304402207ffc880efd0236b71dd02665268353bc32ca976f9efc3ab2d7948dee6bceda93022027fd266e3e54ad50ab22fa3e36"
                "30e694179254431721fe0644e53a4511bbf91e");
        return value;
    }

    const byte_vector& server_rsa_ocsp_revoked() {
        static const byte_vector value = server_rsa_ocsp_hex(
                "308201570a0100a08201503082014c06092b06010505073001010482013d308201393081e1a121301f311d301b06035504030c"
                "144e65466f7263652044544c532054657374204341180f32303236313232363034323432315a3081aa3081a73069300d060960"
                "864801650304020105000420489e562b16ac5ae3cb5151c08c8dd085047add9ac768672c76a2dce50f2fdbd004204313c3fc8c"
                "1e02ec9d34e804a37eff2e5003cb224c0844eafb2267fbfc66a92f02142fa1ceae0497369f774e8014c0239810187d63fda116"
                "180f32303232303130313030303030305aa0030a0101180f32303230303130313030303030305aa011180f3230333530313031"
                "3030303030305a300a06082a8648ce3d04030203470030440220013805eca53cec4db24f1eb3c95de746f36466deae8e90a8a0"
                "fda299da459357022038b2f932f991076d00c3082868e2a596c96370476257b80e9da9145372ae7190");
        return value;
    }

    const byte_vector& server_rsa_ocsp_expired() {
        static const byte_vector value = server_rsa_ocsp_hex(
                "308201410a0100a082013a3082013606092b060105050730010104820127308201233081cba121301f311d301b06035504030c"
                "144e65466f7263652044544c532054657374204341180f32303236313232363034323432315a3081943081913069300d060960"
                "864801650304020105000420489e562b16ac5ae3cb5151c08c8dd085047add9ac768672c76a2dce50f2fdbd004204313c3fc8c"
                "1e02ec9d34e804a37eff2e5003cb224c0844eafb2267fbfc66a92f02142fa1ceae0497369f774e8014c0239810187d63fd8000"
                "180f32303230303130313030303030305aa011180f32303231303130313030303030305a300a06082a8648ce3d040302034700"
                "30440220514c66a222e5b02fb4cfd07493612fe3a7d3a3b9abea3875e2415b9a3acf7d5d02202fd42a847c352d8b24b04ca51f"
                "17482dda367c00db7e2f85be8590e0f18fbdaf");
        return value;
    }

    const byte_vector& server_rsa_ocsp_unknown() {
        static const byte_vector value = server_rsa_ocsp_hex(
                "308201420a0100a082013b3082013706092b060105050730010104820128308201243081cba121301f311d301b06035504030c"
                "144e65466f7263652044544c532054657374204341180f32303236313232363034323432315a3081943081913069300d060960"
                "864801650304020105000420489e562b16ac5ae3cb5151c08c8dd085047add9ac768672c76a2dce50f2fdbd004204313c3fc8c"
                "1e02ec9d34e804a37eff2e5003cb224c0844eafb2267fbfc66a92f02142fa1ceae0497369f774e8014c0239810187d63fd8200"
                "180f32303230303130313030303030305aa011180f32303335303130313030303030305a300a06082a8648ce3d040302034800"
                "304502205720cb24f28ea345bb8c3001aa25954c24c34b624ff58c7947553402e763943a022100f63618c68b2e7b51d576b895"
                "916a0dd02919f3ebe1186e22c069694fbc787186");
        return value;
    }

    const byte_vector& server_rsa_ocsp_ca_good() {
        static const byte_vector value = server_rsa_ocsp_hex(
                "308201410a0100a082013a3082013606092b060105050730010104820127308201233081cba121301f311d301b06035504030c"
                "144e65466f7263652044544c532054657374204341180f32303236313232363034323432315a3081943081913069300d060960"
                "864801650304020105000420489e562b16ac5ae3cb5151c08c8dd085047add9ac768672c76a2dce50f2fdbd004204313c3fc8c"
                "1e02ec9d34e804a37eff2e5003cb224c0844eafb2267fbfc66a92f02145e2dd4685bc5a7f8d317574e049b44f51ba7008b8000"
                "180f32303230303130313030303030305aa011180f32303335303130313030303030305a300a06082a8648ce3d040302034700"
                "304402204f326efdf08c6ba78ce3ca62084d4f3b5f56cb22b870e95e0f31b9c7d20a2f09022068cc38b35a2105be95665a357d"
                "405e930f0206175114d3e3e128738107762a9d");
        return value;
    }

    struct tls_ocsp_handshake_result {
        bool connected{false};
        bool established{false};
        bool verified{false};
        size_t peer_ocsp_response_count{0};
        string error;
        fake_tls12_server_result tls12_server;
        fake_tls13_server_result tls13_server;
    };

    bool run_tls12_ocsp_handshake(const bool verify_peer, const bool enable_stapling, const bool capture_alert,
                                  const byte_vector& response, tls_ocsp_handshake_result& result,
                                  const bool require_stapling = false,
                                  const ssl_revocation_policy policy = ssl_revocation_policy::strict) {
        const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
        const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
        const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
        if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
            return false;
        }
        byte_vector certificate_der;
        private_key key;
        if (!load_certificate_der(cert_path, certificate_der) || !load_private_key(key_path, key)) {
            return false;
        }
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(verify_peer ? ssl_verify::peer : ssl_verify::none);
        if (verify_peer && !client_context.load_verify_locations(ca_path, path())) {
            return false;
        }
        client_context.set_max_version(tls_version::tls_1_2);
        if (require_stapling) {
            client_context.require_ocsp_stapling();
        } else if (enable_stapling) {
            client_context.enable_ocsp_stapling();
        }
        client_context.set_revocation_policy(policy);
        fake_tls12_server_options options;
        options.send_certificate_status = !response.empty();
        if (options.send_certificate_status) {
            options.certificate_status_body = make_certificate_status_body(response.view());
        }
        options.capture_client_alert = capture_alert;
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
                serve_fake_tls12_server(move(*pending), options, certificate_der, key, result.tls12_server);
                return;
            }
        });
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(client_context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            result.established = stream.connect();
            result.error = stream.last_error();
            result.verified = stream.verify_peer();
            result.peer_ocsp_response_count = stream.peer_ocsp_responses().size();
        }
        stop.store(true);
        server_thread.join();
        return true;
    }

    bool run_tls13_ocsp_handshake(const bool verify_peer, const bool enable_stapling, const bool capture_alert,
                                  const byte_vector& response, tls_ocsp_handshake_result& result,
                                  const bool require_stapling = false,
                                  const ssl_revocation_policy policy = ssl_revocation_policy::strict) {
        const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
        const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
        const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
        if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
            return false;
        }
        byte_vector certificate_der;
        private_key key;
        if (!load_certificate_der(cert_path, certificate_der) || !load_private_key(key_path, key)) {
            return false;
        }
        const byte_vector entry_extension =
                response.empty() ? byte_vector() : ocsp_status_request_extension(response.view());
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(verify_peer ? ssl_verify::peer : ssl_verify::none);
        if (verify_peer && !client_context.load_verify_locations(ca_path, path())) {
            return false;
        }
        client_context.set_min_version(tls_version::tls_1_3);
        client_context.set_max_version(tls_version::tls_1_3);
        if (require_stapling) {
            client_context.require_ocsp_stapling();
        } else if (enable_stapling) {
            client_context.enable_ocsp_stapling();
        }
        client_context.set_revocation_policy(policy);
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
                tls13_state state;
                tcp_socket client = move(*pending);
                if (!fake_tls13_server_accept(client, state)) {
                    return;
                }
                result.tls13_server.handshake_started = true;
                (void) fake_tls13_server_finish(client, state, certificate_der, key, result.tls13_server,
                                                entry_extension);
                return;
            }
        });
        tcp_socket socket;
        socket.open();
        result.connected = socket.connect(*endpoint, milliseconds(5000));
        if (result.connected) {
            ssl_stream stream(client_context);
            stream.set_fd(socket.native_handle());
            stream.set_peer_identity("localhost");
            result.established = stream.connect();
            result.error = stream.last_error();
            result.verified = stream.verify_peer();
            result.peer_ocsp_response_count = stream.peer_ocsp_responses().size();
        }
        stop.store(true);
        server_thread.join();
        return true;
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
    const milliseconds age_add = 0xFFFFF000U;
    EXPECT_EQ(tls_obfuscated_ticket_age(age_add, -1), age_add);
    const auto obfuscated = tls_obfuscated_ticket_age(age_add, 1500);
    EXPECT_EQ(obfuscated, age_add + milliseconds{1500U});
    EXPECT_TRUE(tls_ticket_age_valid(obfuscated, age_add, 1500, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, 1500 + 120000, 60000));
    EXPECT_FALSE(tls_ticket_age_valid(obfuscated, age_add, -5, 60000));
    const milliseconds wrapped = tls_obfuscated_ticket_age(0xFFFFFF00U, 512);
    EXPECT_TRUE(tls_ticket_age_valid(wrapped, 0xFFFFFF00U, 512, 1000));
}

TEST(TlsResidualTest, SessionCarriesAgeAddAndClientCertificateFingerprint) {
    const optional<tls_session> session =
            make_session(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, 0x12345678U, true);
    ASSERT_TRUE(session.has_value());
    EXPECT_EQ(session->age_add().count(), 0x12345678U);
    ASSERT_EQ(session->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(session->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector serialized = session->serialize();
    const optional<tls_session> restored = tls_session::deserialize(serialized.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->age_add().count(), 0x12345678U);
    ASSERT_EQ(restored->client_certificate_fingerprint().size(), 32u);
    EXPECT_EQ(restored->client_certificate_fingerprint()[0], 0x7c);

    const byte_vector secret = byte_vector(32, 0x33);
    const byte_vector invalid_fingerprint = byte_vector(17, 0x44);
    EXPECT_FALSE(tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                     secret.view(), const_byte_view(), system_clock::now(), seconds(60), false, 0,
                                     invalid_fingerprint.view())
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
    const optional<tls_session> expired = tls_session::create(
            tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, const_byte_view(), secret.view(),
            const_byte_view(), system_clock::now() - time_cast<system_clock::duration>(seconds(120)), seconds(60));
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
    const milliseconds connect_timeout = running_on_valgrind() ? milliseconds(10000) : milliseconds(1000);
    const milliseconds handshake_timeout = running_on_valgrind() ? milliseconds(15000) : milliseconds(1500);
    ssl_socket wrong;
    wrong.open();
    ASSERT_TRUE(wrong.connect(endpoint, connect_timeout));
    EXPECT_THROW(wrong.init_client_ssl(trust, "wrong.example", nullptr, handshake_timeout, "localhost"), ssl_exception);
    EXPECT_FALSE(wrong.is_open());
    ssl_socket correct;
    correct.open();
    ASSERT_TRUE(correct.connect(endpoint, connect_timeout));
    EXPECT_NO_THROW(correct.init_client_ssl(trust, "127.0.0.1", nullptr, handshake_timeout));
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
    const milliseconds connect_timeout = running_on_valgrind() ? milliseconds(10000) : milliseconds(1000);
    const milliseconds handshake_timeout = running_on_valgrind() ? milliseconds(15000) : milliseconds(1500);
    ssl_socket legacy;
    legacy.open();
    ASSERT_TRUE(legacy.connect(endpoint, connect_timeout));
    EXPECT_THROW(legacy.init_client_ssl(tls12, "localhost", nullptr, handshake_timeout), ssl_exception);
    ssl_context tls13(ssl_method::tls_client);
    tls13.set_verify_mode(ssl_verify::none);
    tls13.set_min_version(tls_version::tls_1_3);
    ssl_socket current;
    current.open();
    ASSERT_TRUE(current.connect(endpoint, connect_timeout));
    ASSERT_NO_THROW(current.init_client_ssl(tls13, "localhost", nullptr, handshake_timeout));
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
    const milliseconds connect_timeout = running_on_valgrind() ? milliseconds(10000) : milliseconds(1000);
    const milliseconds handshake_timeout = running_on_valgrind() ? milliseconds(15000) : milliseconds(1500);
    ssl_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(ip_address::loopback(server.port()), connect_timeout));
    ASSERT_NO_THROW(socket.init_client_ssl(client_context, "localhost", nullptr, handshake_timeout));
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
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !server_key_path.exists() || !client_cert_path.exists() ||
        !client_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    server_context.require_client_certificate();
    server_context.set_revocation_policy(ssl_revocation_policy::strict);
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
    ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));
    client_context.enable_session_reuse(true);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost"));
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
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", exported));
    EXPECT_TRUE(client.get_ssl_stream().session_reused());
    client.close();
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls12MutualAuthSessionIsNotResumed) {
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !server_key_path.exists() || !client_cert_path.exists() ||
        !client_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.require_client_certificate();
    server_context.set_revocation_policy(ssl_revocation_policy::strict);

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
    ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost"));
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
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", exported));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    stop.store(true);
    server_thread.join();
}


TEST(TlsResidualTest, Tls13TicketIssuedWithoutClientCertificateFallsBackToFullHandshake) {
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !server_key_path.exists() || !client_cert_path.exists() ||
        !client_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    server_context.set_revocation_policy(ssl_revocation_policy::strict);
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
    ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));
    client_context.enable_session_reuse(true);

    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost"));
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
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", exported));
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
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !server_key_path.exists() || !client_cert_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    byte_vector certificate_der;
    ASSERT_TRUE(load_certificate_der(client_cert_path, certificate_der));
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
        ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
        ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
        server_context.require_client_certificate();
        server_context.set_revocation_policy(ssl_revocation_policy::strict);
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
        options.signature_algorithms = {0x0401, 0x0804, 0x0403};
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
    options.signature_algorithms = {0x0401, 0x0804, 0x0403};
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

TEST(TlsResidualTest, Tls13ServerSendsIndexedOcspStaplingResponses) {
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    const byte_vector revoked = server_rsa_ocsp_revoked();
    ASSERT_FALSE(good.empty());
    ASSERT_FALSE(revoked.empty());
    string cert_pem;
    string key_pem;
    ASSERT_TRUE(read_text_file(rsa_cert_path, cert_pem));
    ASSERT_TRUE(read_text_file(rsa_key_path, key_pem));

    string chain_pem = cert_pem;
    chain_pem.append("\n");
    chain_pem.append(cert_pem);
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    for (int mode = 0; mode < 2; ++mode) {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(rsa_cert_path, rsa_key_path));
        ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(default_context.load_verify_locations(ca_path, path()));
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(special_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_ca_good();
    ASSERT_FALSE(good.empty());
    string cert_pem;
    string key_pem;
    string ca_pem;
    ASSERT_TRUE(read_text_file(rsa_cert_path, cert_pem));
    ASSERT_TRUE(read_text_file(rsa_key_path, key_pem));
    ASSERT_TRUE(read_text_file(ca_path, ca_pem));
    string chain_pem = cert_pem;
    chain_pem.append("\n");
    chain_pem.append(ca_pem);
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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

TEST(TlsResidualTest, Tls13ServerSendsEmptyCertificateRequestContext) {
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
    options.signature_algorithms = {0x0401, 0x0804, 0x0403};
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.certificate_request_seen);
    EXPECT_TRUE(result.certificate_request_context.empty());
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists() || !rsa_cert_path.exists() || !rsa_key_path.exists() ||
        !ca_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists() || !rsa_cert_path.exists() || !rsa_key_path.exists() ||
        !ca_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(rsa_cert_path, rsa_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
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
    const vector<record_case> cases{
            {"plaintext_http", text_bytes("GET /"), static_cast<byte_t>(tls_alert::protocol_version)},
            {"unknown_content_type", byte_vector{0x47, 0x03, 0x03, 0x00, 0x20},
             static_cast<byte_t>(tls_alert::unexpected_message)},
            {"bad_record_version", byte_vector{0x16, 0x02, 0x00, 0x00, 0x20},
             static_cast<byte_t>(tls_alert::protocol_version)},
            {"bad_record_minor", byte_vector{0x16, 0x03, 0x05, 0x00, 0x20},
             static_cast<byte_t>(tls_alert::protocol_version)},
            {"application_data_before_client_hello",
             make_tls_record(static_cast<byte_t>(tls_content_type::application_data), byte_vector(4, 0xCD).view(),
                             0x0303),
             static_cast<byte_t>(tls_alert::unexpected_message)},
            {"change_cipher_spec_before_client_hello",
             make_tls_record(static_cast<byte_t>(tls_content_type::change_cipher_spec), byte_vector{0x01}.view(),
                             0x0303),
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

TEST(TlsResidualTest, Tls13ClientRejectsMalformedServerHelloVariants) {
    struct sh_case {
        const char* name;
        byte_vector body;
        byte_t alert;
        const char* error;
        bool with_session;
    };
    vector<sh_case> cases;
    {
        byte_vector body;
        body.push_back(0x03);
        body.push_back(0x03);
        body.push_back(0x01);
        cases.push_back({"truncated_prefix", body, 47, "malformed ServerHello", false});
    }
    {
        byte_vector body;
        const byte_t version[2] = {0x03, 0x03};
        body.insert(body.end(), version, version + 2);
        const byte_vector random(32, 0x33);
        body.insert(body.end(), random.begin(), random.end());
        body.push_back(1);
        cases.push_back({"truncated_session", body, 47, "malformed ServerHello", false});
    }
    {
        byte_vector body;
        const byte_t version[2] = {0x03, 0x03};
        body.insert(body.end(), version, version + 2);
        const byte_vector random(32, 0x33);
        body.insert(body.end(), random.begin(), random.end());
        body.push_back(0);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(0);
        body.push_back(0);
        body.push_back(4);
        body.push_back(0x00);
        body.push_back(0x2B);
        cases.push_back({"truncated_extensions", body, 47, "malformed ServerHello", false});
    }
    {
        const byte_vector extensions = make_tls13_sh_valid_extensions();
        cases.push_back({"non_null_compression", make_tls13_sh_body(0x0303, 0x1301, 1, byte_vector(), extensions), 40,
                         "compression", false});
        cases.push_back({"unsupported_cipher", make_tls13_sh_body(0x0303, 0x1234, 0, byte_vector(), extensions), 47,
                         "unsupported cipher", false});
        cases.push_back({"unoffered_cipher", make_tls13_sh_body(0x0303, 0xC02F, 0, byte_vector(), extensions), 47,
                         "not offer", false});
        cases.push_back({"session_echo_mismatch", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector{0xAA}, extensions),
                         47, "legacy_session_id echo mismatch", false});
    }
    {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        const byte_vector share_data = make_tls13_sh_key_share_extension(0x001D, byte_vector(32, 0x66));
        append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        extensions.insert(extensions.end(), {0x00, 0x00, 0x00});
        cases.push_back({"malformed_extensions", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 47,
                         "malformed ServerHello extensions", false});
    }
    {
        byte_vector extensions = make_tls13_sh_valid_extensions();
        const byte_t dummy = 0;
        append_extension(extensions, 0x1234, &dummy, 0);
        cases.push_back({"unrequested_extension", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 110,
                         "unrequested extension", false});
    }
    {
        byte_vector extensions;
        const byte_t short_version[1] = {0x03};
        append_extension(extensions, 0x002B, short_version, sizeof(short_version));
        const byte_vector share_data = make_tls13_sh_key_share_extension(0x001D, byte_vector(32, 0x66));
        append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        cases.push_back({"malformed_version_length", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions),
                         40, "did not select TLS 1.3", false});
    }
    {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x03};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        cases.push_back({"unsupported_version_value", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions),
                         70, "unsupported TLS version", false});
    }
    {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        cases.push_back({"missing_key_share", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 47,
                         "missing key_share", false});
        const byte_t malformed_share[2] = {0x00, 0x1D};
        append_extension(extensions, 0x0033, malformed_share, sizeof(malformed_share));
        cases.push_back({"malformed_key_share_header", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions),
                         47, "malformed key_share", false});
    }
    {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        const byte_t truncated_share[4] = {0x00, 0x1D, 0x00, 0x20};
        append_extension(extensions, 0x0033, truncated_share, sizeof(truncated_share));
        cases.push_back({"truncated_key_share", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 47,
                         "malformed key_share", false});
    }
    {
        byte_vector extensions;
        const byte_t versions[2] = {0x03, 0x04};
        append_extension(extensions, 0x002B, versions, sizeof(versions));
        const byte_vector share_data = make_tls13_sh_key_share_extension(0x0017, byte_vector(32, 0x66));
        append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        cases.push_back({"unsupported_key_share_group",
                         make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 47,
                         "unsupported key share group", false});
    }
    {
        byte_vector extensions = make_tls13_sh_valid_extensions();
        const byte_t invalid_selection[2] = {0x00, 0x01};
        append_extension(extensions, 0x0029, invalid_selection, sizeof(invalid_selection));
        cases.push_back({"invalid_psk_selection", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions), 47,
                         "invalid pre_shared_key selection", true});
    }
    for (const sh_case& item: cases) {
        SCOPED_TRACE(item.name);
        shared_ptr<tls_session> session;
        if (item.with_session) {
            const optional<tls_session> created = make_session();
            ASSERT_TRUE(created.has_value());
            session = make_shared<tls_session>(*created);
        }
        tls13_server_hello_probe_result result;
        probe_tls13_server_hello(item.body, session, true, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.error << " vs " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
    {
        const byte_vector legacy_hello = build_server_hello_body(0x0303, 0xC02F, byte_vector());
        tls13_server_hello_probe_result result;
        probe_tls13_server_hello(legacy_hello, nullptr, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected TLS 1.2 while min_version is TLS 1.3"), string::npos)
                << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::protocol_version));
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedHelloRetryRequests) {
    struct hrr_case {
        const char* name;
        int variant;
        byte_t alert;
        const char* error;
        bool min_tls13;
    };
    const hrr_case cases[] = {
            {"truncated_before_session", 0, 47, "malformed HelloRetryRequest", true},
            {"truncated_before_cipher", 1, 47, "malformed HelloRetryRequest", true},
            {"truncated_extensions", 2, 47, "malformed HelloRetryRequest", true},
            {"unsupported_legacy_version", 3, 70, "unsupported TLS legacy version", true},
            {"invalid_compression", 4, 47, "invalid HelloRetryRequest", true},
            {"unoffered_cipher", 5, 47, "unoffered cipher suite", true},
            {"non_tls13_cipher", 6, 40, "non-TLS 1.3 cipher suite", false},
            {"malformed_extensions", 7, 47, "malformed HelloRetryRequest extensions", true},
            {"unrequested_extension", 8, 110, "unrequested extension", true},
            {"missing_supported_versions", 9, 40, "did not select TLS 1.3", true},
            {"unsupported_tls_version", 10, 70, "unsupported TLS version", true},
            {"unsupported_key_share_group", 11, 47, "unsupported key share group", true},
            {"empty_cookie", 12, 47, "malformed HelloRetryRequest cookie", true},
            {"second_hello_retry_request", 13, 40, "second HelloRetryRequest", true},
            {"unexpected_message_after_retry", 14, 10, "expected ServerHello after HelloRetryRequest", true},
            {"missing_session_length", 17, 47, "malformed HelloRetryRequest", true},
            {"missing_cipher", 18, 47, "malformed HelloRetryRequest", true},
            {"missing_compression", 19, 47, "malformed HelloRetryRequest", true},
            {"missing_extensions_length", 20, 47, "malformed HelloRetryRequest", true}};
    for (const hrr_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls13_hrr_probe_result result;
        probe_tls13_client_hrr(item.variant, item.min_tls13, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.error << " vs " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ServerRejectsMalformedClientHelloFields) {
    struct hello_case {
        const char* name;
        byte_vector body;
    };
    const byte_t version[2] = {0x03, 0x03};
    const byte_vector random(32, 0x42);
    vector<hello_case> cases;
    {
        cases.push_back({"empty_body", byte_vector()});
        byte_vector body(version, version + 2);
        body.push_back(0x01);
        cases.push_back({"truncated_random", body});
    }
    {
        byte_vector body(version, version + 2);
        body.insert(body.end(), random);
        cases.push_back({"missing_session_length", body});
        body.push_back(0);
        cases.push_back({"missing_suites_length", body});
        body.push_back(0x00);
        body.push_back(0x02);
        cases.push_back({"missing_suites", body});
        body.push_back(0x13);
        body.push_back(0x01);
        cases.push_back({"missing_compression_length", body});
        body.push_back(0x01);
        body.push_back(0x00);
        cases.push_back({"missing_extensions_length", body});
        body.push_back(0x00);
        body.push_back(0x04);
        body.push_back(0x00);
        body.push_back(0x2B);
        cases.push_back({"missing_extensions", body});
    }
    {
        byte_vector body(version, version + 2);
        body.insert(body.end(), random);
        body.push_back(5);
        cases.push_back({"truncated_session_data", body});
    }
    {
        byte_vector body(version, version + 2);
        body.insert(body.end(), random);
        body.push_back(0);
        body.push_back(0x00);
        body.push_back(0x02);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(5);
        cases.push_back({"truncated_compression_data", body});
    }
    {
        byte_vector body(version, version + 2);
        body.insert(body.end(), random);
        body.push_back(0);
        body.push_back(0x02);
        body.push_back(0x13);
        body.push_back(0x01);
        body.push_back(0x01);
        body.push_back(0x00);
        body.push_back(0x00);
        body.push_back(0x00);
        body.push_back(0x00);
        cases.push_back({"trailing_byte", body});
    }
    for (const hello_case& item: cases) {
        SCOPED_TRACE(item.name);
        const byte_vector message = build_handshake_message(1, item.body.view());
        const byte_vector record = make_tls_record(22, message.view(), 0x0301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)))
                << item.name;
    }
    {
        const byte_vector empty_body;
        const byte_vector message = build_handshake_message(2, empty_body.view());
        const byte_vector record = make_tls_record(22, message.view(), 0x0301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::unexpected_message)));
    }
}

TEST(TlsResidualTest, Tls13ServerRejectsInvalidClientHelloVariants) {
    const byte_vector valid_share = make_key_share_data();
    const byte_vector default_groups = {0x00, 0x02, 0x00, 0x1D};
    {
        byte_vector extensions = make_tls13_ch_default_extensions();
        const byte_vector record = make_custom_client_hello_record(
                byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x01}, extensions);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::handshake_failure)));
    }
    {
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
        context.set_cipher_list("TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256");
        byte_vector extensions = make_tls13_ch_default_extensions();
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_custom_context_rejects_record(context, record,
                                                         static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
    {
        ssl_context context(ssl_method::tls_server);
        byte_vector extensions = make_tls13_ch_default_extensions();
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_custom_context_rejects_record(context, record,
                                                         static_cast<byte_t>(tls_alert::handshake_failure)));
    }
    {
        byte_vector extensions =
                make_tls13_ch_extensions_custom(default_groups, true, true, byte_vector(), byte_vector());
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
    struct malformed_share_case {
        const char* name;
        byte_vector share_data;
    };
    const vector<malformed_share_case> share_cases = {
            {"empty", byte_vector()},
            {"short_length", byte_vector{0x00}},
            {"truncated_values", byte_vector{0x00, 0x04, 0x00, 0x1D}},
            {"truncated_entry_header", byte_vector{0x00, 0x02, 0x00, 0x1D}},
            {"truncated_entry_value", byte_vector{0x00, 0x05, 0x00, 0x1D, 0x00, 0x02, 0x55}},
            {"trailing_value",
             [&]() {
                 byte_vector data = make_key_share_data();
                 data.push_back(0xAA);
                 return data;
             }()},
            {"wrong_x25519_value_length",
             [&]() {
                 byte_vector data;
                 byte_writer writer(data);
                 writer.write_be16(20);
                 writer.write_be16(0x001D);
                 writer.write_be16(16);
                 writer.write_bytes(byte_vector(16, 0x55));
                 return data;
             }()},
            {"unsupported_group", [&]() {
                 byte_vector data;
                 byte_writer writer(data);
                 writer.write_be16(36);
                 writer.write_be16(0x0017);
                 writer.write_be16(32);
                 writer.write_bytes(byte_vector(32, 0x55));
                 return data;
             }()}};
    for (const malformed_share_case& item: share_cases) {
        SCOPED_TRACE(item.name);
        byte_vector extensions =
                make_tls13_ch_extensions_custom(default_groups, true, true, item.share_data, byte_vector());
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)))
                << item.name;
    }
    struct groups_case {
        const char* name;
        bool include_groups;
        byte_vector groups_data;
    };
    const vector<groups_case> groups_cases = {{"missing_groups", false, byte_vector()},
                                              {"malformed_groups", true, byte_vector{0x00, 0x04, 0x00, 0x1D}},
                                              {"groups_too_short", true, byte_vector{0x00}},
                                              {"groups_odd_length", true, byte_vector{0x00, 0x01, 0x00}},
                                              {"no_x25519_group", true, byte_vector{0x00, 0x02, 0x00, 0x17}}};
    for (const groups_case& item: groups_cases) {
        SCOPED_TRACE(item.name);
        byte_vector extensions = make_tls13_ch_extensions_custom(item.groups_data, item.include_groups, false,
                                                                 byte_vector(), byte_vector());
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::handshake_failure)))
                << item.name;
    }
    {
        byte_vector extra;
        const byte_t timestamp[3] = {1, 0, 0};
        append_extension(extra, 0x0005, timestamp, sizeof(timestamp));
        byte_vector extensions = make_tls13_ch_default_extensions(true, extra);
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::decode_error)));
    }
    {
        byte_vector extra;
        const byte_t dummy = 0;
        append_extension(extra, 0x002D, &dummy, 0);
        byte_vector extensions = make_tls13_ch_default_extensions(true, extra);
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
    struct psk_case {
        const char* name;
        byte_vector psk_data;
    };
    const vector<psk_case> psk_cases = {
            {"empty_identities", byte_vector()},
            {"truncated_identities", byte_vector{0x00, 0x04, 0xAA, 0xBB}},
            {"missing_binders", byte_vector{0x00, 0x07, 0x00, 0x01, 0xAA, 0x00, 0x00, 0x00, 0x00}},
            {"truncated_binders", byte_vector{0x00, 0x07, 0x00, 0x01, 0xAA, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00}}};
    for (const psk_case& item: psk_cases) {
        SCOPED_TRACE(item.name);
        byte_vector extra;
        const byte_t modes[2] = {1, 1};
        append_extension(extra, 0x002D, modes, sizeof(modes));
        append_extension(extra, 0x0029, item.psk_data.data(), item.psk_data.size());
        byte_vector extensions = make_tls13_ch_default_extensions(true, extra);
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)))
                << item.name;
    }
}

TEST(TlsResidualTest, Tls13ServerHandlesHelloRetryRequestSecondClientHello) {
    struct hrr_ch2_case {
        const char* name;
        int variant;
        byte_t expected_alert;
    };
    const hrr_ch2_case cases[] = {{"wrong_message_type", 0, 10},
                                  {"malformed_second_hello", 1, 47},
                                  {"changed_session_id", 2, 47},
                                  {"malformed_extensions", 3, 47},
                                  {"invalid_padding", 4, 47},
                                  {"changed_random", 5, 40},
                                  {"changed_supported_versions", 6, 40},
                                  {"unrequested_sni", 7, 40},
                                  {"unrequested_signature_algorithms_cert", 8, 40},
                                  {"missing_cookie", 9, 47},
                                  {"wrong_cookie", 10, 47},
                                  {"early_data_after_retry", 11, 47},
                                  {"missing_key_share", 12, 47}};
    for (const hrr_ch2_case& item: cases) {
        SCOPED_TRACE(item.name);
        hrr_server_probe_result result;
        probe_tls13_server_hrr(item.variant, result);
        EXPECT_TRUE(result.reply_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.reply_type), static_cast<int>(tls_content_type::alert)) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.expected_alert)) << item.name;
    }
    hrr_server_probe_result success;
    probe_tls13_server_hrr(13, success);
    EXPECT_TRUE(success.reply_received);
    EXPECT_EQ(static_cast<int>(success.reply_type), static_cast<int>(tls_content_type::handshake));
    EXPECT_EQ(static_cast<int>(success.handshake_type), 2);
}

TEST(TlsResidualTest, Tls12ClientRejectsMalformedServerFlightMessages) {
    struct flight_case {
        const char* name;
        vector<raw_handshake_message> messages;
        byte_t alert;
        const char* error;
    };
    const byte_vector no_extensions;
    const byte_vector valid_sh = build_server_hello_body(0x0303, 0xC02F, no_extensions);
    vector<flight_case> cases;
    {
        const byte_t b1[1] = {0x03};
        cases.push_back(
                {"truncated_hello_prefix", {{2, byte_vector(b1, b1 + 1)}}, 47, "malformed TLS 1.2 ServerHello"});
        byte_vector partial;
        const byte_t version[2] = {0x03, 0x03};
        partial.insert(partial.end(), version, version + 2);
        cases.push_back({"version_only", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        const byte_vector random(32, 0x44);
        partial.insert(partial.end(), random);
        cases.push_back({"missing_session_length", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        partial.push_back(1);
        cases.push_back({"truncated_hello_session", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        partial.clear();
        partial.insert(partial.end(), version, version + 2);
        partial.insert(partial.end(), random);
        partial.push_back(5);
        partial.push_back(0xAA);
        cases.push_back({"truncated_hello_cipher", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        partial.clear();
        partial.insert(partial.end(), version, version + 2);
        partial.insert(partial.end(), random);
        partial.push_back(0);
        partial.push_back(0xC0);
        partial.push_back(0x2F);
        cases.push_back({"missing_compression", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        partial.push_back(0);
        cases.push_back({"missing_extensions_length", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
        partial.push_back(0);
        partial.push_back(4);
        partial.push_back(0);
        partial.push_back(0x00);
        cases.push_back({"missing_extensions", {{2, partial}}, 47, "malformed TLS 1.2 ServerHello"});
    }
    {
        byte_vector hello_body;
        byte_writer writer(hello_body);
        writer.write_be16(0x0303);
        writer.write_bytes(byte_vector(32, 0x44));
        writer.write_u8(0);
        writer.write_be16(0xC02F);
        writer.write_u8(1);
        writer.write_be16(0);
        cases.push_back({"non_null_compression", {{2, hello_body}}, 40, "non-null compression"});
        hello_body.clear();
        const byte_vector with_compression = build_server_hello_body(0x0303, 0x1301, no_extensions);
        cases.push_back({"unoffered_cipher_suite", {{2, with_compression}}, 47, "cipher suite we did not offer"});
    }
    {
        byte_vector extensions;
        const byte_t malformed_alpn[4] = {0x00, 0x05, 0x04, 'a'};
        append_extension(extensions, 0x0010, malformed_alpn, sizeof(malformed_alpn));
        cases.push_back({"malformed_alpn",
                         {{2, build_server_hello_body(0x0303, 0xC02F, extensions)}},
                         47,
                         "malformed ALPN extension"});
    }
    {
        cases.push_back({"empty_certificate", {{11, byte_vector()}}, 47, "malformed TLS 1.2 Certificate"});
        byte_vector body = {0x00, 0x00, 0x05, 0x01};
        cases.push_back({"truncated_certificate_list", {{11, body}}, 47, "malformed TLS 1.2 Certificate"});
        body = {0x00, 0x00, 0x02, 0x00, 0x01};
        cases.push_back({"truncated_certificate_entry", {{11, body}}, 47, "malformed TLS 1.2 certificate list"});
        body = {0x00, 0x00, 0x03, 0x00, 0x00, 0x04};
        cases.push_back({"truncated_certificate_der", {{11, body}}, 47, "malformed TLS 1.2 certificate list"});
        body = {0x00, 0x00, 0x06, 0x00, 0x00, 0x03, 0x01, 0x02, 0x03};
        cases.push_back({"invalid_certificate_der", {{11, body}}, 42, "failed to parse peer certificate"});
    }
    {
        const byte_t status[5] = {1, 0, 0, 1, 0x30};
        cases.push_back({"unexpected_certificate_status",
                         {{22, byte_vector(status, status + 5)}},
                         10,
                         "unexpected TLS 1.2 CertificateStatus"});
    }
    {
        cases.push_back(
                {"unexpected_handshake_type", {{99, byte_vector()}}, 10, "unexpected TLS 1.2 handshake message"});
        cases.push_back({"missing_server_hello", {{14, byte_vector()}}, 47, "missing TLS 1.2 ServerHello"});
        cases.push_back({"incomplete_server_flight",
                         {{2, valid_sh}, {14, byte_vector()}},
                         40,
                         "incomplete TLS 1.2 server flight"});
        const byte_vector cert_body = make_tls12_certificate_body(resource_server_der());
        cases.push_back({"incomplete_without_key_exchange",
                         {{2, valid_sh}, {11, cert_body}, {14, byte_vector()}},
                         40,
                         "incomplete TLS 1.2 server flight"});
    }
    {
        vector<raw_handshake_message> malformed_request;
        malformed_request.push_back({13, byte_vector()});
        cases.push_back({"empty_certificate_request", malformed_request, 47, "malformed TLS 1.2 CertificateRequest"});
        cases.push_back({"truncated_request_types",
                         {{13, byte_vector{0x02, 0x01}}},
                         47,
                         "malformed TLS 1.2 CertificateRequest"});
        cases.push_back({"truncated_request_algorithms",
                         {{13, byte_vector{0x01, 0x01, 0x00}}},
                         47,
                         "malformed TLS 1.2 CertificateRequest"});
        cases.push_back({"truncated_request_authorities",
                         {{13, byte_vector{0x01, 0x01, 0x00, 0x00, 0x00, 0x04}}},
                         47,
                         "malformed TLS 1.2 CertificateRequest"});
        cases.push_back({"trailing_request_bytes",
                         {{13, byte_vector{0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0xAA}}},
                         47,
                         "malformed TLS 1.2 CertificateRequest"});
        cases.push_back({"odd_request_algorithms",
                         {{13, byte_vector{0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00}}},
                         47,
                         "malformed signature_algorithms in CertificateRequest"});
    }
    {
        const byte_vector cert_der = resource_server_der();
        const byte_vector cert_body = make_tls12_certificate_body(cert_der);
        vector<raw_handshake_message> base;
        base.push_back({2, valid_sh});
        base.push_back({11, cert_body});
        base.push_back({12, byte_vector()});
        base.push_back({14, byte_vector()});
        cases.push_back({"empty_server_key_exchange", base, 47, "malformed ServerKeyExchange"});
        base[2] = {12, make_tls12_ske_body(true, false, false)};
        cases.push_back({"missing_signature_header", base, 47, "malformed ServerKeyExchange"});
        base[2] = {12, [&]() {
                       byte_vector body = make_tls12_ske_body(true, true, false);
                       body[body.size() - 2] = 0x00;
                       body[body.size() - 1] = 0x04;
                       body.push_back(0x01);
                       return body;
                   }()};
        cases.push_back({"truncated_signature", base, 47, "malformed ServerKeyExchange"});
        base[2] = {12, make_tls12_ske_body(true, true, true, 2)};
        cases.push_back({"invalid_curve_type", base, 47, "malformed ServerKeyExchange"});
        base[2] = {12, make_tls12_ske_body(true, true, true, 3, 0x0017)};
        cases.push_back({"unsupported_group", base, 47, "unsupported ECDHE group"});
        base[2] = {12, make_tls12_ske_body(true, true, true, 3, 0x001D, 0xFFFF)};
        cases.push_back(
                {"unsupported_signature_scheme", base, 47, "unsupported ServerKeyExchange signature algorithm"});
        base[2] = {12, make_tls12_ske_body(true, true, true, 3, 0x001D, 0x0401)};
        cases.push_back({"bad_signature", base, 40, "ServerKeyExchange signature verification failed"});
    }
    for (const flight_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls12_client_flight_result result;
        probe_tls12_client_flight(item.messages, false, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.error << " vs " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsCertificateStatusOrderAndDuplicate) {
    const byte_vector no_extensions;
    const byte_vector valid_sh = build_server_hello_body(0x0303, 0xC02F, no_extensions);
    const byte_vector good = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(good.empty());
    const byte_vector status_body = make_certificate_status_body(good.view());
    {
        tls12_client_flight_result result;
        probe_tls12_client_flight({{22, status_body}}, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("CertificateStatus before Certificate"), string::npos);
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::unexpected_message));
    }
    {
        const byte_vector cert_der = resource_server_der();
        const byte_vector cert_body = make_tls12_certificate_body(cert_der);
        tls12_client_flight_result result;
        probe_tls12_client_flight({{2, valid_sh}, {11, cert_body}, {22, status_body}, {22, status_body}}, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("duplicate CertificateStatus"), string::npos);
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::unexpected_message));
    }
    {
        const byte_vector cert_der = resource_server_der();
        const byte_vector cert_body = make_tls12_certificate_body(cert_der);
        tls12_client_flight_result result;
        probe_tls12_client_flight({{2, valid_sh}, {11, cert_body}, {22, status_body}}, false, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected TLS 1.2 CertificateStatus"), string::npos);
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::unexpected_message));
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsMalformedServerKeyExchangeFields) {
    const byte_vector no_extensions;
    const byte_vector valid_sh = build_server_hello_body(0x0303, 0xC02F, no_extensions);
    const byte_vector cert_der = resource_server_der();
    const byte_vector cert_body = make_tls12_certificate_body(cert_der);
    struct ske_case {
        const char* name;
        byte_vector ske;
        byte_t alert;
        const char* error;
    };
    const vector<ske_case> cases = {
            {"missing_params", byte_vector{0x03, 0x00, 0x1D}, 47, "malformed ServerKeyExchange"},
            {"missing_scheme", byte_vector{0x03, 0x00, 0x1D, 0x20}, 47, "malformed ServerKeyExchange"},
            {"bad_public_length", make_tls12_ske_body(true, true, true, 3, 0x001D, 0x0401, 31), 47,
             "unsupported ECDHE group"}};
    for (const ske_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls12_client_flight_result result;
        probe_tls12_client_flight({{2, valid_sh}, {11, cert_body}, {12, item.ske}, {14, byte_vector()}}, false, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(item.error), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert));
    }
}

TEST(TlsResidualTest, Tls12AndTls13MutualAuthWithResourceCertificates) {
    if (!resource_mtls_available()) {
        GTEST_SKIP() << "mTLS certificate fixtures are missing";
    }
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    for (const tls_version version: {tls_version::tls_1_2, tls_version::tls_1_3}) {
        SCOPED_TRACE(version == tls_version::tls_1_2 ? "tls12" : "tls13");
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
        ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
        server_context.require_client_certificate();
        server_context.set_revocation_policy(ssl_revocation_policy::strict);
        if (version == tls_version::tls_1_2) {
            server_context.set_max_version(tls_version::tls_1_2);
        }
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        atomic<bool> server_ok{false};
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                server_ok.store(true);
                char buffer[8];
                if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                    socket.send_all({buffer, 4});
                }
                socket.close();
            } catch (...) {
            }
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_revocation_policy(ssl_revocation_policy::strict);
        client_context.load_verify_locations(ca_path, path());
        if (version == tls_version::tls_1_2) {
            client_context.set_max_version(tls_version::tls_1_2);
        }
        ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_TRUE(client.get_ssl_stream().verify_peer());
        EXPECT_EQ(client.get_ssl_stream().protocol_version(), version);
        EXPECT_EQ(client.get_ssl_stream().pending(), 0);
        client.send_all({"ping", 4});
        char buffer[16];
        EXPECT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        client.close();
        server_thread.join();
        EXPECT_TRUE(server_ok.load());
    }
}

TEST(TlsResidualTest, Tls13ServerSelectsP384CertificateAndSignatureScheme) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec384.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec384.key");
    const path primary_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path primary_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists() || !primary_cert_path.exists() || !primary_key_path.exists()) {
        GTEST_SKIP() << "P-384 certificate fixtures are missing";
    }
    byte_vector ec_der;
    ASSERT_TRUE(load_certificate_der(ec_cert_path, ec_der));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(primary_cert_path, primary_key_path));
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
    options.signature_algorithms = {0x0503, 0x0403};
    options.capture_server_flight_only = true;
    fake_tls13_client_result result;
    serve_fake_tls13_client(*endpoint, options, result);
    server_thread.join();
    ASSERT_TRUE(result.server_flight_captured);
    EXPECT_TRUE(result.certificate_verify_verified);
    EXPECT_EQ(result.server_certificate, ec_der);
    EXPECT_EQ(result.certificate_verify_scheme, static_cast<uint16_t>(0x0503));
}

TEST(TlsResidualTest, Tls12ConfiguredSuitesSkipInvalidAndUseCompatibleFallback) {
    {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        server_context.set_max_version(tls_version::tls_1_2);
        server_context.set_cipher_list(
                "TLS_AES_128_GCM_SHA256:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-AES128-GCM-SHA256:"
                "ECDHE-RSA-AES128-GCM-SHA256");
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.set_cipher_list(
                "TLS_AES_128_GCM_SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256");
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                socket.close();
            } catch (...) {
            }
        });
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
        EXPECT_EQ(client.get_ssl_stream().cipher_name(), "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256");
        client.close();
        server_thread.join();
    }
    {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
        server_context.set_max_version(tls_version::tls_1_2);
        server_context.set_cipher_list("TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256");
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                socket.close();
            } catch (...) {
            }
        });
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_EQ(client.get_ssl_stream().cipher_name(), "TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256");
        client.close();
        server_thread.join();
    }
}

TEST(TlsResidualTest, Tls12ResumptionWithChachaAlpnAndDowngradeSentinel) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_cipher_list("ECDHE-RSA-CHACHA20-POLY1305");
    server_context.set_alpn_protos({"h2"});
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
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
                socket.init_server_ssl(server_context, milliseconds(3000));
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
    client_context.set_cipher_list("ECDHE-RSA-CHACHA20-POLY1305");
    client_context.set_alpn_protos({"h2"});
    client_context.enable_tls12_short_connection_acceleration(true);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_TRUE(session != nullptr);
        exported = session;
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.init_client_ssl(client_context, "localhost", exported, milliseconds(3000));
        EXPECT_TRUE(client.get_ssl_stream().session_reused());
        EXPECT_EQ(client.get_ssl_stream().alpn_negotiated(), "h2");
        EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
        client.close();
    }
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedEncryptedExtensions) {
    struct ee_case {
        const char* name;
        byte_vector raw_body;
        byte_vector ee_extensions;
        bool use_raw;
        string sni;
        byte_t alert;
        const char* error;
    };
    byte_vector server_name_empty;
    {
        const byte_t dummy = 0;
        append_extension(server_name_empty, 0x0000, &dummy, 0);
    }
    byte_vector server_name_nonempty;
    {
        const byte_t data[1] = {0x00};
        append_extension(server_name_nonempty, 0x0000, data, sizeof(data));
    }
    byte_vector malformed_alpn;
    {
        const byte_t data[4] = {0x00, 0x05, 0x04, 'a'};
        append_extension(malformed_alpn, 0x0010, data, sizeof(data));
    }
    const vector<ee_case> cases = {
            {"empty_body", byte_vector{0x00}, byte_vector(), true, string(), 47, "malformed EncryptedExtensions"},
            {"trailing_bytes", byte_vector{0x00, 0x00, 0x00}, byte_vector(), true, string(), 47,
             "malformed EncryptedExtensions"},
            {"malformed_extensions", byte_vector{0x00, 0x03, 0xFF, 0xFF, 0xFF}, byte_vector(), true, string(), 47,
             "malformed EncryptedExtensions extensions"},
            {"unrequested_server_name", byte_vector(), server_name_empty, false, string(), 110,
             "unrequested extension"},
            {"malformed_server_name", byte_vector(), server_name_nonempty, false, string("localhost"), 47,
             "malformed server_name extension"},
            {"malformed_alpn", byte_vector(), malformed_alpn, false, string(), 47, "malformed ALPN extension"}};
    for (const ee_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.use_raw_ee_body = item.use_raw;
        options.raw_ee_body = item.raw_body;
        options.ee_extensions = item.ee_extensions;
        partial_client_probe_result result;
        run_partial_client(options, true, item.sni, nullptr, nullptr, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.name << " " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedCertificateRequests) {
    struct cr_case {
        const char* name;
        byte_vector raw_body;
        byte_t alert;
        const char* error;
    };
    vector<cr_case> cases;
    cases.push_back({"empty_body", byte_vector(), 47, "malformed CertificateRequest"});
    cases.push_back({"truncated_context", byte_vector{0x01}, 47, "malformed CertificateRequest"});
    cases.push_back({"missing_extensions_length", byte_vector{0x00}, 47, "malformed CertificateRequest"});
    cases.push_back({"trailing_bytes", byte_vector{0x00, 0x00, 0x00, 0xAA}, 47, "malformed CertificateRequest"});
    {
        byte_vector raw = {0x00, 0x00, 0x01, 0xFF};
        cases.push_back({"malformed_extensions", raw, 47, "malformed CertificateRequest extensions"});
    }
    {
        byte_vector ext;
        const byte_t dummy = 0;
        append_extension(ext, 0x0010, &dummy, 0);
        cases.push_back(
                {"unrequested_extension", make_raw_certificate_request_body(ext), 110, "unrequested extension"});
    }
    cases.push_back({"missing_signature_algorithms", make_raw_certificate_request_body(byte_vector()), 47,
                     "missing signature_algorithms"});
    {
        byte_vector ext;
        const byte_t malformed[1] = {0x00};
        append_extension(ext, 0x000D, malformed, sizeof(malformed));
        cases.push_back({"malformed_signature_algorithms_length", make_raw_certificate_request_body(ext), 47,
                         "malformed signature_algorithms in CertificateRequest"});
    }
    {
        byte_vector ext;
        const byte_t zero[2] = {0x00, 0x00};
        append_extension(ext, 0x000D, zero, sizeof(zero));
        cases.push_back({"empty_signature_algorithms", make_raw_certificate_request_body(ext), 47,
                         "malformed signature_algorithms in CertificateRequest"});
    }
    {
        byte_vector ext;
        const byte_t odd[3] = {0x00, 0x03, 0x04};
        append_extension(ext, 0x000D, odd, sizeof(odd));
        cases.push_back({"odd_signature_algorithms", make_raw_certificate_request_body(ext), 47,
                         "malformed signature_algorithms in CertificateRequest"});
    }
    {
        byte_vector ext;
        const byte_t trailing[3] = {0x00, 0x02, 0x04};
        append_extension(ext, 0x000D, trailing, sizeof(trailing));
        cases.push_back({"trailing_signature_algorithms", make_raw_certificate_request_body(ext), 47,
                         "malformed signature_algorithms in CertificateRequest"});
    }
    for (const cr_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.send_certificate_request = true;
        options.use_raw_certificate_request = true;
        options.raw_certificate_request = item.raw_body;
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.name << " " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedServerCertificates) {
    const byte_vector der = resource_server_der();
    ASSERT_FALSE(der.empty());
    byte_vector valid_entry;
    {
        byte_writer entry_writer(valid_entry);
        entry_writer.write_be24(static_cast<uint32_t>(der.size()));
        entry_writer.write_bytes(der);
    }
    struct cert_case {
        const char* name;
        byte_vector raw_body;
        byte_t alert;
        const char* error;
    };
    vector<cert_case> cases;
    cases.push_back({"empty_body", byte_vector(), 47, "malformed Certificate"});
    cases.push_back({"missing_list_length", byte_vector{0x00}, 47, "malformed Certificate"});
    cases.push_back({"truncated_context", byte_vector{0x01}, 47, "malformed Certificate"});
    cases.push_back({"truncated_list", make_raw_certificate_body(byte_vector{0xA0, 0xA1, 0xA2}), 47,
                     "malformed certificate chain"});
    cases.push_back({"trailing_list_bytes", byte_vector{0x00, 0x00, 0x00, 0x00, 0xAA}, 47, "malformed Certificate"});
    cases.push_back({"missing_cert_length", make_raw_certificate_body(byte_vector{0xAA, 0xBB}), 47,
                     "malformed certificate chain"});
    cases.push_back({"truncated_cert_der", make_raw_certificate_body(byte_vector{0x00, 0x00, 0x04, 0xAA}), 47,
                     "malformed certificate chain"});
    {
        byte_vector invalid_list = {0x00, 0x00, 0x03, 0x01, 0x02, 0x03};
        cases.push_back(
                {"invalid_der", make_raw_certificate_body(invalid_list), 42, "failed to parse peer certificate"});
    }
    {
        byte_vector list;
        list.push_back(static_cast<byte_t>((der.size() >> 16) & 0xFF));
        list.push_back(static_cast<byte_t>((der.size() >> 8) & 0xFF));
        list.push_back(static_cast<byte_t>(der.size() & 0xFF));
        list.insert(list.end(), der);
        cases.push_back(
                {"missing_entry_extensions", make_raw_certificate_body(list), 47, "malformed certificate extensions"});
    }
    {
        byte_vector list = valid_entry;
        list.push_back(0x00);
        list.push_back(0x04);
        list.push_back(0x00);
        cases.push_back({"truncated_entry_extensions", make_raw_certificate_body(list), 47,
                         "malformed certificate extensions"});
    }
    for (const cert_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.send_certificate = true;
        options.use_raw_certificate_body = true;
        options.raw_certificate_body = item.raw_body;
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.name << " " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedCertificateVerify) {
    const byte_vector der = resource_server_der();
    ASSERT_FALSE(der.empty());
    struct cv_case {
        const char* name;
        bool send_certificate;
        byte_vector body;
        byte_t alert;
        const char* error;
    };
    const vector<cv_case> cases = {
            {"before_certificate", false, byte_vector{0x08, 0x04, 0x00, 0x04, 1, 2, 3, 4}, 10,
             "CertificateVerify before Certificate"},
            {"empty", true, byte_vector(), 47, "malformed CertificateVerify"},
            {"missing_signature_length", true, byte_vector{0x08, 0x04}, 47, "malformed CertificateVerify"},
            {"truncated_signature", true, byte_vector{0x08, 0x04, 0x00, 0x04, 0x01}, 47, "malformed CertificateVerify"},
            {"unsupported_algorithm", true, byte_vector{0xFF, 0xFF, 0x00, 0x00}, 47,
             "unsupported CertificateVerify algorithm"},
            {"bad_signature", true, byte_vector{0x08, 0x04, 0x00, 0x04, 1, 2, 3, 4}, 51,
             "CertificateVerify signature verification failed"}};
    for (const cv_case& item: cases) {
        SCOPED_TRACE(item.name);
        fake_tls13_partial_options options;
        options.send_certificate = item.send_certificate;
        options.certificate_der = der;
        options.send_certificate_verify = true;
        options.certificate_verify_body = item.body;
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.name << " " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsInvalidFinishedAndMissingCertificateFlow) {
    const byte_vector der = resource_server_der();
    ASSERT_FALSE(der.empty());
    {
        fake_tls13_partial_options options;
        options.send_certificate = true;
        options.certificate_der = der;
        options.use_raw_finished = true;
        options.raw_finished_body = byte_vector(32, 0x00);
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server Finished verification failed"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::decrypt_error));
    }
    {
        fake_tls13_partial_options options;
        options.send_certificate = true;
        options.certificate_der = der;
        options.send_valid_finished = true;
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server CertificateVerify is missing"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::decrypt_error));
    }
    {
        fake_tls13_partial_options options;
        options.send_raw_handshake = true;
        options.raw_handshake_type = 99;
        partial_client_probe_result result;
        run_partial_client(options, true, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected handshake message"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::unexpected_message));
    }
    {
        fake_tls13_partial_options options;
        options.send_valid_finished = true;
        partial_client_probe_result result;
        run_partial_client(options, false, string(), nullptr, nullptr, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server certificate missing"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::bad_certificate));
    }
    {
        if (!test::resource_path("crypto/ecc-dtls/client-rsa.crt").exists() ||
            !test::resource_path("crypto/ecc-dtls/client-rsa.key").exists()) {
            return;
        }
        fake_tls13_partial_options options;
        options.send_certificate_request = true;
        byte_vector extensions;
        const byte_t schemes[4] = {0x00, 0x02, 0x05, 0x03};
        append_extension(extensions, 0x000D, schemes, sizeof(schemes));
        options.certificate_request_extensions = extensions;
        options.send_valid_finished = true;
        const path cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
        const path key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
        partial_client_probe_result result;
        run_partial_client(options, true, string(), &cert_path, &key_path, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("no mutually supported client certificate signature algorithm"), string::npos)
                << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::handshake_failure));
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsMalformedClientHelloVariants) {
    if (!test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    struct hello_case {
        const char* name;
        byte_vector record;
        byte_t alert;
        bool expect_server_hello_done;
    };
    vector<hello_case> cases;
    {
        const byte_vector empty_body;
        const byte_vector message = build_handshake_message(2, empty_body.view());
        cases.push_back({"wrong_message_type", make_tls_record(22, message.view(), 0x0301), 10, false});
    }
    {
        const byte_t version[2] = {0x03, 0x03};
        const byte_vector random(32, 0x42);
        vector<byte_vector> bodies;
        bodies.push_back(byte_vector());
        byte_vector body(version, version + 2);
        bodies.push_back(body);
        body.insert(body.end(), random);
        bodies.push_back(body);
        body.push_back(0);
        bodies.push_back(body);
        body.push_back(0x00);
        body.push_back(0x02);
        bodies.push_back(body);
        body.push_back(0xC0);
        body.push_back(0x2F);
        bodies.push_back(body);
        body.push_back(0x01);
        body.push_back(0x00);
        bodies.push_back(body);
        body.push_back(0x00);
        body.push_back(0x02);
        bodies.push_back(body);
        for (const byte_vector& item_body: bodies) {
            const byte_vector message = build_handshake_message(1, item_body.view());
            cases.push_back({"malformed_fields", make_tls_record(22, message.view(), 0x0301), 47, false});
        }
    }
    {
        const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(),
                                                               byte_vector{0xC0, 0x2F}, byte_vector{0xFF});
        cases.push_back({"malformed_extensions", make_tls_record(22, message.view(), 0x0301), 50, false});
    }
    {
        const byte_vector message = build_client_hello_message(byte_vector(32, 0x42), byte_vector(33, 0x11),
                                                               byte_vector{0xC0, 0x2F}, byte_vector());
        cases.push_back({"session_id_too_long", make_tls_record(22, message.view(), 0x0301), 47, false});
    }
    {
        const byte_vector record = make_custom_client_hello_record(
                byte_vector(32, 0x42), byte_vector(), byte_vector{0xC0, 0x2F}, 1, byte_vector{0x01}, byte_vector());
        cases.push_back({"no_null_compression", record, 47, false});
    }
    {
        byte_vector extensions = tls12_valid_client_extensions();
        const byte_t bad_status[3] = {1, 0, 0};
        append_extension(extensions, 0x0005, bad_status, sizeof(bad_status));
        const byte_vector record = build_client_hello_record(extensions, 0xC02F);
        cases.push_back({"malformed_status_request", record, 50, false});
    }
    {
        byte_vector extensions;
        const byte_t bad_algorithms[3] = {0x00, 0x01, 0x00};
        append_extension(extensions, 0x000D, bad_algorithms, sizeof(bad_algorithms));
        const byte_vector record = build_client_hello_record(extensions, 0xC02F);
        cases.push_back({"malformed_signature_algorithms", record, 50, false});
    }
    {
        const vector<byte_vector> alpn_values = {
                byte_vector{0x00}, byte_vector{0x00, 0x05, 0x02, 0x68}, byte_vector{0x00, 0x02, 0x05, 0x00},
                byte_vector{0x00, 0x02, 0x00, 0x00}, byte_vector{0x00, 0x03, 0x02, 0x68, 0x32}};
        for (const byte_vector& alpn: alpn_values) {
            ssl_context context(ssl_method::tls_server);
            ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
            context.set_max_version(tls_version::tls_1_2);
            context.set_alpn_protos({"h2"});
            byte_vector extensions = tls12_valid_client_extensions();
            append_extension(extensions, 0x0010, alpn.data(), alpn.size());
            const byte_vector record = build_client_hello_record(extensions, 0xC02F);
            tls12_server_raw_flight_result result;
            probe_tls12_server_raw_flight(context, record, {}, result);
            EXPECT_TRUE(result.connected);
            EXPECT_TRUE(result.reached_server_hello_done);
            EXPECT_FALSE(result.alert_received);
        }
    }
    for (const hello_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
        context.set_max_version(tls_version::tls_1_2);
        tls12_server_raw_flight_result result;
        probe_tls12_server_raw_flight(context, item.record, {}, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.reached_server_hello_done) << item.name;
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
    {
        ssl_context context(ssl_method::tls_server);
        context.set_max_version(tls_version::tls_1_2);
        tls12_server_raw_flight_result result;
        probe_tls12_server_raw_flight(context, tls12_valid_client_hello_record(), {}, result);
        EXPECT_TRUE(result.connected);
        EXPECT_FALSE(result.reached_server_hello_done);
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::handshake_failure));
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsAlpnWithoutOverlap) {
    if (!test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(test::resource_path("crypto/ecc-dtls/server-rsa.crt"),
                                         test::resource_path("crypto/ecc-dtls/server-rsa.key")));
    context.set_max_version(tls_version::tls_1_2);
    context.set_alpn_protos({"http/1.1"});
    byte_vector extensions = tls12_valid_client_extensions();
    const byte_t alpn[] = {0x00, 0x03, 0x02, 0x68, 0x32};
    append_extension(extensions, 0x0010, alpn, sizeof(alpn));
    const byte_vector record = build_client_hello_record(extensions, 0xC02F);
    tls12_server_raw_flight_result result;
    probe_tls12_server_raw_flight(context, record, {}, result);
    EXPECT_TRUE(result.connected);
    EXPECT_FALSE(result.reached_server_hello_done);
    EXPECT_TRUE(result.alert_received);
    EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::no_application_protocol));
}

TEST(TlsResidualTest, Tls12ServerRespondsToSecureRenegotiation) {
    if (!test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(test::resource_path("crypto/ecc-dtls/server-rsa.crt"),
                                         test::resource_path("crypto/ecc-dtls/server-rsa.key")));
    context.set_max_version(tls_version::tls_1_2);
    byte_vector extensions = tls12_valid_client_extensions();
    const byte_t renegotiation = 0;
    append_extension(extensions, 0xff01, &renegotiation, 1);
    const byte_vector record = build_client_hello_record(extensions, 0xC02F);
    tls12_server_raw_flight_result result;
    probe_tls12_server_raw_flight(context, record, {}, result);
    ASSERT_TRUE(result.connected);
    ASSERT_TRUE(result.reached_server_hello_done);
    EXPECT_FALSE(result.alert_received);
    const_byte_view renegotiation_info{};
    ASSERT_TRUE(find_extension_value(result.server_hello_extensions.view(), 0xff01, renegotiation_info));
    EXPECT_EQ(renegotiation_info.size(), 1u);
    if (!renegotiation_info.empty()) {
        EXPECT_EQ(renegotiation_info[0], 0);
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsMalformedClientFlight) {
    if (!test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists() ||
        !test::resource_path("crypto/ecc-dtls/ca.crt").exists() ||
        !test::resource_path("crypto/ecc-dtls/client-rsa.crt").exists()) {
        GTEST_SKIP() << "fixtures are missing";
    }
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    const byte_vector hello = tls12_valid_client_hello_record();
    {
        struct plain_case {
            const char* name;
            vector<byte_vector> records;
            byte_t alert;
        };
        const vector<plain_case> cases = {
                {"unexpected_certificate", {tls12_handshake_record(11, byte_vector())}, 10},
                {"unexpected_handshake_type", {tls12_handshake_record(99, byte_vector())}, 10},
                {"empty_client_key_exchange", {tls12_handshake_record(16, byte_vector())}, 47},
                {"truncated_client_key_exchange", {tls12_handshake_record(16, byte_vector{0x20})}, 47},
                {"expected_change_cipher_spec",
                 {tls12_handshake_record(16, make_tls12_client_key_exchange_body()),
                  make_tls_record(static_cast<byte_t>(tls_content_type::alert), byte_vector{0x01, 0x00}.view(),
                                  0x0303)},
                 10}};
        for (const plain_case& item: cases) {
            SCOPED_TRACE(item.name);
            ssl_context context(ssl_method::tls_server);
            ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
            context.set_max_version(tls_version::tls_1_2);
            tls12_server_raw_flight_result result;
            probe_tls12_server_raw_flight(context, hello, item.records, result);
            EXPECT_TRUE(result.connected) << item.name;
            EXPECT_TRUE(result.reached_server_hello_done) << item.name;
            EXPECT_TRUE(result.alert_received) << item.name;
            EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
        }
    }
    {
        struct cert_case {
            const char* name;
            byte_vector body;
            byte_t alert;
        };
        byte_vector invalid_list = {0x00, 0x00, 0x03, 0x01, 0x02, 0x03};
        vector<cert_case> cases;
        cases.push_back({"empty_certificate", byte_vector(), 47});
        cases.push_back({"truncated_certificate_list", byte_vector{0x00, 0x00, 0x04, 0xAA}, 47});
        cases.push_back({"missing_cert_length", byte_vector{0x00, 0x00, 0x02, 0xAA, 0xBB}, 47});
        cases.push_back({"truncated_certificate_der", byte_vector{0x00, 0x00, 0x04, 0x00, 0x00, 0x04, 0xAA}, 47});
        cases.push_back({"invalid_certificate_der", make_tls12_certificate_body(byte_vector{0x01, 0x02, 0x03}), 42});
        cases.push_back(
                {"client_certificate_verification_failed", make_tls12_certificate_body(resource_server_der()), 42});
        for (const cert_case& item: cases) {
            SCOPED_TRACE(item.name);
            ssl_context context(ssl_method::tls_server);
            ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
            ASSERT_TRUE(context.load_verify_locations(ca_path, path()));
            context.set_max_version(tls_version::tls_1_2);
            context.require_client_certificate();
            context.set_revocation_policy(ssl_revocation_policy::strict);
            tls12_server_raw_flight_result result;
            probe_tls12_server_raw_flight(context, hello, {tls12_handshake_record(11, item.body)}, result);
            EXPECT_TRUE(result.reached_server_hello_done) << item.name;
            EXPECT_TRUE(result.alert_received) << item.name;
            EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
        }
    }
    {
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
        ASSERT_TRUE(context.load_verify_locations(ca_path, path()));
        context.set_max_version(tls_version::tls_1_2);
        context.require_client_certificate();
        context.set_revocation_policy(ssl_revocation_policy::strict);
        tls12_server_raw_flight_result result;
        probe_tls12_server_raw_flight(context, hello,
                                      {tls12_handshake_record(16, make_tls12_client_key_exchange_body())}, result);
        EXPECT_TRUE(result.reached_server_hello_done);
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::certificate_required));
    }
    {
        const byte_vector certificate_der = resource_client_der();
        ASSERT_FALSE(certificate_der.empty());
        const byte_vector cert_record = tls12_handshake_record(11, make_tls12_certificate_body(certificate_der));
        const byte_vector cke_record = tls12_handshake_record(16, make_tls12_client_key_exchange_body());
        struct cv_case {
            const char* name;
            byte_vector final_record;
            byte_t alert;
        };
        const vector<cv_case> cases = {
                {"unexpected_verify_type", tls12_handshake_record(99, byte_vector()), 10},
                {"empty_verify", tls12_handshake_record(15, byte_vector()), 47},
                {"missing_signature_length", tls12_handshake_record(15, byte_vector{0x04, 0x01}), 47},
                {"truncated_signature", tls12_handshake_record(15, byte_vector{0x04, 0x01, 0x00, 0x04, 0xAA}), 47},
                {"unsupported_scheme", tls12_handshake_record(15, byte_vector{0x99, 0x99, 0x00, 0x00}), 47},
                {"bad_signature", tls12_handshake_record(15, byte_vector{0x04, 0x01, 0x00, 0x04, 1, 2, 3, 4}), 51}};
        for (const cv_case& item: cases) {
            SCOPED_TRACE(item.name);
            ssl_context context(ssl_method::tls_server);
            ASSERT_TRUE(context.load_certificate(server_cert_path, server_key_path));
            ASSERT_TRUE(context.load_verify_locations(ca_path, path()));
            context.set_max_version(tls_version::tls_1_2);
            context.require_client_certificate();
            context.set_revocation_policy(ssl_revocation_policy::strict);
            tls12_server_raw_flight_result result;
            probe_tls12_server_raw_flight(context, hello, {cert_record, cke_record, item.final_record}, result);
            EXPECT_TRUE(result.reached_server_hello_done) << item.name;
            EXPECT_TRUE(result.alert_received) << item.name;
            EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
        }
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsInvalidResumptionStates) {
    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(1, 0);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 0, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("invalid resumption master secret"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::illegal_parameter));
    }
    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(0, 1);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 1, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("extended master secret mismatch on resumption"), string::npos)
                << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::illegal_parameter));
    }

    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(1, 1);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 3, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("expected ChangeCipherSpec"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::unexpected_message));
    }
    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(1, 1);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 4, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("expected server Finished"), string::npos) << result.error.data();
    }
    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(1, 1);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 5, true, result);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server Finished verification failed"), string::npos) << result.error.data();
    }
    {
        const shared_ptr<tls_session> session = make_tls12_resume_session(1, 1);
        ASSERT_TRUE(session != nullptr);
        tls12_client_resume_result result;
        probe_tls12_client_resume(session, 6, true, result);
        EXPECT_TRUE(result.connected);
        EXPECT_TRUE(result.established) << result.error.data();
        EXPECT_TRUE(result.session_reused);
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsMissingClientChangeCipherSpecOnResumption) {
    if (!test::resource_path("crypto/ecc-dtls/server-rsa.crt").exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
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
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(2));
                continue;
            }
            try {
                ssl_socket socket(move(*pending));
                socket.init_server_ssl(server_context, milliseconds(2500));
                served.fetch_add(1);
                socket.close();
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    client_context.enable_session_reuse(true);
    byte_vector session_id;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_TRUE(session != nullptr);
        session_id.assign(session->id().begin(), session->id().end());
        ASSERT_EQ(session_id.size(), 32u);
        client.close();
    }
    for (int attempt = 0; attempt < 200 && served.load() < 1; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_GE(served.load(), 1);
    tcp_socket raw;
    raw.open();
    ASSERT_TRUE(raw.connect(*endpoint, milliseconds(5000)));
    byte_vector extensions;
    {
        byte_vector name;
        byte_writer writer(name);
        writer.write_u8(0);
        writer.write_be16(9);
        writer.write_bytes(reinterpret_cast<const byte_t*>("localhost"), 9);
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        append_extension(extensions, 0x0000, list.data(), list.size());
    }
    {
        const byte_t dummy = 0;
        append_extension(extensions, 0x0017, &dummy, 0);
    }
    const byte_vector hello = make_custom_client_hello_record(
            byte_vector(32, 0x42), session_id, byte_vector{0xC0, 0x2F}, 1, byte_vector{0x00}, extensions);
    raw.send_all({reinterpret_cast<const char*>(hello.data()), hello.size()});
    const byte_t alert_record_body[2] = {0x01, 0x00};
    const byte_vector alert_record =
            make_tls_record(static_cast<byte_t>(tls_content_type::alert),
                            const_byte_view(alert_record_body, sizeof(alert_record_body)), 0x0303);
    raw.send_all({reinterpret_cast<const char*>(alert_record.data()), alert_record.size()});
    raw.set_receive_timeout(milliseconds(2000));
    bool alert_received = false;
    byte_t alert = 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        byte_t record_type = 0;
        byte_vector payload;
        if (!receive_tls_record(raw, record_type, payload)) {
            break;
        }
        if (record_type == static_cast<byte_t>(tls_content_type::alert) && payload.size() == 2) {
            alert_received = true;
            alert = payload[1];
            break;
        }
    }
    raw.close();
    stop.store(true);
    server_thread.join();
    EXPECT_TRUE(alert_received);
    EXPECT_EQ(static_cast<int>(alert), static_cast<int>(tls_alert::unexpected_message));
}
TEST(TlsResidualTest, Tls12ClientReadHandlesPostHandshakeControlRecords) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    if (!cert_path.exists() || !key_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(cert_path, certificate_der));
    ASSERT_TRUE(load_private_key(key_path, key));
    struct post_case {
        const char* name;
        fake_tls12_server_options::post_mode mode;
        const char* error;
    };
    const vector<post_case> cases = {
            {"empty_application_record", fake_tls12_server_options::post_mode::empty_application_record,
             "connection closed"},
            {"fatal_alert", fake_tls12_server_options::post_mode::fatal_alert, "TLS peer sent an alert"},
            {"ccs_flood", fake_tls12_server_options::post_mode::ccs_flood, "too many ChangeCipherSpec records"},
            {"unexpected_post_handshake_message",
             fake_tls12_server_options::post_mode::unexpected_post_handshake_message,
             "unexpected post-handshake message"},
            {"session_ticket_ignored", fake_tls12_server_options::post_mode::session_ticket_ignored,
             "connection closed"},
            {"malformed_key_update", fake_tls12_server_options::post_mode::malformed_key_update, "malformed KeyUpdate"},
            {"key_update_missing_secret", fake_tls12_server_options::post_mode::key_update_missing_secret,
             "application traffic secret is missing"}};
    for (const post_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        fake_tls12_server_options options;
        options.mode = item.mode;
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
        EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1) << item.name;
        EXPECT_NE(stream.last_error().find(item.error), string::npos) << item.name << " " << stream.last_error().data();
        stream.close();
        server_thread.join();
        EXPECT_TRUE(result.handshake_completed);
    }
}
TEST(TlsResidualTest, Tls13ServerRejectsMalformedClientAuthenticationFlight) {
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !server_key_path.exists() || !client_cert_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "fixtures are missing";
    }
    byte_vector client_der;
    ASSERT_TRUE(load_certificate_der(client_cert_path, client_der));
    ASSERT_FALSE(client_der.empty());
    const auto run_case = [&](const fake_tls13_client_options& options) {
        ssl_context server_context(ssl_method::tls_server);
        server_context.load_certificate(server_cert_path, server_key_path);
        server_context.load_verify_locations(ca_path, path());
        server_context.require_client_certificate();
        server_context.set_revocation_policy(ssl_revocation_policy::strict);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        fake_tls13_client_result result;
        if (!endpoint) {
            return result;
        }
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
            } catch (...) {
            }
        });
        serve_fake_tls13_client(*endpoint, options, result);
        server_thread.join();
        return result;
    };
    {
        struct cert_case {
            const char* name;
            byte_vector body;
            byte_t alert;
        };
        byte_vector valid_entry;
        {
            byte_writer writer(valid_entry);
            writer.write_be24(static_cast<uint32_t>(client_der.size()));
            writer.write_bytes(client_der);
        }
        vector<cert_case> cases;
        cases.push_back({"empty_certificate", byte_vector(), 47});
        cases.push_back({"missing_list_length", byte_vector{0x00}, 47});
        cases.push_back({"truncated_context", byte_vector{0x01}, 47});
        cases.push_back({"truncated_list", byte_vector{0x00, 0x00, 0x00, 0x04, 0xAA}, 47});
        cases.push_back({"trailing_certificate_bytes", byte_vector{0x00, 0x00, 0x00, 0x00, 0xAA}, 47});
        cases.push_back({"context_mismatch", byte_vector{0x01, 0xAA, 0x00, 0x00, 0x00}, 47});
        cases.push_back({"missing_chain_length", byte_vector{0x00, 0x00, 0x00, 0x02, 0xAA, 0xBB}, 47});
        cases.push_back({"truncated_chain_der", byte_vector{0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x04, 0xAA}, 47});
        {
            byte_vector list = valid_entry;
            byte_vector body;
            body.push_back(0);
            body.push_back(static_cast<byte_t>((list.size() >> 16) & 0xFF));
            body.push_back(static_cast<byte_t>((list.size() >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(list.size() & 0xFF));
            body.insert(body.end(), list.begin(), list.end());
            cases.push_back({"missing_entry_extensions", body, 47});
            list.push_back(0x00);
            list.push_back(0x04);
            list.push_back(0x00);
            body.clear();
            body.push_back(0);
            body.push_back(static_cast<byte_t>((list.size() >> 16) & 0xFF));
            body.push_back(static_cast<byte_t>((list.size() >> 8) & 0xFF));
            body.push_back(static_cast<byte_t>(list.size() & 0xFF));
            body.insert(body.end(), list.begin(), list.end());
            cases.push_back({"truncated_entry_extensions", body, 47});
        }
        for (const cert_case& item: cases) {
            SCOPED_TRACE(item.name);
            fake_tls13_client_options options;
            options.signature_algorithms = {0x0401, 0x0804, 0x0403};
            options.send_certificate_message = true;
            options.use_raw_certificate_body = true;
            options.raw_certificate_body = item.body;
            options.send_finished = false;
            const fake_tls13_client_result result = run_case(options);
            EXPECT_TRUE(result.received_alert) << item.name;
            EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(item.alert)) << item.name;
        }
    }
    {
        struct cv_case {
            const char* name;
            bool send_certificate;
            byte_vector body;
            byte_t alert;
        };
        const vector<cv_case> cases = {{"verify_without_certificate", false, byte_vector{0x04, 0x01, 0x00, 0x00}, 47},
                                       {"empty_verify", true, byte_vector(), 47},
                                       {"missing_signature_length", true, byte_vector{0x04, 0x01}, 47},
                                       {"truncated_signature", true, byte_vector{0x04, 0x01, 0x00, 0x04, 0xAA}, 47},
                                       {"unsupported_scheme", true, byte_vector{0x99, 0x99, 0x00, 0x00}, 47},
                                       {"bad_signature", true, byte_vector{0x04, 0x01, 0x00, 0x04, 1, 2, 3, 4}, 51}};
        for (const cv_case& item: cases) {
            SCOPED_TRACE(item.name);
            fake_tls13_client_options options;
            options.signature_algorithms = {0x0401, 0x0804, 0x0403};
            options.send_certificate_message = item.send_certificate;
            options.include_certificate = item.send_certificate;
            options.certificate_der = client_der;
            options.send_certificate_verify = true;
            options.certificate_verify_body = item.body;
            options.send_finished = false;
            const fake_tls13_client_result result = run_case(options);
            EXPECT_TRUE(result.received_alert) << item.name;
            EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(item.alert)) << item.name;
        }
    }
    {
        fake_tls13_client_options options;
        options.signature_algorithms = {0x0401, 0x0804, 0x0403};
        options.send_certificate_message = false;
        options.send_finished = true;
        options.use_raw_finished = true;
        options.raw_finished_body = byte_vector(32, 0x00);
        const fake_tls13_client_result result = run_case(options);
        EXPECT_TRUE(result.received_alert);
        EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(tls_alert::decrypt_error));
    }
    {
        fake_tls13_client_options options;
        options.signature_algorithms = {0x0401, 0x0804, 0x0403};
        options.send_certificate_message = false;
        options.send_finished = false;
        options.send_unknown_handshake = true;
        options.unknown_handshake_type = 99;
        const fake_tls13_client_result result = run_case(options);
        EXPECT_TRUE(result.received_alert);
        EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(tls_alert::unexpected_message));
    }
    {
        fake_tls13_client_options options;
        options.signature_algorithms = {0x0401, 0x0804, 0x0403};
        options.send_certificate_message = true;
        options.include_certificate = true;
        options.certificate_der = client_der;
        options.send_certificate_verify = false;
        options.send_finished = true;
        const fake_tls13_client_result result = run_case(options);
        EXPECT_TRUE(result.received_alert);
        EXPECT_EQ(static_cast<int>(result.alert_description), static_cast<int>(tls_alert::decrypt_error));
    }
}
TEST(TlsResidualTest, TlsClientRequiresServerIdentityWhenVerifying) {
    ssl_context context(ssl_method::tls_client);
    tcp_socket socket;
    socket.open();
    ssl_stream stream(context);
    stream.set_fd(socket.native_handle());
    EXPECT_FALSE(stream.connect());
    EXPECT_NE(stream.last_error().find("server certificate identity is required"), string::npos)
            << stream.last_error().data();
    socket.close();
}

TEST(TlsResidualTest, Tls13ClientRejectsUnsupportedCertificateSignatureSelection) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/client-ec.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/client-ec.key");
    if (!cert_path.exists() || !key_path.exists()) {
        GTEST_SKIP() << "client fixtures are missing";
    }
    fake_tls13_partial_options options;
    options.send_certificate_request = true;
    byte_vector extensions;
    const byte_t schemes[4] = {0x00, 0x02, 0x04, 0x01};
    append_extension(extensions, 0x000D, schemes, sizeof(schemes));
    options.certificate_request_extensions = extensions;
    options.send_valid_finished = true;
    partial_client_probe_result result;
    run_partial_client(options, true, string(), &cert_path, &key_path, result);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("no mutually supported client certificate signature algorithm"), string::npos)
            << result.error.data();
    EXPECT_TRUE(result.alert_received);
    EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::handshake_failure));
}

TEST(TlsResidualTest, Tls13ServerRejectsMalformedHelloRetryRequestSecondClientHello) {
    struct second_hello_case {
        const char* name;
        int variant;
        byte_t alert;
    };
    const second_hello_case cases[] = {{"empty_body", 15, 47},
                                       {"version_only", 16, 47},
                                       {"truncated_random", 17, 47},
                                       {"missing_suites_length", 18, 47},
                                       {"missing_suites", 19, 47},
                                       {"missing_compression_length", 20, 47},
                                       {"missing_compression", 21, 47},
                                       {"missing_extensions_length", 22, 47},
                                       {"missing_extensions", 23, 47},
                                       {"trailing_byte", 24, 47},
                                       {"changed_legacy_version", 25, 40},
                                       {"changed_suites", 26, 40},
                                       {"changed_compression", 27, 40},
                                       {"added_alpn", 28, 40},
                                       {"missing_supported_versions", 29, 40},
                                       {"changed_signature_algorithms", 30, 40}};
    for (const second_hello_case& item: cases) {
        SCOPED_TRACE(item.name);
        hrr_server_probe_result result;
        probe_tls13_server_hrr(item.variant, result);
        EXPECT_TRUE(result.reply_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.reply_type), static_cast<int>(tls_content_type::alert)) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsTruncatedServerHelloFields) {
    struct truncated_case {
        const char* name;
        byte_vector body;
        byte_t alert;
        const char* error;
    };
    vector<truncated_case> cases;
    const byte_vector random(32, 0x33);
    {
        cases.push_back({"empty", byte_vector(), 47, "malformed ServerHello"});
        cases.push_back({"version_only", byte_vector{0x03, 0x03}, 47, "malformed ServerHello"});
        byte_vector body{0x03, 0x03};
        body.insert(body.end(), random.begin(), random.end());
        cases.push_back({"version_and_random", body, 47, "malformed ServerHello"});
        body.push_back(0);
        cases.push_back({"missing_cipher", body, 47, "malformed ServerHello"});
        body.push_back(0x13);
        body.push_back(0x01);
        cases.push_back({"missing_compression", body, 47, "malformed ServerHello"});
        body.push_back(0);
        cases.push_back({"missing_extensions_length", body, 47, "malformed ServerHello"});
        body.push_back(0);
        body.push_back(4);
        cases.push_back({"missing_extensions", body, 47, "malformed ServerHello"});
    }
    {
        byte_vector extensions;
        const byte_vector share_data = make_tls13_sh_key_share_extension(0x001D, byte_vector(32, 0x66));
        append_extension(extensions, 0x0033, share_data.data(), share_data.size());
        cases.push_back({"missing_supported_versions", make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions),
                         70, "server selected TLS 1.2 while min_version is TLS 1.3"});
    }
    for (const truncated_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls13_server_hello_probe_result result;
        probe_tls13_server_hello(item.body, nullptr, true, result);
        EXPECT_TRUE(result.connected) << item.name;
        EXPECT_FALSE(result.established) << item.name;
        EXPECT_NE(result.error.find(item.error), string::npos) << item.error << " vs " << result.error.data();
        EXPECT_TRUE(result.alert_received) << item.name;
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(item.alert)) << item.name;
    }
}

TEST(TlsResidualTest, Tls12ServerClassifiesClientHelloSupportedGroups) {
    struct groups_case {
        const char* name;
        byte_vector groups;
        uint16_t suite;
    };
    const vector<groups_case> cases = {{"ecc_group_without_ecc_suite", byte_vector{0x00, 0x02, 0x00, 0x1D}, 0x002F},
                                       {"ffdhe_group_without_ecc_suite", byte_vector{0x00, 0x02, 0x01, 0x00}, 0x002F},
                                       {"short_groups", byte_vector{0x00}, 0x002F},
                                       {"malformed_groups_length", byte_vector{0x00, 0x04, 0x00, 0x1D}, 0x002F},
                                       {"tls13_suite_counts_as_ecc", byte_vector{0x00, 0x02, 0x00, 0x1D}, 0x1301}};
    for (const groups_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
        context.set_max_version(tls_version::tls_1_2);
        byte_vector extensions;
        append_extension(extensions, 0x000A, item.groups.data(), item.groups.size());
        const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x03};
        append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        const byte_vector record = build_client_hello_record(extensions, item.suite);
        EXPECT_TRUE(server_custom_context_rejects_record(context, record,
                                                         static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
}

TEST(TlsResidualTest, Tls12ClientRejectsCorruptedServerFinished) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.corrupt_server_finished = true;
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
    EXPECT_NE(stream.last_error().find("server Finished verification failed"), string::npos)
            << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ServerRejectsTrailingClientHelloBodyAfterSupportedVersions) {
    const byte_vector extensions = make_tls13_ch_default_extensions();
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
    writer.write_u8(0);
    const byte_vector message = build_handshake_message(1, body.view());
    const byte_vector record = make_tls_record(22, message.view(), 0x0301);
    EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::illegal_parameter)));
}

TEST(TlsResidualTest, Tls13ServerRejectsClientWithMismatchedSignatureAndCertificateSchemes) {
    byte_vector extensions;
    const byte_t versions[3] = {0x02, 0x03, 0x04};
    append_extension(extensions, 0x002B, versions, sizeof(versions));
    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
    append_extension(extensions, 0x000A, groups, sizeof(groups));
    const byte_t signature_algorithms[4] = {0x00, 0x02, 0x04, 0x03};
    append_extension(extensions, 0x000D, signature_algorithms, sizeof(signature_algorithms));
    const byte_t certificate_algorithms[4] = {0x00, 0x02, 0x04, 0x01};
    append_extension(extensions, 0x0032, certificate_algorithms, sizeof(certificate_algorithms));
    const byte_vector share = make_key_share_data();
    append_extension(extensions, 0x0033, share.data(), share.size());
    const byte_vector record = make_custom_client_hello_record(
            byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x00}, extensions);
    EXPECT_TRUE(server_rejects_record_with_alert(record, static_cast<byte_t>(tls_alert::handshake_failure)));
}

TEST(TlsResidualTest, Tls12ServerRejectsClientWithMismatchedSignatureAndCertificateSchemes) {
    byte_vector extensions;
    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
    append_extension(extensions, 0x000A, groups, sizeof(groups));
    const byte_t signature_algorithms[4] = {0x00, 0x02, 0x04, 0x03};
    append_extension(extensions, 0x000D, signature_algorithms, sizeof(signature_algorithms));
    const byte_t certificate_algorithms[4] = {0x00, 0x02, 0x04, 0x01};
    append_extension(extensions, 0x0032, certificate_algorithms, sizeof(certificate_algorithms));
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_max_version(tls_version::tls_1_2);
    const byte_vector record = make_custom_client_hello_record(
            byte_vector(32, 0x42), byte_vector(), byte_vector{0xC0, 0x2F}, 1, byte_vector{0x00}, extensions);
    EXPECT_TRUE(
            server_custom_context_rejects_record(context, record, static_cast<byte_t>(tls_alert::handshake_failure)));
}

TEST(TlsResidualTest, Tls12ClientPersistsAcceleratedSessionFromServerSessionId) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    fake_tls12_server_options options;
    options.server_session_id = byte_vector(32, 0x7A);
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
    EXPECT_NE(stream.session(), nullptr);
    if (stream.session() != nullptr) {
        EXPECT_TRUE(stream.session()->resumable());
        EXPECT_EQ(stream.session()->version(), tls_version::tls_1_2);
    }
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ServerSessionCacheEvictsOldSessions) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    server_context.set_session_cache_size(1_B);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<size_t> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    for (int index = 0; index < 2; ++index) {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.enable_tls12_short_connection_acceleration(true);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        client.close();
    }
    server_thread.join();
    EXPECT_EQ(served.load(), 2u);
}

TEST(TlsResidualTest, Tls13OcspStaplingFillsTrailingChainPlaceholders) {
    const path rsa_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path rsa_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!rsa_cert_path.exists() || !rsa_key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector good = server_rsa_ocsp_good();
    ASSERT_FALSE(good.empty());
    string cert_pem;
    string key_pem;
    string ca_pem;
    ASSERT_TRUE(read_text_file(rsa_cert_path, cert_pem));
    ASSERT_TRUE(read_text_file(rsa_key_path, key_pem));
    ASSERT_TRUE(read_text_file(ca_path, ca_pem));
    string chain_pem = cert_pem;
    chain_pem.append("\n");
    chain_pem.append(ca_pem);
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({good, byte_vector()}));
    server_context.set_min_version(tls_version::tls_1_3);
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
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 2u);
    EXPECT_EQ(responses[0].der(), good);
    EXPECT_FALSE(responses[1].is_valid());
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientRejectsUnrequestedPskSelection) {
    byte_vector extensions = make_tls13_sh_valid_extensions();
    const byte_t selection[2] = {0x00, 0x00};
    append_extension(extensions, 0x0029, selection, sizeof(selection));
    const byte_vector body = make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions);
    tls13_server_hello_probe_result result;
    probe_tls13_server_hello(body, nullptr, true, result);
    EXPECT_TRUE(result.connected);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("invalid pre_shared_key selection"), string::npos) << result.error.data();
    EXPECT_TRUE(result.alert_received);
    EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::illegal_parameter));
}

TEST(TlsResidualTest, Tls12ServerAcceptsClientHelloWithoutSignatureAlgorithms) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_max_version(tls_version::tls_1_2);
    byte_vector extensions;
    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
    append_extension(extensions, 0x000A, groups, sizeof(groups));
    const byte_t formats[2] = {0x01, 0x00};
    append_extension(extensions, 0x000B, formats, sizeof(formats));
    const byte_vector record = build_client_hello_record(extensions, 0xC02F);
    tls12_server_raw_flight_result result;
    probe_tls12_server_raw_flight(context, record, {}, result);
    EXPECT_TRUE(result.connected);
    EXPECT_TRUE(result.reached_server_hello_done);
    EXPECT_FALSE(result.alert_received);
}

TEST(TlsResidualTest, Tls13ServerRejectsClientHelloWithoutTls13Support) {
    struct version_case {
        const char* name;
        byte_vector versions;
    };
    const vector<version_case> cases = {{"short_versions", byte_vector{0x01, 0x03}},
                                        {"only_tls12", byte_vector{0x02, 0x03, 0x03, 0x03, 0x03}}};
    for (const version_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
        context.set_min_version(tls_version::tls_1_3);
        byte_vector extensions;
        append_extension(extensions, 0x002B, item.versions.data(), item.versions.size());
        const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
        append_extension(extensions, 0x000A, groups, sizeof(groups));
        const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x03};
        append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        const byte_vector share = make_key_share_data();
        append_extension(extensions, 0x0033, share.data(), share.size());
        const byte_vector record = make_custom_client_hello_record(
                byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x00}, extensions);
        EXPECT_TRUE(server_custom_context_rejects_record(context, record,
                                                         static_cast<byte_t>(tls_alert::illegal_parameter)));
    }
}

TEST(TlsResidualTest, Tls13ServerRejectsResumedTicketWithDifferentSniOrAlpn) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.enable_session_reuse(true);
    server_context.set_alpn_protos({"h2", "h3"});
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 7; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_h2(ssl_method::tls_client);
    client_h2.set_verify_mode(ssl_verify::none);
    client_h2.enable_session_reuse(true);
    client_h2.set_alpn_protos({"h2"});
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_h2, "localhost", nullptr, milliseconds(3000)));
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        ASSERT_NE(session, nullptr);
        exported = session;
        client.close();
    }
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_h2, "other", exported, milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    ssl_context client_h3(ssl_method::tls_client);
    client_h3.set_verify_mode(ssl_verify::none);
    client_h3.enable_session_reuse(true);
    client_h3.set_alpn_protos({"h3"});
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_h3, "localhost", exported, milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    {
        const optional<tls_session> forged = tls_session::create(
                tls_version::tls_1_3, exported->cipher_suite(), const_byte_view(), byte_vector(32, 0x00).view(),
                exported->ticket(), exported->created(), exported->lifetime(), false, exported->age_add(),
                exported->client_certificate_fingerprint());
        ASSERT_TRUE(forged.has_value());
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(
                client.init_client_ssl(client_h2, "localhost", make_shared<tls_session>(*forged), milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    {
        const optional<tls_session> forged =
                tls_session::create(tls_version::tls_1_3, exported->cipher_suite(), const_byte_view(),
                                    exported->secret(), exported->ticket(), exported->created(), exported->lifetime(),
                                    false, milliseconds(100000000), exported->client_certificate_fingerprint());
        ASSERT_TRUE(forged.has_value());
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(
                client.init_client_ssl(client_h2, "localhost", make_shared<tls_session>(*forged), milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    ssl_context client_1302(ssl_method::tls_client);
    client_1302.set_verify_mode(ssl_verify::none);
    client_1302.enable_session_reuse(true);
    client_1302.set_alpn_protos({"h2"});
    client_1302.set_ciphersuites("TLS_AES_256_GCM_SHA384");
    {
        const optional<tls_session> forged =
                tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384, const_byte_view(),
                                    exported->secret(), exported->ticket(), exported->created(), exported->lifetime(),
                                    false, exported->age_add(), exported->client_certificate_fingerprint());
        ASSERT_TRUE(forged.has_value());
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_1302, "localhost", make_shared<tls_session>(*forged),
                                               milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    {
        const optional<tls_session> forged =
                tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384, const_byte_view(),
                                    exported->secret(), exported->ticket(), exported->created(), exported->lifetime(),
                                    false, exported->age_add(), exported->client_certificate_fingerprint());
        ASSERT_TRUE(forged.has_value());
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(
                client.init_client_ssl(client_h2, "localhost", make_shared<tls_session>(*forged), milliseconds(3000)));
        EXPECT_FALSE(client.get_ssl_stream().session_reused());
        client.close();
    }
    server_thread.join();
    EXPECT_EQ(served.load(), 7);
}

TEST(TlsResidualTest, Tls13ServerRejectsResumedTicketWithDifferentClientCertificate) {
    const path server_cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path server_key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path client_rsa_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_rsa_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path client_ec_cert_path = test::resource_path("crypto/ecc-dtls/client-ec.crt");
    const path client_ec_key_path = test::resource_path("crypto/ecc-dtls/client-ec.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!server_cert_path.exists() || !client_rsa_cert_path.exists() || !client_ec_cert_path.exists() ||
        !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    server_context.require_client_certificate();
    server_context.set_revocation_policy(ssl_revocation_policy::strict);
    server_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    const milliseconds handshake_timeout = running_on_valgrind() ? milliseconds(15000) : milliseconds(3000);
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, handshake_timeout);
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_rsa(ssl_method::tls_client);
    client_rsa.set_verify_mode(ssl_verify::none);
    client_rsa.enable_session_reuse(true);
    ASSERT_TRUE(client_rsa.load_certificate(client_rsa_cert_path, client_rsa_key_path));
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_rsa, "localhost", nullptr, handshake_timeout));
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        ASSERT_NE(session, nullptr);
        exported = session;
        client.close();
    }
    ssl_context client_ec(ssl_method::tls_client);
    client_ec.set_verify_mode(ssl_verify::none);
    client_ec.enable_session_reuse(true);
    ASSERT_TRUE(client_ec.load_certificate(client_ec_cert_path, client_ec_key_path));
    ssl_socket second;
    second.open();
    ASSERT_TRUE(second.connect(*endpoint, milliseconds(5000)));
    EXPECT_NO_THROW(second.init_client_ssl(client_ec, "localhost", exported, handshake_timeout));
    EXPECT_FALSE(second.get_ssl_stream().session_reused());
    second.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ClientRejectsMalformedPskSelectionLengths) {
    const vector<byte_vector> selections = {byte_vector{0x00}, byte_vector{0x00, 0x00, 0x00}};
    for (const byte_vector& selection: selections) {
        byte_vector extensions = make_tls13_sh_valid_extensions();
        append_extension(extensions, 0x0029, selection.data(), selection.size());
        const byte_vector body = make_tls13_sh_body(0x0303, 0x1301, 0, byte_vector(), extensions);
        const optional<tls_session> created = make_session();
        ASSERT_TRUE(created.has_value());
        tls13_server_hello_probe_result result;
        probe_tls13_server_hello(body, make_shared<tls_session>(*created), true, result);
        EXPECT_TRUE(result.connected);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("invalid pre_shared_key selection"), string::npos) << result.error.data();
        EXPECT_TRUE(result.alert_received);
        EXPECT_EQ(static_cast<int>(result.alert), static_cast<int>(tls_alert::illegal_parameter));
    }
}

TEST(TlsResidualTest, Tls12ServerEvictsExpiredSessionOnLookup) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.set_timeout(1);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[16];
                if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                    socket.send_all({buffer, 4});
                }
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        client.get_ssl_stream().poll_session_tickets();
        client.send_all({"ping", 4});
        char buffer[16];
        ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
        exported = client.get_ssl_stream().session();
        ASSERT_NE(exported, nullptr);
        client.close();
    }
    this_thread::sleep_for(milliseconds(2100));
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", exported, milliseconds(3000)));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ServerClampsLongSessionTicketLifetime) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.enable_session_reuse(true);
    server_context.set_timeout(700000);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[8];
            (void) socket.receive({buffer, sizeof(buffer)});
            served.fetch_add(1);
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_session_reuse(true);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    shared_ptr<tls_session> session = client.get_ssl_stream().session();
    for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
        client.drain_session_tickets();
        session = client.get_ssl_stream().session();
        if (session == nullptr) {
            this_thread::sleep_for(milliseconds(20));
        }
    }
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(session->lifetime().count(), 604800);
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls13ServerRejectsExpiredResumedTicket) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.enable_session_reuse(true);
    server_context.set_timeout(1);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        ASSERT_NE(session, nullptr);
        exported = session;
        client.close();
    }
    this_thread::sleep_for(milliseconds(1600));
    const optional<tls_session> forged = tls_session::create(
            tls_version::tls_1_3, exported->cipher_suite(), const_byte_view(), exported->secret(), exported->ticket(),
            exported->created(), seconds(3600), false, exported->age_add(), exported->client_certificate_fingerprint());
    ASSERT_TRUE(forged.has_value());
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(
            client.init_client_ssl(client_context, "localhost", make_shared<tls_session>(*forged), milliseconds(3000)));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ClientDoesNotOfferTls12SessionAsPsk) {
    const byte_vector extensions = make_tls13_sh_valid_extensions();
    const byte_vector body = make_tls13_sh_body(0x0303, 0x1301, 32, byte_vector(32, 0x44), extensions);
    const optional<tls_session> session =
            make_session(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    ASSERT_TRUE(session.has_value());
    tls13_server_hello_probe_result result;
    probe_tls13_server_hello(body, make_shared<tls_session>(*session), true, result);
    EXPECT_TRUE(result.connected);
    EXPECT_FALSE(result.established);
}

TEST(TlsResidualTest, Tls12ServerRejectsResumedSessionBoundToClientCertificate) {
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!client_cert_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    server_context.set_verify_mode(ssl_verify::peer);
    server_context.set_revocation_policy(ssl_revocation_policy::strict);
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                if (index == 0) {
                    server_context.set_verify_mode(ssl_verify::none);
                }
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        exported = client.get_ssl_stream().session();
        ASSERT_NE(exported, nullptr);
        client.close();
    }
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", exported, milliseconds(3000)));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ClientFallsBackToTls12WithTls13Session) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[16];
            if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                socket.send_all({buffer, 4});
            }
            served.fetch_add(1);
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    const optional<tls_session> session = make_session(tls_version::tls_1_3);
    ASSERT_TRUE(session.has_value());
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", make_shared<tls_session>(*session),
                                           milliseconds(3000)));
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.send_all({"ping", 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls12ServerHandshakeWithEcdsaCertificate) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(ec_cert_path, ec_key_path));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[16];
            if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                socket.send_all({buffer, 4});
            }
            served.fetch_add(1);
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
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    client.send_all({"ping", 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls12ServerHandshakeFiltersNonTls12AndDuplicateSuites) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    const string suites = "TLS_AES_128_GCM_SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256";
    server_context.set_ciphersuites(suites);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[16];
            if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                socket.send_all({buffer, 4});
            }
            served.fetch_add(1);
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.set_ciphersuites(suites);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    client.send_all({"ping", 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls13ClientVerifiesTrustedAndRejectsUntrustedServerCertificate) {
    const path verification_cert = test::resource_path("test-server.crt");
    const path verification_key = test::resource_path("test-server.key");
    if (!verification_cert.exists() || !verification_key.exists()) {
        GTEST_SKIP() << "test-server certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(verification_cert, verification_key));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(client_context.load_verify_locations(verification_cert, path()));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_TRUE(client.get_ssl_stream().verify_peer());
        client.close();
    }
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        EXPECT_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)), ssl_exception);
        client.close();
    }
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls13SniManagerFallsBackToDefaultContext) {
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_done{false};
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
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "unknown.example", nullptr, milliseconds(3000)));
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, TlsClientVerificationRequiresServerIdentity) {
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        (void) pending;
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::peer);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    EXPECT_THROW(client.init_client_ssl(client_context, "", nullptr, milliseconds(3000)), ssl_exception);
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientRejectsTamperedServerFinishedRecord) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.tamper_server_finished_record = true;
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
    EXPECT_NE(stream.last_error().find("record authentication failed"), string::npos) << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ServerAcceptsEmptyClientCertificateWhenPeerVerificationNotRequired) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_verify_mode(ssl_verify::peer);
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[16];
            if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                socket.send_all({buffer, 4});
            }
            served.fetch_add(1);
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
    client.send_all({"ping", 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, Tls13ClientDoesNotOfferSessionWithoutTicket) {
    const byte_vector extensions = make_tls13_sh_valid_extensions();
    const byte_vector body = make_tls13_sh_body(0x0303, 0x1301, 32, byte_vector(32, 0x44), extensions);
    const byte_vector secret(32, 0x5a);
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256, const_byte_view(),
                                const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(),
                                seconds(3600), false, 0, const_byte_view());
    ASSERT_TRUE(session.has_value());
    tls13_server_hello_probe_result result;
    probe_tls13_server_hello(body, make_shared<tls_session>(*session), true, result);
    EXPECT_TRUE(result.connected);
    EXPECT_FALSE(result.established);
}

TEST(TlsResidualTest, Tls12ServerPurgesExpiredSessionWhenStoringDifferentSni) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.set_timeout(1);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "first.example", nullptr, milliseconds(3000)));
        client.close();
    }
    this_thread::sleep_for(milliseconds(2100));
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "second.example", nullptr, milliseconds(3000)));
        client.close();
    }
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls12ClientRejectsAlertBeforeServerHello) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    const vector<byte_vector> alerts = {{0x01, 0x00}, {0x02, 0x28}};
    for (const byte_vector& alert: alerts) {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        fake_tls12_server_options options;
        options.early_alert = alert;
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
        EXPECT_NE(stream.last_error().find("peer sent alert"), string::npos) << stream.last_error().data();
        server_thread.join();
    }
}

TEST(TlsResidualTest, Tls13SniSelectedContextFallsBackFromPsk) {
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    default_context.enable_session_reuse(true);
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    special_context.enable_session_reuse(true);
    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(default_context, milliseconds(3000), sni.get());
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        ASSERT_NE(session, nullptr);
        exported = session;
        client.close();
    }
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "special.example", exported, milliseconds(3000)));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, TlsClientReadCancelsWhenRunningFlagBecomesFalse) {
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
    atomic<bool> running{false};
    client.get_ssl_stream().set_io_deadline(none, &running);
    char buffer[4] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientDoesNotOfferEmptySessionIdentifier) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            char buffer[8];
            (void) socket.receive({buffer, sizeof(buffer)});
            served.fetch_add(1);
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    const byte_vector secret(48, 0x5a);
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                const_byte_view(), const_byte_view(secret.data(), secret.size()), const_byte_view(),
                                system_clock::now(), seconds(3600), false, 0, const_byte_view());
    ASSERT_TRUE(session.has_value());
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", make_shared<tls_session>(*session),
                                           milliseconds(3000)));
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 1);
}

TEST(TlsResidualTest, TlsClientExporterRequiresEstablishedConnection) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    EXPECT_THROW((void) stream.export_keying_material("label", const_byte_view(), 4), ssl_exception);
}

TEST(TlsResidualTest, Tls12ClientFallsBackWhenServerSessionIdLengthDiffers) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    const byte_vector session_id(16, 0x33);
    const byte_vector secret(48, 0x5a);
    const optional<tls_session> session = tls_session::create(
            tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
            const_byte_view(session_id.data(), session_id.size()), const_byte_view(secret.data(), secret.size()),
            const_byte_view(), system_clock::now(), seconds(3600), false, 0, const_byte_view());
    ASSERT_TRUE(session.has_value());
    fake_tls12_server_options options;
    options.server_session_id = byte_vector(32, 0x7a);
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
    stream.set_session(make_shared<tls_session>(*session));
    ASSERT_TRUE(stream.connect());
    EXPECT_FALSE(stream.session_reused());
    server_thread.join();
    EXPECT_TRUE(result.handshake_completed);
}

TEST(TlsResidualTest, Tls12ClientFallsBackWhenServerSessionEchoOrSuiteMismatches) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    struct mismatch_case {
        const char* name;
        tls_cipher_suite session_suite;
        byte_vector server_session_id;
    };
    const vector<mismatch_case> cases = {
            {"session_id_value", tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(16, 0x7a)},
            {"session_suite", tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384, byte_vector(16, 0x33)}};
    for (const mismatch_case& item: cases) {
        SCOPED_TRACE(item.name);
        const byte_vector session_id(16, 0x33);
        const byte_vector secret(48, 0x5a);
        const optional<tls_session> session = tls_session::create(
                tls_version::tls_1_2, item.session_suite, const_byte_view(session_id.data(), session_id.size()),
                const_byte_view(secret.data(), secret.size()), const_byte_view(), system_clock::now(), seconds(3600),
                false, 0, const_byte_view());
        ASSERT_TRUE(session.has_value());
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.enable_tls12_short_connection_acceleration(true);
        fake_tls12_server_options options;
        options.server_session_id = item.server_session_id;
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
        stream.set_session(make_shared<tls_session>(*session));
        ASSERT_TRUE(stream.connect());
        EXPECT_FALSE(stream.session_reused());
        server_thread.join();
        EXPECT_TRUE(result.handshake_completed);
    }
}

TEST(TlsResidualTest, Tls12ClientReadHandlesPostHandshakeCloseNotifyAndWarnings) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    struct alert_case {
        const char* name;
        fake_tls12_server_options::post_mode mode;
        bool close_notify;
    };
    const vector<alert_case> cases = {{"close_notify", fake_tls12_server_options::post_mode::close_notify_alert, true},
                                      {"warning_alert", fake_tls12_server_options::post_mode::warning_alert, false},
                                      {"one_byte_alert", fake_tls12_server_options::post_mode::one_byte_alert, false}};
    for (const alert_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        fake_tls12_server_options options;
        options.mode = item.mode;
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
        char buffer[8] = {};
        if (item.close_notify) {
            EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
            EXPECT_EQ(stream.read(buffer, sizeof(buffer)), 0);
        } else {
            EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
            EXPECT_NE(stream.last_error().find("TLS peer sent an alert"), string::npos) << stream.last_error().data();
        }
        server_thread.join();
        EXPECT_TRUE(result.handshake_completed);
    }
}

TEST(TlsResidualTest, TlsClientWriteTimesOutWhenPeerStopsReading) {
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
            this_thread::sleep_for(milliseconds(1200));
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
    client.get_ssl_stream().set_io_deadline(steady_clock::now() + milliseconds(200));
    const byte_vector payload(8 * 1024 * 1024, 0x55);
    EXPECT_EQ(client.get_ssl_stream().write(payload.data(), payload.size()), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("write timeout"), string::npos)
            << client.get_ssl_stream().last_error().data();
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, TlsClientRejectsIoBeforeHandshake) {
    ssl_context context(ssl_method::tls_client);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    char value = 0;
    EXPECT_EQ(stream.read(&value, 1), -1);
    EXPECT_EQ(stream.write(&value, 1), -1);
}

TEST(TlsResidualTest, Tls12ServerRejectsMalformedResumedClientFinished) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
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
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(2));
                continue;
            }
            try {
                ssl_socket socket(move(*pending));
                socket.init_server_ssl(server_context, milliseconds(2500));
                served.fetch_add(1);
                socket.close();
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    client_context.enable_session_reuse(true);
    byte_vector session_id;
    byte_vector master_secret;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_NE(session, nullptr);
        session_id.assign(session->id().begin(), session->id().end());
        master_secret.assign(session->secret().begin(), session->secret().end());
        ASSERT_EQ(session_id.size(), 32u);
        ASSERT_EQ(master_secret.size(), 48u);
        client.close();
    }
    for (int attempt = 0; attempt < 200 && served.load() < 1; ++attempt) {
        this_thread::sleep_for(milliseconds(10));
    }
    ASSERT_GE(served.load(), 1);
    byte_vector extensions;
    {
        byte_vector name;
        byte_writer name_writer(name);
        name_writer.write_u8(0);
        name_writer.write_be16(9);
        name_writer.write_bytes(reinterpret_cast<const byte_t*>("localhost"), 9);
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        append_extension(extensions, 0x0000, list.data(), list.size());
    }
    {
        const byte_t dummy = 0;
        append_extension(extensions, 0x0017, &dummy, 0);
    }
    const byte_vector client_random(32, 0x42);
    const byte_vector hello = make_custom_client_hello_record(client_random, session_id, byte_vector{0xC0, 0x2F}, 1,
                                                              byte_vector{0x00}, extensions);
    const auto run_case = [&](const int mode) {
        tcp_socket raw;
        raw.open();
        ASSERT_TRUE(raw.connect(*endpoint, milliseconds(5000)));
        raw.send_all({reinterpret_cast<const char*>(hello.data()), hello.size()});
        raw.set_receive_timeout(milliseconds(2000));
        byte_t record_type = 0;
        byte_vector payload;
        ASSERT_TRUE(receive_tls_record(raw, record_type, payload));
        ASSERT_EQ(record_type, 22);
        ASSERT_GE(payload.size(), 38u);
        ASSERT_EQ(payload[0], 2);
        const byte_vector server_random(payload.begin() + 6, payload.begin() + 38);
        byte_vector transcript(hello.begin() + 5, hello.end());
        transcript.insert(transcript.end(), payload.begin(), payload.end());
        const tls_cipher_suite suite = tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256;
        const tls_cipher_traits traits = cipher_traits(suite);
        const tls_hash hash = tls_hash::sha256;
        const byte_vector master(master_secret.begin(), master_secret.end());
        byte_vector seed(server_random);
        seed.insert(seed.end(), client_random.begin(), client_random.end());
        const byte_vector key_block =
                tls12_prf(hash, master.view(), "key expansion", seed.view(), traits.key_length * 2 + 4 * 2);
        tls_traffic_keys client_keys{suite, byte_vector(), byte_vector()};
        client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
        client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(traits.key_length * 2),
                              key_block.begin() + static_cast<ptrdiff_t>(traits.key_length * 2 + 4));
        const byte_vector transcript_digest = tls_hash_digest(hash, transcript.view());
        const byte_vector server_finished =
                tls12_prf(hash, master.view(), "server finished", transcript_digest.view(), 12);
        const byte_vector server_finished_message = build_handshake_message(20, server_finished.view());
        transcript.insert(transcript.end(), server_finished_message.begin(), server_finished_message.end());
        const byte_t ccs = 1;
        send_tls_record(raw, 20, const_byte_view(&ccs, 1));
        if (mode == 0) {
            raw.close();
            this_thread::sleep_for(milliseconds(50));
            return;
        }
        byte_vector message;
        if (mode == 1) {
            const byte_vector bad_finished(12, 0);
            message = build_handshake_message(20, bad_finished.view());
        } else {
            message = build_handshake_message(11, const_byte_view());
        }
        tls_record_layer client_write;
        client_write.init(tls_version::tls_1_2, client_keys, false);
        const byte_vector sealed = client_write.seal(tls_content_type::handshake, message.view());
        ASSERT_FALSE(sealed.empty());
        send_tls_record(raw, 22, sealed.view());
        this_thread::sleep_for(milliseconds(50));
        raw.close();
    };
    run_case(0);
    run_case(1);
    run_case(2);
    stop.store(true);
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientIgnoresCompatibilityChangeCipherSpec) {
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
        serve_fake_tls13_with_compat_ccs(move(pending), certificate_der, key, result);
    });
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    client.close();
    server_thread.join();
    EXPECT_TRUE(result.handshake_started);
}

TEST(TlsResidualTest, Tls12ClientVerifiesTrustedAndRejectsUntrustedServerCertificate) {
    const path verification_cert = test::resource_path("test-server.crt");
    const path verification_key = test::resource_path("test-server.key");
    if (!verification_cert.exists() || !verification_key.exists()) {
        GTEST_SKIP() << "test-server certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(verification_cert, verification_key));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        client_context.set_max_version(tls_version::tls_1_2);
        ASSERT_TRUE(client_context.load_verify_locations(verification_cert, path()));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        EXPECT_TRUE(client.get_ssl_stream().verify_peer());
        client.close();
    }
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        client_context.set_max_version(tls_version::tls_1_2);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        EXPECT_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)), ssl_exception);
        client.close();
    }
    server_thread.join();
    EXPECT_GE(served.load(), 1);
}

TEST(TlsResidualTest, Tls12ServerFallsBackWhenResumedSessionSuiteNotOffered) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context first_context(ssl_method::tls_client);
    first_context.set_verify_mode(ssl_verify::none);
    first_context.set_max_version(tls_version::tls_1_2);
    first_context.enable_tls12_short_connection_acceleration(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(first_context, "localhost", nullptr, milliseconds(3000)));
        exported = client.get_ssl_stream().session();
        ASSERT_NE(exported, nullptr);
        client.close();
    }
    ssl_context second_context(ssl_method::tls_client);
    second_context.set_verify_mode(ssl_verify::none);
    second_context.set_max_version(tls_version::tls_1_2);
    second_context.enable_tls12_short_connection_acceleration(true);
    second_context.set_ciphersuites("TLS_AES_128_GCM_SHA256:ECDHE-RSA-AES256-GCM-SHA384");
    ssl_socket second;
    second.open();
    ASSERT_TRUE(second.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(second.init_client_ssl(second_context, "localhost", exported, milliseconds(3000)));
    EXPECT_FALSE(second.get_ssl_stream().session_reused());
    second.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ServerFallsBackOnIncompletePskOffer) {
    struct psk_offer_case {
        const char* name;
        byte_t modes[3];
        uint8_t mode_count;
        byte_vector psk_data;
    };
    const vector<psk_offer_case> cases = {
            {"missing_identities_length", {0x02, 0x01, 0x01}, 3, byte_vector{0x00, 0x00}},
            {"truncated_identity", {0x02, 0x01, 0x01}, 3, byte_vector{0x00, 0x02, 0x00, 0x01}},
            {"no_dhe_mode", {0x02, 0x00, 0x00}, 3, byte_vector()},
            {"empty_identities", {0x02, 0x01, 0x01}, 3, byte_vector{0x00, 0x02, 0x00, 0x00}}};
    for (const psk_offer_case& item: cases) {
        SCOPED_TRACE(item.name);
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
        context.enable_session_reuse(true);
        byte_vector extra;
        append_extension(extra, 0x002D, item.modes, item.mode_count);
        append_extension(extra, 0x0029, item.psk_data.data(), item.psk_data.size());
        const byte_vector extensions = make_tls13_ch_default_extensions(true, extra);
        const byte_vector record = build_client_hello_record(extensions, 0x1301);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(context, milliseconds(2000));
            } catch (...) {
            }
        });
        tcp_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        client.send_all({reinterpret_cast<const char*>(record.data()), record.size()});
        client.set_receive_timeout(milliseconds(2000));
        byte_t record_type = 0;
        byte_vector payload;
        ASSERT_TRUE(receive_tls_record(client, record_type, payload)) << item.name;
        if (record_type == 22) {
            ASSERT_GE(payload.size(), 4u) << item.name;
            EXPECT_EQ(payload[0], 2) << item.name;
        } else {
            EXPECT_EQ(record_type, 21) << item.name;
            EXPECT_GE(payload.size(), 2u) << item.name;
        }
        client.close();
        server_thread.join();
    }
}

TEST(TlsResidualTest, Tls12ServerRejectsMalformedClientFinished) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_nonblocking(true);
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> stop{false};
    atomic<int> served{0};
    thread server_thread([&]() {
        while (!stop.load()) {
            auto pending = acceptor.accept_nonblock();
            if (!pending) {
                this_thread::sleep_for(milliseconds(2));
                continue;
            }
            try {
                ssl_socket socket(move(*pending));
                socket.init_server_ssl(server_context, milliseconds(2500));
                served.fetch_add(1);
                socket.close();
            } catch (...) {
            }
        }
    });
    const byte_vector client_random(32, 0x42);
    byte_vector hello_extensions;
    {
        const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
        append_extension(hello_extensions, 0x000A, groups, sizeof(groups));
    }
    {
        const byte_t algorithms[6] = {0x00, 0x04, 0x04, 0x01, 0x04, 0x03};
        append_extension(hello_extensions, 0x000D, algorithms, sizeof(algorithms));
    }
    {
        const byte_t formats[2] = {0x01, 0x00};
        append_extension(hello_extensions, 0x000B, formats, sizeof(formats));
    }
    const byte_vector hello = build_client_hello_record(hello_extensions, 0xC02F);
    const auto run_case = [&](const int mode) {
        tcp_socket raw;
        raw.open();
        ASSERT_TRUE(raw.connect(*endpoint, milliseconds(5000)));
        raw.send_all({reinterpret_cast<const char*>(hello.data()), hello.size()});
        raw.set_receive_timeout(milliseconds(2000));
        byte_vector transcript(hello.begin() + 5, hello.end());
        byte_vector server_random;
        byte_vector server_key_exchange;
        bool done = false;
        for (int attempt = 0; attempt < 10 && !done; ++attempt) {
            byte_t record_type = 0;
            byte_vector payload;
            if (!receive_tls_record(raw, record_type, payload) || record_type != 22 || payload.size() < 4) {
                return;
            }
            transcript.insert(transcript.end(), payload.begin(), payload.end());
            if (payload[0] == 2) {
                if (payload.size() < 38) {
                    return;
                }
                server_random.assign(payload.begin() + 6, payload.begin() + 38);
            } else if (payload[0] == 12) {
                server_key_exchange.assign(payload.begin(), payload.end());
            } else if (payload[0] == 14) {
                done = true;
            }
        }
        if (!done || server_random.size() != 32 || server_key_exchange.size() < 40) {
            return;
        }
        const size_t public_length = server_key_exchange[4 + 3];
        if (public_length != 32 || server_key_exchange.size() < 40 + public_length) {
            return;
        }
        x25519_public_key peer_key{};
        for (size_t index = 0; index < 32; ++index) {
            peer_key[index] = server_key_exchange[4 + 4 + index];
        }
        const x25519_private_key client_private = x25519::generate_private();
        const x25519_public_key client_public = x25519::public_from_private(client_private);
        const x25519_public_key shared = x25519::exchange(client_private, peer_key);
        const byte_vector pre_master(shared.begin(), shared.end());
        const byte_vector master_seed = [&]() {
            byte_vector seed(client_random.begin(), client_random.end());
            seed.insert(seed.end(), server_random.begin(), server_random.end());
            return seed;
        }();
        const byte_vector master =
                tls12_prf(tls_hash::sha256, pre_master.view(), "master secret", master_seed.view(), 48);
        byte_vector client_key_exchange;
        client_key_exchange.push_back(32);
        client_key_exchange.insert(client_key_exchange.end(), client_public.begin(), client_public.end());
        const byte_vector cke_message = build_handshake_message(16, client_key_exchange.view());
        send_tls_record(raw, 22, cke_message.view());
        transcript.insert(transcript.end(), cke_message.begin(), cke_message.end());
        byte_vector expansion_seed(server_random);
        expansion_seed.insert(expansion_seed.end(), client_random.begin(), client_random.end());
        const byte_vector key_block =
                tls12_prf(tls_hash::sha256, master.view(), "key expansion", expansion_seed.view(), 40);
        tls_traffic_keys client_keys{tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, byte_vector(), byte_vector()};
        client_keys.key.assign(key_block.begin(), key_block.begin() + 16);
        client_keys.iv.assign(key_block.begin() + 32, key_block.begin() + 36);
        const byte_t ccs = 1;
        send_tls_record(raw, 20, const_byte_view(&ccs, 1));
        if (mode == 0) {
            this_thread::sleep_for(milliseconds(50));
            raw.close();
            return;
        }
        byte_vector message;
        if (mode == 1) {
            const byte_vector bad_finished(12, 0);
            message = build_handshake_message(20, bad_finished.view());
        } else {
            message = build_handshake_message(11, const_byte_view());
        }
        tls_record_layer client_write;
        client_write.init(tls_version::tls_1_2, client_keys, false);
        const byte_vector sealed = client_write.seal(tls_content_type::handshake, message.view());
        if (sealed.empty()) {
            raw.close();
            return;
        }
        send_tls_record(raw, 22, sealed.view());
        this_thread::sleep_for(milliseconds(50));
        raw.close();
    };
    run_case(0);
    run_case(1);
    run_case(2);
    stop.store(true);
    server_thread.join();
    EXPECT_EQ(served.load(), 0);
}

TEST(TlsResidualTest, Tls13ClientRejectsPlaintextChangeCipherSpecAfterHandshake) {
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
        serve_fake_tls13_with_post_plaintext_ccs(move(pending), certificate_der, key, result);
    });
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    char buffer[2] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("unexpected plaintext record in TLS 1.3"), string::npos)
            << client.get_ssl_stream().last_error().data();
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ServerRejectsNonZeroClientHelloCompression) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    const byte_vector extensions = make_tls13_ch_default_extensions(true, byte_vector());
    const byte_vector record = make_custom_client_hello_record(
            byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x01}, extensions);
    EXPECT_TRUE(
            server_custom_context_rejects_record(context, record, static_cast<byte_t>(tls_alert::handshake_failure)));
    const byte_vector empty_compression = make_custom_client_hello_record(
            byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 0, byte_vector(), extensions);
    EXPECT_TRUE(server_custom_context_rejects_record(context, empty_compression,
                                                     static_cast<byte_t>(tls_alert::handshake_failure)));
}

TEST(TlsResidualTest, Tls12ServerHandshakeWithEcdsaChaCha20Suite) {
    const path ec_cert_path = test::resource_path("crypto/ecc-dtls/server-ec.crt");
    const path ec_key_path = test::resource_path("crypto/ecc-dtls/server-ec.key");
    if (!ec_cert_path.exists() || !ec_key_path.exists()) {
        GTEST_SKIP() << "EC certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(ec_cert_path, ec_key_path));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.set_cipher_list("ECDHE-ECDSA-CHACHA20-POLY1305");
    server_context.enable_tls12_short_connection_acceleration(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[16];
                if (socket.receive({buffer, sizeof(buffer)}) > 0) {
                    socket.send_all({buffer, 4});
                }
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.set_cipher_list("ECDHE-ECDSA-CHACHA20-POLY1305");
    client_context.enable_tls12_short_connection_acceleration(true);
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_EQ(client.get_ssl_stream().protocol_version(), tls_version::tls_1_2);
    char zero_size = 0;
    EXPECT_EQ(client.get_ssl_stream().read(&zero_size, 0), 0);
    EXPECT_EQ(client.get_ssl_stream().write(&zero_size, 0), 0);
    client.send_all({"ping", 4});
    char buffer[16];
    ASSERT_EQ(client.receive({buffer, sizeof(buffer)}), 4);
    const shared_ptr<tls_session> exported = client.get_ssl_stream().session();
    ASSERT_NE(exported, nullptr);
    client.close();
    ssl_socket resumed;
    resumed.open();
    ASSERT_TRUE(resumed.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(resumed.init_client_ssl(client_context, "localhost", exported, milliseconds(3000)));
    EXPECT_TRUE(resumed.get_ssl_stream().session_reused());
    resumed.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls12ClientRejectsOversizedHandshakeBuffer) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.overflow_handshake_buffer = true;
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
    EXPECT_NE(stream.last_error().find("handshake buffer limit exceeded"), string::npos) << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientAcceptsNonFinishedMessageBeforeServerFinished) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.send_pre_finished_message = true;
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
    EXPECT_EQ(stream.protocol_version(), tls_version::tls_1_2);
    server_thread.join();
    EXPECT_TRUE(result.handshake_completed);
}

TEST(TlsResidualTest, Tls12ServerSniManagerUsesSelectedContext) {
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(server_cert, server_key));
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(server_cert, server_key));
    auto sni = make_shared<sni_manager>();
    sni->add_host("special.example", move(special_context));
    default_context.set_max_version(tls_version::tls_1_2);
    default_context.enable_tls12_short_connection_acceleration(true);
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    client_context.enable_tls12_short_connection_acceleration(true);
    const byte_vector session_id(16, 0x33);
    const byte_vector secret(48, 0x5a);
    const optional<tls_session> offered = tls_session::create(
            tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
            const_byte_view(session_id.data(), session_id.size()), const_byte_view(secret.data(), secret.size()),
            const_byte_view(), system_clock::now(), seconds(3600), false, 0, const_byte_view());
    ASSERT_TRUE(offered.has_value());
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<bool> server_done{false};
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
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "special.example", make_shared<tls_session>(*offered),
                                           milliseconds(3000)));
    EXPECT_FALSE(client.get_ssl_stream().session_reused());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls12ServerUsesSignatureAlgorithmsCertWithoutSignatureAlgorithms) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_max_version(tls_version::tls_1_2);
    byte_vector extensions;
    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
    append_extension(extensions, 0x000A, groups, sizeof(groups));
    const byte_t formats[2] = {0x01, 0x00};
    append_extension(extensions, 0x000B, formats, sizeof(formats));
    const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x01};
    append_extension(extensions, 0x0012, algorithms, sizeof(algorithms));
    const byte_vector record = build_client_hello_record(extensions, 0xC02F);
    tls12_server_raw_flight_result result;
    probe_tls12_server_raw_flight(context, record, {}, result);
    EXPECT_TRUE(result.connected);
    EXPECT_TRUE(result.reached_server_hello_done);
    EXPECT_FALSE(result.alert_received);
}

TEST(TlsResidualTest, Tls12ClientRejectsUnsupportedClientCertificateSignatureAlgorithm) {
    const path client_cert_path = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key_path = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    if (!client_cert_path.exists() || !client_key_path.exists()) {
        GTEST_SKIP() << "mTLS fixtures are missing";
    }
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    ASSERT_TRUE(client_context.load_certificate(client_cert_path, client_key_path));
    fake_tls12_server_options options;
    options.send_certificate_request = true;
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
    EXPECT_NE(stream.last_error().find("no mutually supported client certificate signature algorithm"), string::npos)
            << stream.last_error().data();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientIgnoresHelloRequestAfterHelloRetryRequest) {
    tls13_hrr_probe_result result;
    probe_tls13_client_hrr(21, true, result);
    EXPECT_TRUE(result.connected);
    EXPECT_FALSE(result.established);
    EXPECT_FALSE(result.error.empty()) << result.error.data();
}

TEST(TlsResidualTest, Tls13ServerFallsBackWhenPeerVerificationNeedsClientCertificate) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_verify_mode(ssl_verify::peer);
    server_context.enable_session_reuse(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.enable_session_reuse(true);
    shared_ptr<tls_session> exported;
    {
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        shared_ptr<tls_session> session = client.get_ssl_stream().session();
        for (int attempt = 0; attempt < 100 && session == nullptr; ++attempt) {
            client.drain_session_tickets();
            session = client.get_ssl_stream().session();
            if (session == nullptr) {
                this_thread::sleep_for(milliseconds(20));
            }
        }
        ASSERT_NE(session, nullptr);
        exported = session;
        client.close();
    }
    ssl_socket second;
    second.open();
    ASSERT_TRUE(second.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(second.init_client_ssl(client_context, "localhost", exported, milliseconds(3000)));
    EXPECT_FALSE(second.get_ssl_stream().session_reused());
    second.close();
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls13ServerRejectsEmptyPreSharedKeyExtensionAtEnd) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.enable_session_reuse(true);
    byte_vector extra;
    const byte_t modes[3] = {0x02, 0x01, 0x01};
    append_extension(extra, 0x002D, modes, sizeof(modes));
    const byte_t dummy = 0;
    append_extension(extra, 0x0029, &dummy, 0);
    const byte_vector extensions = make_tls13_ch_default_extensions(true, extra);
    const byte_vector record = build_client_hello_record(extensions, 0x1301);
    EXPECT_TRUE(
            server_custom_context_rejects_record(context, record, static_cast<byte_t>(tls_alert::illegal_parameter)));
}

TEST(TlsResidualTest, Tls12ServerAcceptsRecordVersionMinorFour) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_max_version(tls_version::tls_1_2);
    byte_vector record = tls12_valid_client_hello_record();
    ASSERT_GE(record.size(), 5u);
    record[2] = 0x04;
    tls12_server_raw_flight_result result;
    probe_tls12_server_raw_flight(context, record, {}, result);
    EXPECT_TRUE(result.connected);
    EXPECT_TRUE(result.reached_server_hello_done);
    EXPECT_FALSE(result.alert_received);
}

TEST(TlsResidualTest, Tls12ServerClassifiesEccSuiteRangeBoundaries) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_max_version(tls_version::tls_1_2);
    const byte_t boundaries[] = {0xC0, 0x01, 0xC0, 0xFF, 0xCC, 0xA8, 0xCC, 0xAD, 0x13, 0x01, 0x13, 0x05};
    for (size_t offset = 0; offset + 1 < sizeof(boundaries); offset += 2) {
        SCOPED_TRACE(offset / 2);
        byte_vector suites = {boundaries[offset], boundaries[offset + 1], 0x00, 0x9C};
        const byte_vector extensions = tls12_valid_client_extensions();
        const byte_vector record = make_custom_client_hello_record(byte_vector(32, 0x42), byte_vector(), suites, 1,
                                                                   byte_vector{0x00}, extensions);
        const string error = server_record_error(context, record);
        const uint16_t suite = static_cast<uint16_t>((boundaries[offset] << 8) | boundaries[offset + 1]);
        EXPECT_FALSE(error.empty());
        if (suite == 0xCCA8) {
            EXPECT_EQ(error.find("no common TLS 1.2 cipher suite"), string::npos) << error.data();
        } else {
            EXPECT_NE(error.find("no common TLS 1.2 cipher suite"), string::npos) << error.data();
        }
    }
}

TEST(TlsResidualTest, Tls12ServerClassifiesSupportedGroupRangeBoundaries) {
    struct group_case {
        uint16_t group;
        bool ecc;
    };
    const vector<group_case> cases = {{0x0016, false}, {0x0017, true}, {0x001E, true}, {0x001F, false}};
    for (const group_case& item: cases) {
        SCOPED_TRACE(item.group);
        ssl_context context(ssl_method::tls_server);
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
        context.set_max_version(tls_version::tls_1_2);
        byte_vector extensions;
        const byte_t groups[4] = {0x00, 0x02, static_cast<byte_t>(item.group >> 8),
                                  static_cast<byte_t>(item.group & 0xFF)};
        append_extension(extensions, 0x000A, groups, sizeof(groups));
        const byte_t algorithms[4] = {0x00, 0x02, 0x04, 0x01};
        append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
        const byte_vector record = make_custom_client_hello_record(
                byte_vector(32, 0x42), byte_vector(), byte_vector{0x00, 0x9C}, 1, byte_vector{0x00}, extensions);
        const string error = server_record_error(context, record);
        if (item.ecc) {
            EXPECT_NE(error.find("elliptic-curve extensions"), string::npos) << error.data();
        } else {
            EXPECT_NE(error.find("no common TLS 1.2 cipher suite"), string::npos) << error.data();
        }
    }
}

TEST(TlsResidualTest, Tls13ClientRejectsFourBytePostHandshakeMessage) {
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
        serve_fake_tls13_with_empty_post_handshake(move(pending), certificate_der, key, result);
    });
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    char buffer[2] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("malformed NewSessionTicket"), string::npos)
            << client.get_ssl_stream().last_error().data();
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ServerCacheKeepsExactlyOneSessionAndUsesThirtyTwoByteId) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    server_context.enable_session_reuse(true);
    server_context.set_session_cache_size(1_B);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    atomic<int> served{0};
    thread server_thread([&]() {
        for (int index = 0; index < 2; ++index) {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
                served.fetch_add(1);
            } catch (...) {
            }
        }
    });
    shared_ptr<tls_session> exported;
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.enable_tls12_short_connection_acceleration(true);
        client_context.enable_session_reuse(true);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        exported = client.get_ssl_stream().session();
        ASSERT_NE(exported, nullptr);
        ASSERT_EQ(exported->id().size(), 32u);
        client.close();
    }
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.enable_tls12_short_connection_acceleration(true);
        client_context.enable_session_reuse(true);
        ssl_socket resumed;
        resumed.open();
        ASSERT_TRUE(resumed.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(resumed.init_client_ssl(client_context, "localhost", exported, milliseconds(3000)));
        EXPECT_TRUE(resumed.get_ssl_stream().session_reused());
        resumed.close();
    }
    server_thread.join();
    EXPECT_EQ(served.load(), 2);
}

TEST(TlsResidualTest, Tls12ExporterAcceptsMaxLabelAndContextLengths) {
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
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
            char buffer[8];
            (void) socket.receive({buffer, sizeof(buffer)});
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
    const string max_label(65535, 'a');
    const byte_vector max_context(65535, 0x5a);
    byte_vector ignore;
    EXPECT_EQ(client.get_ssl_stream().export_keying_material(max_label.view(), max_context.view(), 4).size(), 4u);
    const string too_long_label(65536, 'a');
    const byte_vector too_long_context(65536, 0x5a);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(too_long_label.view(), max_context.view(), 4),
                 value_exception);
    EXPECT_THROW(ignore = client.get_ssl_stream().export_keying_material(max_label.view(), too_long_context.view(), 4),
                 value_exception);
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientRejectsHandshakeBufferAtExactLimit) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.exact_handshake_buffer = true;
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
    EXPECT_NE(stream.last_error().find("connection closed"), string::npos) << stream.last_error().data();
    EXPECT_EQ(stream.last_error().find("handshake buffer limit exceeded"), string::npos);
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientHandlesPostHandshakeBufferAtExactLimit) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.mode = fake_tls12_server_options::post_mode::exact_handshake_buffer_stream;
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
    char buffer[2] = {};
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(stream.last_error().find("connection closed"), string::npos) << stream.last_error().data();
    EXPECT_EQ(stream.last_error().find("handshake buffer limit exceeded"), string::npos);
    server_thread.join();
}

TEST(TlsResidualTest, Tls12ClientAcceptsExactlyThirtyTwoHandshakeChangeCipherSpecs) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.handshake_ccs = 32;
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
    server_thread.join();
    EXPECT_TRUE(result.handshake_completed);
}

TEST(TlsResidualTest, Tls12ClientReadsExactlyThirtyTwoPostHandshakeChangeCipherSpecs) {
    byte_vector certificate_der;
    private_key key;
    ASSERT_TRUE(load_certificate_der(server_cert, certificate_der));
    ASSERT_TRUE(load_private_key(server_key, key));
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_max_version(tls_version::tls_1_2);
    fake_tls12_server_options options;
    options.mode = fake_tls12_server_options::post_mode::ccs_at_limit;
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
    char buffer[2] = {};
    EXPECT_EQ(stream.read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(stream.last_error().find("connection closed"), string::npos) << stream.last_error().data();
    EXPECT_EQ(stream.last_error().find("too many ChangeCipherSpec records"), string::npos);
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ClientHandlesPostHandshakeBufferAtExactLimit) {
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
        serve_fake_tls13_with_exact_post_handshake_buffer(move(pending), certificate_der, key, result);
    });
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    char buffer[2] = {};
    EXPECT_EQ(client.get_ssl_stream().read(buffer, sizeof(buffer)), -1);
    EXPECT_NE(client.get_ssl_stream().last_error().find("connection closed"), string::npos)
            << client.get_ssl_stream().last_error().data();
    EXPECT_EQ(client.get_ssl_stream().last_error().find("handshake buffer limit exceeded"), string::npos);
    client.close();
    server_thread.join();
}

TEST(TlsResidualTest, Tls13ServerAcceptsSingleSupportedVersion) {
    ssl_context context(ssl_method::tls_server);
    ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    context.set_min_version(tls_version::tls_1_3);
    byte_vector extensions;
    const byte_t versions[3] = {0x01, 0x03, 0x04};
    append_extension(extensions, 0x002B, versions, sizeof(versions));
    const byte_t groups[4] = {0x00, 0x02, 0x00, 0x1D};
    append_extension(extensions, 0x000A, groups, sizeof(groups));
    const byte_t algorithms[8] = {0x00, 0x06, 0x08, 0x04, 0x04, 0x03, 0x04, 0x01};
    append_extension(extensions, 0x000D, algorithms, sizeof(algorithms));
    const byte_vector share = make_key_share_data();
    append_extension(extensions, 0x0033, share.data(), share.size());
    const byte_vector record = make_custom_client_hello_record(
            byte_vector(32, 0x42), byte_vector(), byte_vector{0x13, 0x01}, 1, byte_vector{0x00}, extensions);
    const string error = server_record_error(context, record);
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(error.find("TLS 1.3 is required"), string::npos);
}

TEST(TlsResidualTest, Tls12ClientAutomaticallyValidatesStapledOcspResponse) {
    tls_ocsp_handshake_result result;
    ASSERT_TRUE(run_tls12_ocsp_handshake(true, true, false, server_rsa_ocsp_good(), result));
    ASSERT_TRUE(result.connected);
    EXPECT_TRUE(result.established);
    EXPECT_TRUE(result.verified);
    EXPECT_EQ(result.peer_ocsp_response_count, 1u);
    EXPECT_TRUE(result.tls12_server.handshake_completed);
}

TEST(TlsResidualTest, Tls12ClientRejectsInvalidStapledOcspResponses) {
    byte_vector tampered = server_rsa_ocsp_good();
    ASSERT_FALSE(tampered.empty());
    tampered.back() ^= 0x01;
    const byte_vector mismatched = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(mismatched.empty());
    struct ocsp_case {
        const char* name;
        byte_vector response;
        int alert;
        const char* error;
    };
    const vector<ocsp_case> cases = {
            {"revoked", server_rsa_ocsp_revoked(), static_cast<int>(tls_alert::certificate_revoked), "revoked"},
            {"expired", server_rsa_ocsp_expired(), static_cast<int>(tls_alert::bad_certificate_status_response),
             "OCSP"},
            {"unknown", server_rsa_ocsp_unknown(), static_cast<int>(tls_alert::bad_certificate_status_response),
             "OCSP"},
            {"bad_signature", tampered, static_cast<int>(tls_alert::bad_certificate_status_response), "OCSP"},
            {"mismatched_certificate", mismatched, static_cast<int>(tls_alert::bad_certificate_status_response),
             "does not match"}};
    for (const ocsp_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls_ocsp_handshake_result result;
        ASSERT_TRUE(run_tls12_ocsp_handshake(true, true, true, item.response, result));
        ASSERT_TRUE(result.connected);
        EXPECT_FALSE(result.established);
        EXPECT_TRUE(result.tls12_server.client_alert_received);
        EXPECT_EQ(static_cast<int>(result.tls12_server.client_alert_description), item.alert);
        EXPECT_NE(result.error.find(item.error), string::npos) << result.error.data();
    }
}

TEST(TlsResidualTest, Tls12ClientSkipsStapledOcspValidationWhenPeerVerificationIsDisabled) {
    tls_ocsp_handshake_result result;
    ASSERT_TRUE(run_tls12_ocsp_handshake(false, true, false, server_rsa_ocsp_revoked(), result));
    ASSERT_TRUE(result.connected);
    EXPECT_TRUE(result.established);
    EXPECT_TRUE(result.tls12_server.handshake_completed);
    EXPECT_EQ(result.peer_ocsp_response_count, 1u);
}

TEST(TlsResidualTest, Tls13ClientAutomaticallyValidatesStapledOcspResponse) {
    tls_ocsp_handshake_result result;
    ASSERT_TRUE(run_tls13_ocsp_handshake(true, true, false, server_rsa_ocsp_good(), result));
    ASSERT_TRUE(result.connected);
    EXPECT_TRUE(result.established);
    EXPECT_TRUE(result.verified);
    EXPECT_EQ(result.peer_ocsp_response_count, 1u);
    EXPECT_TRUE(result.tls13_server.handshake_started);
    EXPECT_TRUE(result.tls13_server.connected);
}

TEST(TlsResidualTest, Tls13ClientRejectsInvalidStapledOcspResponses) {
    byte_vector tampered = server_rsa_ocsp_good();
    ASSERT_FALSE(tampered.empty());
    tampered.back() ^= 0x01;
    const byte_vector mismatched = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(mismatched.empty());
    struct ocsp_case {
        const char* name;
        byte_vector response;
        int alert;
        const char* error;
    };
    const vector<ocsp_case> cases = {
            {"revoked", server_rsa_ocsp_revoked(), static_cast<int>(tls_alert::certificate_revoked), "revoked"},
            {"expired", server_rsa_ocsp_expired(), static_cast<int>(tls_alert::bad_certificate_status_response),
             "OCSP"},
            {"unknown", server_rsa_ocsp_unknown(), static_cast<int>(tls_alert::bad_certificate_status_response),
             "OCSP"},
            {"bad_signature", tampered, static_cast<int>(tls_alert::bad_certificate_status_response), "OCSP"},
            {"mismatched_certificate", mismatched, static_cast<int>(tls_alert::bad_certificate_status_response),
             "does not match"}};
    for (const ocsp_case& item: cases) {
        SCOPED_TRACE(item.name);
        tls_ocsp_handshake_result result;
        ASSERT_TRUE(run_tls13_ocsp_handshake(true, true, true, item.response, result));
        ASSERT_TRUE(result.connected);
        EXPECT_FALSE(result.established);
        EXPECT_TRUE(result.tls13_server.received_alert);
        EXPECT_EQ(static_cast<int>(result.tls13_server.alert_description), item.alert);
        EXPECT_NE(result.error.find(item.error), string::npos) << result.error.data();
    }
}

TEST(TlsResidualTest, Tls13ClientSkipsStapledOcspValidationWhenPeerVerificationIsDisabled) {
    tls_ocsp_handshake_result result;
    ASSERT_TRUE(run_tls13_ocsp_handshake(false, true, false, server_rsa_ocsp_revoked(), result));
    ASSERT_TRUE(result.connected);
    EXPECT_TRUE(result.established);
    EXPECT_TRUE(result.tls13_server.connected);
    EXPECT_EQ(result.peer_ocsp_response_count, 1u);
}

TEST(TlsResidualTest, Tls13ClientAcceptsStapledOcspWithChainIndexPlaceholders) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    string cert_pem;
    string key_pem;
    string ca_pem;
    ASSERT_TRUE(read_text_file(cert_path, cert_pem));
    ASSERT_TRUE(read_text_file(key_path, key_pem));
    ASSERT_TRUE(read_text_file(ca_path, ca_pem));
    string chain_pem = cert_pem;
    chain_pem.push_back('\n');
    chain_pem += ca_pem;
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(chain_pem, key_pem));
    ASSERT_NO_THROW(server_context.set_ocsp_stapling_responses({byte_vector(), server_rsa_ocsp_ca_good()}));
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
    client_context.set_verify_mode(ssl_verify::peer);
    ASSERT_TRUE(client_context.load_verify_locations(ca_path, path()));
    client_context.set_revocation_policy(ssl_revocation_policy::strict);
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.set_max_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
    EXPECT_TRUE(client.get_ssl_stream().verify_peer());
    const vector<ocsp_response> responses = client.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 2u);
    EXPECT_FALSE(responses[0].is_valid());
    EXPECT_TRUE(responses[1].is_valid());
    EXPECT_EQ(responses[1].der(), server_rsa_ocsp_ca_good());
    client.close();
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls13ClientValidatesStapledOcspFromSniSelectedCredential) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    ssl_context default_context(ssl_method::tls_server);
    ASSERT_TRUE(default_context.load_certificate(cert_path, key_path));
    ASSERT_TRUE(default_context.load_verify_locations(ca_path, path()));
    ASSERT_NO_THROW(default_context.set_ocsp_response(server_rsa_ocsp_revoked().view()));
    default_context.set_min_version(tls_version::tls_1_3);
    ssl_context special_context(ssl_method::tls_server);
    ASSERT_TRUE(special_context.load_certificate(cert_path, key_path));
    ASSERT_TRUE(special_context.load_verify_locations(ca_path, path()));
    ASSERT_NO_THROW(special_context.set_ocsp_response(server_rsa_ocsp_good().view()));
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
    client_context.set_verify_mode(ssl_verify::peer);
    ASSERT_TRUE(client_context.load_verify_locations(ca_path, path()));
    client_context.set_min_version(tls_version::tls_1_3);
    client_context.set_max_version(tls_version::tls_1_3);
    client_context.enable_ocsp_stapling();
    tcp_socket socket;
    socket.open();
    ASSERT_TRUE(socket.connect(*endpoint, milliseconds(5000)));
    ssl_stream stream(client_context);
    stream.set_fd(socket.native_handle());
    stream.set_sni_hostname("special.example");
    stream.set_peer_identity("localhost");
    ASSERT_TRUE(stream.connect());
    EXPECT_TRUE(stream.verify_peer());
    const vector<ocsp_response> responses = stream.peer_ocsp_responses();
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0].der(), server_rsa_ocsp_good());
    server_thread.join();
    EXPECT_TRUE(server_done.load());
}

TEST(TlsResidualTest, Tls12ClientClampsAcceleratedSessionLifetime) {
    struct lifetime_case {
        long configured;
        int64_t expected;
    };
    const lifetime_case cases[] = {{3600, 300}, {120, 120}};
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    server_context.set_max_version(tls_version::tls_1_2);
    server_context.enable_tls12_short_connection_acceleration(true);
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    thread server_thread([&]() {
        for (const lifetime_case& item: cases) {
            (void) item;
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                char buffer[8];
                (void) socket.receive({buffer, sizeof(buffer)});
            } catch (...) {
            }
        }
    });
    for (const lifetime_case& item: cases) {
        SCOPED_TRACE(item.configured);
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        client_context.set_max_version(tls_version::tls_1_2);
        client_context.set_timeout(item.configured);
        client_context.enable_tls12_short_connection_acceleration(true);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        const shared_ptr<tls_session> session = client.get_ssl_stream().session();
        ASSERT_NE(session, nullptr);
        EXPECT_EQ(session->lifetime().count(), item.expected);
        client.close();
    }
    server_thread.join();
}

TEST(TlsResidualTest, TlsServerEnforcesClientCertificateRevocation) {
    const path test_cert = test::resource_path("test-server.crt");
    const path test_key = test::resource_path("test-server.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    const path client_cert = test::resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key = test::resource_path("crypto/ecc-dtls/client-rsa.key");
    if (!test_cert.exists() || !test_key.exists() || !ca_path.exists() || !client_cert.exists() ||
        !client_key.exists()) {
        GTEST_SKIP() << "revocation fixtures are missing";
    }
    {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(test_cert, test_key));
        ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
        server_context.require_client_certificate();
        server_context.set_revocation_policy(ssl_revocation_policy::required);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        bool server_ok = false;
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                server_ok = true;
            } catch (...) {
            }
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(client_context.load_certificate(client_cert, client_key));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        try {
            client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000));
        } catch (...) {
        }
        server_thread.join();
        EXPECT_FALSE(server_ok);
        client.close();
    }
    {
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(test_cert, test_key));
        ASSERT_TRUE(server_context.load_verify_locations(test_cert, path()));
        server_context.require_client_certificate();
        server_context.set_revocation_policy(ssl_revocation_policy::required);
        tcp_acceptor acceptor;
        acceptor.open(ip_address::loopback());
        const optional<ip_address> endpoint = acceptor.local_endpoint();
        ASSERT_TRUE(endpoint.has_value());
        bool server_ok = false;
        thread server_thread([&]() {
            auto pending = acceptor.accept();
            try {
                ssl_socket socket(move(pending));
                socket.init_server_ssl(server_context, milliseconds(3000));
                server_ok = true;
            } catch (...) {
            }
        });
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(client_context.load_certificate(test_cert, test_key));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        server_thread.join();
        EXPECT_TRUE(server_ok);
        client.close();
    }
}

TEST(TlsResidualTest, Tls13ClientEnforcesRequiredOcspAndRevocation) {
    tls_ocsp_handshake_result missing;
    ASSERT_TRUE(
            run_tls13_ocsp_handshake(true, true, true, byte_vector(), missing, true, ssl_revocation_policy::required));
    ASSERT_TRUE(missing.connected);
    EXPECT_FALSE(missing.established);
    EXPECT_TRUE(missing.tls13_server.received_alert);
    EXPECT_EQ(static_cast<int>(missing.tls13_server.alert_description),
              static_cast<int>(tls_alert::bad_certificate_status_response));
    EXPECT_NE(missing.error.find("required OCSP"), string::npos) << missing.error.data();

    tls_ocsp_handshake_result good;
    ASSERT_TRUE(run_tls13_ocsp_handshake(true, true, false, server_rsa_ocsp_good(), good, true,
                                         ssl_revocation_policy::required));
    ASSERT_TRUE(good.connected);
    EXPECT_TRUE(good.established);
    EXPECT_TRUE(good.verified);
    EXPECT_EQ(good.peer_ocsp_response_count, 1u);

    tls_ocsp_handshake_result missing_revocation;
    ASSERT_TRUE(run_tls13_ocsp_handshake(true, true, true, byte_vector(), missing_revocation, false,
                                         ssl_revocation_policy::required));
    ASSERT_TRUE(missing_revocation.connected);
    EXPECT_FALSE(missing_revocation.established);
    EXPECT_TRUE(missing_revocation.tls13_server.received_alert);
    EXPECT_EQ(static_cast<int>(missing_revocation.tls13_server.alert_description),
              static_cast<int>(tls_alert::bad_certificate_status_response));
    EXPECT_NE(missing_revocation.error.find("revocation"), string::npos) << missing_revocation.error.data();
}

TEST(TlsResidualTest, Tls12ClientEnforcesRequiredOcspAndRevocation) {
    tls_ocsp_handshake_result missing;
    ASSERT_TRUE(
            run_tls12_ocsp_handshake(true, true, true, byte_vector(), missing, true, ssl_revocation_policy::required));
    ASSERT_TRUE(missing.connected);
    EXPECT_FALSE(missing.established);
    EXPECT_TRUE(missing.tls12_server.client_alert_received);
    EXPECT_EQ(static_cast<int>(missing.tls12_server.client_alert_description),
              static_cast<int>(tls_alert::bad_certificate_status_response));
    EXPECT_NE(missing.error.find("required OCSP"), string::npos) << missing.error.data();

    tls_ocsp_handshake_result good;
    ASSERT_TRUE(run_tls12_ocsp_handshake(true, true, false, server_rsa_ocsp_good(), good, true,
                                         ssl_revocation_policy::required));
    ASSERT_TRUE(good.connected);
    EXPECT_TRUE(good.established);
    EXPECT_TRUE(good.verified);
    EXPECT_EQ(good.peer_ocsp_response_count, 1u);

    tls_ocsp_handshake_result missing_revocation;
    ASSERT_TRUE(run_tls12_ocsp_handshake(true, true, true, byte_vector(), missing_revocation, false,
                                         ssl_revocation_policy::required));
    ASSERT_TRUE(missing_revocation.connected);
    EXPECT_FALSE(missing_revocation.established);
    EXPECT_TRUE(missing_revocation.tls12_server.client_alert_received);
    EXPECT_EQ(static_cast<int>(missing_revocation.tls12_server.client_alert_description),
              static_cast<int>(tls_alert::bad_certificate_status_response));
    EXPECT_NE(missing_revocation.error.find("revocation"), string::npos) << missing_revocation.error.data();
}

TEST(TlsResidualTest, RevocationHelperRequiresValidNonRevokedStatus) {
    string root_pem;
    string good_pem;
    string revoked_pem;
    string crl_pem;
    string expired_crl_pem;
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/revocation_root.crt"), root_pem));
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/revocation_leaf_direct.crt"), good_pem));
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/revocation_leaf_direct_revoked.crt"), revoked_pem));
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/revocation_root.crl"), crl_pem));
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/revocation_root_expired.crl"), expired_crl_pem));
    const optional<x509_cert> root = x509_cert::parse_pem(root_pem.view());
    const optional<x509_cert> good = x509_cert::parse_pem(good_pem.view());
    const optional<x509_cert> revoked = x509_cert::parse_pem(revoked_pem.view());
    const optional<crl> list = crl::parse_pem(crl_pem.view());
    const optional<crl> expired = crl::parse_pem(expired_crl_pem.view());
    ASSERT_TRUE(root.has_value());
    ASSERT_TRUE(good.has_value());
    ASSERT_TRUE(revoked.has_value());
    ASSERT_TRUE(list.has_value());
    ASSERT_TRUE(expired.has_value());
    x509_store store;
    store.add_certificate(*root);
    const vector<x509_cert> good_chain{*good, *root};
    const vector<x509_cert> revoked_chain{*revoked, *root};
    const system_clock::time_point now = system_clock::now();

    const inner::revocation_result accepted =
            inner::evaluate_leaf_revocation(*good, good_chain, store, {*list}, {}, {}, true, false, now);
    EXPECT_EQ(accepted.verdict, inner::revocation_verdict::good);
    const inner::revocation_result rejected =
            inner::evaluate_leaf_revocation(*revoked, revoked_chain, store, {*list}, {}, {}, true, false, now);
    EXPECT_EQ(rejected.verdict, inner::revocation_verdict::revoked);
    const inner::revocation_result missing =
            inner::evaluate_leaf_revocation(*good, good_chain, store, {}, {}, {}, true, false, now);
    EXPECT_EQ(missing.verdict, inner::revocation_verdict::invalid);
    const inner::revocation_result expired_result =
            inner::evaluate_leaf_revocation(*good, good_chain, store, {*expired}, {}, {}, true, false, now);
    EXPECT_EQ(expired_result.verdict, inner::revocation_verdict::invalid);
    const inner::revocation_result missing_staple =
            inner::evaluate_leaf_revocation(*good, good_chain, store, {*list}, {}, {}, false, true, now);
    EXPECT_EQ(missing_staple.verdict, inner::revocation_verdict::invalid);
}

TEST(TlsResidualTest, MustStapleCertificateForcesOcspStapling) {
    const char* must_staple_pem = R"NEFORCE_CERT(-----BEGIN CERTIFICATE-----
MIICxTCCAmugAwIBAgIULdzuWVUKY1emMOxQxlY0ccantkcwCgYIKoZIzj0EAwIw
HzEdMBsGA1UEAwwUTmVGb3JjZSBEVExTIFRlc3QgQ0EwHhcNMjcwMTAyMTIzMzI2
WhcNMzYxMjMwMTIzMzI2WjAUMRIwEAYDVQQDDAlsb2NhbGhvc3QwggEiMA0GCSqG
SIb3DQEBAQUAA4IBDwAwggEKAoIBAQDe9QS658ho3fkoAPrtwJqlbs5AwvRGgMLj
CptRkRJhmCzR7T3o7WDvUSbpVxDgBCf6cJEdSWj+9GJZ2jwNU9z7vccCrm7056x2
MSuJv/dDYayHO3qSmmGZ9+9WYLpUNAAEyXM5nvZcURk2wpUyye+sIJXrTj82eVB3
3Vp2kJWFYNup1HPOtfmAb8T5rxBID9IMWBFdVjktTdyZQ7lOAxSFXmjY2m7w9Nyy
YnJoDuwC+Pd0sH3gUJRFkseW+BLemDTasFhvJswOb5RRQpsA38cjnDGsnRQvtnVz
SUBizNnRpXVUG9tPcT1wcWsFctWekBxlDiZTjTNg1Yg8IgLkKfLNAgMBAAGjgcQw
gcEwCQYDVR0TBAIwADALBgNVHQ8EBAMCBaAwEwYDVR0lBAwwCgYIKwYBBQUHAwEw
GgYDVR0RBBMwEYIJbG9jYWxob3N0hwR/AAABMBEGCCsGAQUFBwEYBAUwAwIBBTAd
BgNVHQ4EFgQUzh63xokgkkkJztl9LNK9ZQ6VW34wRAYDVR0jBD0wO6EjpCEwHzEd
MBsGA1UEAwwUTmVGb3JjZSBEVExTIFRlc3QgQ0GCFF4t1Ghbxaf40xdXTgSbRPUb
pwCLMAoGCCqGSM49BAMCA0gAMEUCIBHUn+puzsGLGktyDOr82j87QNcNVVd/dLG4
XsFR+cjLAiEAnVnuiM8xLytJZdK+L3dPTI6aLNt7IkpCW1N0e4jIBXQ=
-----END CERTIFICATE-----
)NEFORCE_CERT";
    const optional<x509_cert> parsed = x509_cert::parse_pem(string_view(must_staple_pem));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_TRUE(inner::certificate_requires_ocsp_stapling(*parsed));

    string key_pem;
    ASSERT_TRUE(read_text_file(test::resource_path("crypto/ecc-dtls/server-rsa.key"), key_pem));
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_NO_THROW(server_context.load_certificate_memory(must_staple_pem, key_pem));
    tcp_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    const optional<ip_address> endpoint = acceptor.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    bool server_ok = false;
    thread server_thread([&]() {
        auto pending = acceptor.accept();
        try {
            ssl_socket socket(move(pending));
            socket.init_server_ssl(server_context, milliseconds(3000));
            server_ok = true;
        } catch (...) {
        }
    });
    ssl_context client_context(ssl_method::tls_client);
    client_context.set_verify_mode(ssl_verify::peer);
    ASSERT_TRUE(client_context.load_verify_locations(test::resource_path("crypto/ecc-dtls/ca.crt"), path()));
    ssl_socket client;
    client.open();
    ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
    bool rejected = false;
    try {
        client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000));
    } catch (...) {
        rejected = true;
    }
    server_thread.join();
    EXPECT_TRUE(rejected);
    EXPECT_FALSE(server_ok);
    client.close();
}

TEST(TlsResidualTest, ServerRejectsInvalidOcspStaplingConfiguration) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    const byte_vector mismatched = read_file("tests/resource/crypto/ocsp_good_sha256.der");
    ASSERT_FALSE(mismatched.empty());
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(cert_path, key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    EXPECT_NO_THROW(server_context.set_ocsp_stapling_responses({server_rsa_ocsp_good()}));
    EXPECT_THROW(server_context.set_ocsp_stapling_responses({server_rsa_ocsp_expired()}), value_exception);
    EXPECT_THROW(server_context.set_ocsp_stapling_responses({server_rsa_ocsp_unknown()}), value_exception);
    EXPECT_THROW(server_context.set_ocsp_stapling_responses({mismatched}), value_exception);
}

TEST(TlsResidualTest, DefaultRevocationPolicyRequiresEvidence) {
    const path cert_path = test::resource_path("crypto/ecc-dtls/server-rsa.crt");
    const path key_path = test::resource_path("crypto/ecc-dtls/server-rsa.key");
    const path ca_path = test::resource_path("crypto/ecc-dtls/ca.crt");
    if (!cert_path.exists() || !key_path.exists() || !ca_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    ssl_context server_context(ssl_method::tls_server);
    ASSERT_TRUE(server_context.load_certificate(cert_path, key_path));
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
            } catch (...) {
            }
        }
    });
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(client_context.load_verify_locations(ca_path, path()));
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        EXPECT_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)), ssl_exception);
        client.close();
    }
    {
        ssl_context client_context(ssl_method::tls_client);
        client_context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(client_context.load_verify_locations(ca_path, path()));
        client_context.set_revocation_policy(ssl_revocation_policy::strict);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        client.close();
    }
    server_thread.join();
}

TEST(TlsResidualTest, ExplicitTrustAnchorExemptFromRevocationProof) {
    const path cert_path = test::resource_path("test-server.crt");
    const path key_path = test::resource_path("test-server.key");
    if (!cert_path.exists() || !key_path.exists()) {
        GTEST_SKIP() << "server fixtures are missing";
    }
    for (const tls_version version: {tls_version::tls_1_2, tls_version::tls_1_3}) {
        SCOPED_TRACE(version == tls_version::tls_1_2 ? "TLS 1.2" : "TLS 1.3");
        ssl_context server_context(ssl_method::tls_server);
        ASSERT_TRUE(server_context.load_certificate(cert_path, key_path));
        server_context.set_max_version(version);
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
        client_context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(client_context.load_verify_locations(cert_path, path()));
        client_context.set_max_version(version);
        ssl_socket client;
        client.open();
        ASSERT_TRUE(client.connect(*endpoint, milliseconds(5000)));
        ASSERT_NO_THROW(client.init_client_ssl(client_context, "localhost", nullptr, milliseconds(3000)));
        client.close();
        server_thread.join();
    }
}
