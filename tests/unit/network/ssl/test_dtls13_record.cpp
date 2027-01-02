#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/functional/function.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>
#include <NeForce/network/ssl/ssl_stream.hpp>
#include <NeForce/network/udp_socket.hpp>
#include <helper/bytes.hpp>
#include <helper/tls_vectors.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::resource_path;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    byte_vector initial_secret(const tls_cipher_suite suite) {
        const size_t length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 48 : 32;
        return byte_vector(length, 0x11);
    }

    dtls13_record_layer make_layer(const uint64_t epoch, const tls_cipher_suite suite) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t key_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
        const byte_vector secret = initial_secret(suite);
        const byte_vector key = tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), key_length);
        const byte_vector iv = tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), 12);
        dtls13_record_layer layer;
        layer.init(epoch, suite, secret.view(), key.view(), iv.view());
        return layer;
    }

    optional<byte_vector> open_record(dtls13_record_layer& layer, const byte_vector& datagram, tls_content_type& type,
                                      size_t& consumed) {
        return layer.open(datagram.view(), consumed, type);
    }

    byte_vector dtls13_test_sn_key(const tls_cipher_suite suite) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t key_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
        return tls_hkdf_expand_label(hash, initial_secret(suite).view(), "sn", const_byte_view(), key_length);
    }

    byte_vector dtls13_test_mask(const tls_cipher_suite suite, const const_byte_view ciphertext) {
        const byte_vector sn_key = dtls13_test_sn_key(suite);
        const byte_vector block(ciphertext.data(), ciphertext.data() + 16);
        return AES128::encrypt_ecb(block.view(), sn_key.view());
    }

    void dtls13_send_to(udp_socket& socket, const ip_address& peer, const byte_vector& datagram) {
        socket.send_to(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()), peer);
    }

    bool dtls13_receive_from(udp_socket& socket, byte_vector& datagram, ip_address& peer) {
        byte_vector buffer(65535);
        try {
            const auto received =
                    socket.receive_from(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            if (received.first <= 0) {
                return false;
            }
            datagram.assign(buffer.begin(), buffer.begin() + received.first);
            peer = received.second;
            return true;
        } catch (...) {
            return false;
        }
    }

    byte_vector dtls13_plain_handshake(const uint8_t type, const uint16_t sequence, const byte_vector& body,
                                       const uint16_t epoch = 0, const uint64_t record_sequence = 0) {
        const byte_vector message = dtls_serialize_handshake(type, sequence, body.view());
        return dtls13_seal_plaintext(tls_content_type::handshake, epoch, record_sequence, message.view());
    }

    byte_vector dtls13_plain_alert(const uint8_t level, const uint8_t description) {
        const byte_t alert[2] = {level, description};
        return dtls13_seal_plaintext(tls_content_type::alert, 0, 0, const_byte_view(alert, 2));
    }

    byte_vector dtls13_server_hello_body(const uint16_t cipher, const byte_vector& extensions,
                                         const const_byte_view random = const_byte_view()) {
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

    struct dtls13_client_hello_info {
        byte_vector random;
        byte_vector cookie;
        byte_vector suites;
        byte_vector extensions;
        byte_vector body;
    };

    bool extract_dtls13_client_hello(const byte_vector& datagram, dtls13_client_hello_info& info) {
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

    struct dtls_client_result {
        bool established{false};
        string error;
    };

    template <typename Script>
    dtls_client_result run_dtls13_client_full(const function<void(ssl_context&)>& configure,
                                              const function<void(ssl_stream&)>& prepare,
                                              const function<void(ssl_stream&)>& post, const Script& server_script) {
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
        if (post) {
            post(stream);
        }
        worker.join();
        stream.close();
        return result;
    }

    template <typename Script>
    dtls_client_result run_dtls13_client_with(const function<void(ssl_context&)>& configure,
                                              const function<void(ssl_stream&)>& prepare, const Script& server_script) {
        return run_dtls13_client_full(configure, prepare, function<void(ssl_stream&)>(),
                                      [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                          server_script(server, peer, first);
                                      });
    }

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

    void dtls13_append_transcript(byte_vector& transcript, const uint8_t type, const byte_vector& body) {
        byte_writer writer(transcript);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body.size()));
        writer.write_bytes(body);
    }

    struct dtls13_fake_server {
        tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
        byte_vector psk_secret;
        byte_vector transcript;
        byte_vector client_random;
        byte_vector server_private;
        byte_vector server_public;
        byte_vector pre_master;
        byte_vector early_secret;
        byte_vector handshake_secret;
        byte_vector client_hs_secret;
        byte_vector server_hs_secret;
        byte_vector master_secret;
        byte_vector client_app_secret;
        byte_vector server_app_secret;
        byte_vector server_hello_record;
        dtls13_record_layer hs_write;
        dtls13_record_layer hs_read;
        dtls13_record_layer app_write;
        dtls13_record_layer app_read;
        uint16_t next_message_sequence{0};
        bool prepared{false};
    };

    bool dtls13_fake_server_prepare(dtls13_fake_server& server, const dtls13_client_hello_info& hello,
                                    const tls_cipher_suite suite, const byte_vector& psk, const bool select_psk) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const_byte_view share{};
        if (!find_extension(hello.extensions.view(), extension_key_share, share) || share.size() < 38) {
            return false;
        }
        x25519_public_key client_public{};
        for (size_t index = 0; index < 32; ++index) {
            client_public[index] = share[6 + index];
        }
        server.suite = suite;
        server.psk_secret = psk;
        server.client_random = hello.random;
        const x25519_private_key private_key = x25519::generate_private();
        const x25519_public_key public_key = x25519::public_from_private(private_key);
        server.server_private.assign(private_key.data(), private_key.data() + private_key.size());
        server.server_public.assign(public_key.data(), public_key.data() + public_key.size());
        const x25519_public_key shared = x25519::exchange(private_key, client_public);
        server.pre_master.assign(shared.begin(), shared.end());
        byte_vector sh_extensions;
        byte_writer extension_writer(sh_extensions);
        extension_writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC}));
        {
            byte_vector share_data;
            byte_writer share_writer(share_data);
            share_writer.write_be16(0x001D);
            share_writer.write_be16(32);
            share_writer.write_bytes(server.server_public);
            extension_writer.write_bytes(make_extension(extension_key_share, share_data));
        }
        if (select_psk) {
            extension_writer.write_bytes(make_extension(extension_pre_shared_key, byte_vector{0x00, 0x00}));
        }
        const byte_vector server_hello = dtls13_server_hello_body(static_cast<uint16_t>(suite), sh_extensions);
        server.transcript.clear();
        dtls13_append_transcript(server.transcript, handshake_client_hello, hello.body);
        dtls13_append_transcript(server.transcript, handshake_server_hello, server_hello);
        const byte_vector zeros(hash_length, 0);
        const const_byte_view psk_ikm = select_psk && !psk.empty() ? psk.view() : zeros.view();
        server.early_secret = tls_hkdf_extract(hash, zeros.view(), psk_ikm);
        const byte_vector derived =
                tls_hkdf_expand_label(hash, server.early_secret.view(), "derived", const_byte_view(), hash_length);
        server.handshake_secret = tls_hkdf_extract(hash, derived.view(), server.pre_master.view());
        server.client_hs_secret =
                tls13_derive_secret(hash, server.handshake_secret.view(), "c hs traffic", server.transcript.view());
        server.server_hs_secret =
                tls13_derive_secret(hash, server.handshake_secret.view(), "s hs traffic", server.transcript.view());
        server.hs_write = dtls13_test_layer(2, suite, server.server_hs_secret);
        server.hs_read = dtls13_test_layer(2, suite, server.client_hs_secret);
        server.next_message_sequence = 0;
        const byte_vector message =
                dtls_serialize_handshake(handshake_server_hello, server.next_message_sequence++, server_hello.view());
        server.server_hello_record = dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, message.view());
        server.prepared = true;
        return !server.server_hello_record.empty();
    }

    byte_vector dtls13_fake_server_ee_body(const byte_vector& extensions = byte_vector()) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    bool dtls13_fake_server_send_handshake(udp_socket& socket, const ip_address& peer, dtls13_fake_server& server,
                                           const uint8_t type, const byte_vector& body, const bool record = true) {
        const byte_vector message = dtls_serialize_handshake(type, server.next_message_sequence++, body.view());
        if (record) {
            dtls13_append_transcript(server.transcript, type, body);
        }
        const byte_vector datagram = server.hs_write.seal(tls_content_type::handshake, message.view());
        if (datagram.empty()) {
            return false;
        }
        dtls13_send_to(socket, peer, datagram);
        return true;
    }

    byte_vector dtls13_fake_server_finished_body(const dtls13_fake_server& server) {
        const tls_hash hash =
                server.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const byte_vector finished_key =
                tls_hkdf_expand_label(hash, server.server_hs_secret.view(), "finished", const_byte_view(), hash_length);
        const byte_vector hash_value = tls_hash_digest(hash, server.transcript.view());
        return tls_hmac(hash, finished_key.view(), hash_value.view());
    }

    bool dtls13_fake_server_send_finished(udp_socket& socket, const ip_address& peer, dtls13_fake_server& server,
                                          const_byte_view override_verify = const_byte_view()) {
        const byte_vector verify = override_verify.empty()
                                           ? dtls13_fake_server_finished_body(server)
                                           : byte_vector(override_verify.begin(), override_verify.end());
        const byte_vector message =
                dtls_serialize_handshake(handshake_finished, server.next_message_sequence++, verify.view());
        dtls13_append_transcript(server.transcript, handshake_finished, verify);
        const byte_vector datagram = server.hs_write.seal(tls_content_type::handshake, message.view());
        if (datagram.empty()) {
            return false;
        }
        dtls13_send_to(socket, peer, datagram);
        return true;
    }

    void dtls13_fake_server_derive_application(dtls13_fake_server& server) {
        const tls_hash hash =
                server.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const byte_vector zeros(hash_length, 0);
        const byte_vector derived =
                tls_hkdf_expand_label(hash, server.handshake_secret.view(), "derived", const_byte_view(), hash_length);
        server.master_secret = tls_hkdf_extract(hash, derived.view(), zeros.view());
        server.client_app_secret =
                tls13_derive_secret(hash, server.master_secret.view(), "c ap traffic", server.transcript.view());
        server.server_app_secret =
                tls13_derive_secret(hash, server.master_secret.view(), "s ap traffic", server.transcript.view());
        server.app_write = dtls13_test_layer(3, server.suite, server.server_app_secret);
        server.app_read = dtls13_test_layer(3, server.suite, server.client_app_secret);
    }

    bool dtls13_fake_server_send_ticket(udp_socket& socket, const ip_address& peer, dtls13_fake_server& server,
                                        const byte_vector& ticket = byte_vector(16, 0x77)) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(4);
        writer.write_bytes(byte_vector{1, 2, 3, 4});
        writer.write_be16(static_cast<uint16_t>(ticket.size()));
        writer.write_bytes(ticket);
        writer.write_be16(0);
        const byte_vector message =
                dtls_serialize_handshake(handshake_new_session_ticket, server.next_message_sequence++, body.view());
        const byte_vector datagram = server.app_write.seal(tls_content_type::handshake, message.view());
        if (datagram.empty()) {
            return false;
        }
        dtls13_send_to(socket, peer, datagram);
        return true;
    }

    void dtls13_fake_server_send_post_handshake(udp_socket& socket, const ip_address& peer, dtls13_fake_server& server,
                                                const uint8_t type, const byte_vector& body) {
        const byte_vector message = dtls_serialize_handshake(type, server.next_message_sequence++, body.view());
        const byte_vector datagram = server.app_write.seal(tls_content_type::handshake, message.view());
        dtls13_send_to(socket, peer, datagram);
    }

    void dtls13_fake_server_send_application(udp_socket& socket, const ip_address& peer, dtls13_fake_server& server,
                                             const byte_vector& payload) {
        const byte_vector datagram = server.app_write.seal(tls_content_type::application_data, payload.view());
        dtls13_send_to(socket, peer, datagram);
    }

    bool dtls13_fake_server_complete_psk(udp_socket& server, const ip_address& peer, const byte_vector& first,
                                         const byte_vector& psk, const bool with_early_data, dtls13_fake_server& srv) {
        dtls13_client_hello_info hello;
        if (!extract_dtls13_client_hello(first, hello)) {
            return false;
        }
        if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
            return false;
        }
        dtls13_send_to(server, peer, srv.server_hello_record);
        byte_vector extensions;
        if (with_early_data) {
            extensions = make_extension(extension_early_data, byte_vector());
        }
        dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                          dtls13_fake_server_ee_body(extensions));
        dtls13_fake_server_send_finished(server, peer, srv);
        dtls13_fake_server_derive_application(srv);
        dtls13_fake_server_send_ticket(server, peer, srv);
        return true;
    }

    byte_vector dtls13_new_session_ticket_body(const uint32_t lifetime, const uint32_t age_add,
                                               const byte_vector& nonce, const byte_vector& ticket,
                                               const byte_vector& extensions = byte_vector()) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be32(lifetime);
        writer.write_be32(age_add);
        writer.write_u8(static_cast<uint8_t>(nonce.size()));
        writer.write_bytes(nonce);
        writer.write_be16(static_cast<uint16_t>(ticket.size()));
        writer.write_bytes(ticket);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    string dtls13_read_resource_text(const char* name) {
        file input;
        if (!input.open(resource_path(name), false, file_access::read)) {
            return {};
        }
        return input.read_binary();
    }

    bool dtls13_load_server_identity(vector<x509_cert>& chain, private_key& key) {
        const string cert_text = dtls13_read_resource_text("test-server.crt");
        const string key_text = dtls13_read_resource_text("test-server.key");
        if (cert_text.empty() || key_text.empty()) {
            return false;
        }
        const optional<x509_cert> certificate = x509_cert::parse_pem(cert_text.view());
        optional<private_key> parsed_key = private_key::parse_pem(key_text.view());
        if (!certificate || !parsed_key) {
            return false;
        }
        chain.push_back(*certificate);
        key = move(*parsed_key);
        return true;
    }

    optional<signature_algorithm> dtls13_signature_for_scheme(const uint16_t scheme) {
        switch (scheme) {
            case 0x0804:
                return signature_algorithm::rsa_pss_rsae_sha256;
            case 0x0805:
                return signature_algorithm::rsa_pss_rsae_sha384;
            case 0x0403:
                return signature_algorithm::ecdsa_secp256r1_sha256;
            case 0x0503:
                return signature_algorithm::ecdsa_secp384r1_sha384;
            default:
                return none;
        }
    }

    byte_vector dtls13_fake_certificate_verify_body(const dtls13_fake_server& server, const private_key& key) {
        const uint16_t scheme = preferred_signature_code(key);
        const optional<signature_algorithm> algorithm = dtls13_signature_for_scheme(scheme);
        if (!algorithm) {
            return {};
        }
        const tls_hash hash =
                server.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const byte_vector hash_value = tls_hash_digest(hash, server.transcript.view());
        const byte_vector content = make_certificate_verify_content("server", hash_value.view());
        const byte_vector signature = key.sign(*algorithm, content.view());
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(scheme);
        writer.write_be16(static_cast<uint16_t>(signature.size()));
        writer.write_bytes(signature);
        return body;
    }

    shared_ptr<tls_session> dtls13_make_session(const tls_cipher_suite suite, const tls_version version,
                                                const seconds lifetime, const byte_t seed = 0x5A,
                                                const bool with_ticket = true,
                                                const system_clock::time_point created_at = system_clock::now()) {
        const size_t secret_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 48 : 32;
        const byte_vector secret(secret_length, seed);
        const byte_vector ticket = with_ticket ? byte_vector(16, 0x33) : byte_vector();
        const optional<tls_session> created_session = tls_session::create(
                version, suite, const_byte_view(), secret.view(), ticket.view(), created_at, lifetime);
        if (!created_session) {
            return shared_ptr<tls_session>();
        }
        return make_shared<tls_session>(*created_session);
    }

    byte_vector dtls13_session_psk(const shared_ptr<tls_session>& session) {
        return byte_vector(session->secret().begin(), session->secret().end());
    }

    struct dtls_server_result {
        bool accepted{false};
        string error;
    };

    template <typename Script>
    dtls_server_result
    run_dtls13_server_connection(ssl_context& context, const Script& client_script,
                                 const function<void(ssl_stream&)>& post = function<void(ssl_stream&)>()) {
        dtls_server_result result;
        udp_socket server_socket;
        server_socket.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return result;
        }
        server_socket.bind(*bind_address);
        const auto endpoint = server_socket.local_endpoint();
        if (!endpoint) {
            return result;
        }
        ssl_stream stream(context);
        stream.set_fd(server_socket.native_handle());
        udp_socket client_socket;
        client_socket.open(ip_family::inet4);
        const auto client_bind = ip_address::parse("127.0.0.1", ports(0));
        if (!client_bind) {
            return result;
        }
        client_socket.bind(*client_bind);
        const auto client_endpoint = client_socket.local_endpoint();
        if (!client_endpoint) {
            return result;
        }
        server_socket.connect(*client_endpoint);
        client_socket.connect(*endpoint);
        client_socket.set_receive_timeout(milliseconds(2000));
        thread worker([&]() {
            try {
                stream.accept();
                result.accepted = true;
            } catch (...) {
                result.accepted = false;
            }
        });
        client_script(client_socket);
        worker.join();
        result.error = stream.last_error();
        if (post) {
            post(stream);
        }
        stream.close();
        return result;
    }

    byte_vector dtls13_message_hash_body(const tls_hash hash, const byte_vector& transcript) {
        const byte_vector digest = tls_hash_digest(hash, transcript.view());
        byte_vector out;
        byte_writer writer(out);
        writer.write_u8(handshake_message_hash);
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_u8(static_cast<uint8_t>(digest.size()));
        writer.write_bytes(digest);
        return out;
    }

    byte_vector dtls13_client_hello_body(const byte_vector& random, const byte_vector& cookie,
                                         const byte_vector& suites, const byte_vector& extensions,
                                         const byte_vector& session_id = byte_vector()) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(random);
        writer.write_u8(static_cast<uint8_t>(session_id.size()));
        writer.write_bytes(session_id);
        writer.write_u8(static_cast<uint8_t>(cookie.size()));
        writer.write_bytes(cookie);
        writer.write_be16(static_cast<uint16_t>(suites.size()));
        writer.write_bytes(suites);
        writer.write_u8(1);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return body;
    }

    struct dtls13_fake_client {
        tls_cipher_suite suite{tls_cipher_suite::tls_aes_128_gcm_sha256};
        byte_vector psk;
        byte_vector transcript;
        byte_vector private_bytes;
        byte_vector public_bytes;
        byte_vector handshake_secret;
        byte_vector client_hs_secret;
        byte_vector server_hs_secret;
        byte_vector master_secret;
        byte_vector client_app_secret;
        byte_vector server_app_secret;
        dtls13_record_layer hs_write;
        dtls13_record_layer hs_read;
        dtls13_record_layer app_write;
        dtls13_record_layer app_read;
        uint16_t next_message_sequence{0};
        uint64_t plain_sequence{0};
        bool keys_ready{false};
    };

    void dtls13_fake_client_generate_keys(dtls13_fake_client& client) {
        const x25519_private_key private_key = x25519::generate_private();
        const x25519_public_key public_key = x25519::public_from_private(private_key);
        client.private_bytes.assign(private_key.data(), private_key.data() + private_key.size());
        client.public_bytes.assign(public_key.data(), public_key.data() + public_key.size());
    }

    byte_vector dtls13_fake_client_key_share_extension(const dtls13_fake_client& client) {
        byte_vector share;
        byte_writer share_writer(share);
        share_writer.write_be16(0x001D);
        share_writer.write_be16(32);
        share_writer.write_bytes(client.public_bytes);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(share.size()));
        data_writer.write_bytes(share);
        return make_extension(extension_key_share, data);
    }

    bool dtls13_extract_hrr_cookie_body(const byte_vector& hrr_body, byte_vector& cookie) {
        byte_reader reader(hrr_body.view());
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
        const_byte_view value{};
        if (!find_extension(*extensions, extension_cookie, value) || value.size() < 3) {
            return false;
        }
        const auto cookie_length = static_cast<uint16_t>((value[0] << 8) | value[1]);
        if (value.size() < 2 + cookie_length || cookie_length == 0) {
            return false;
        }
        cookie.assign(value.data() + 2, value.data() + 2 + cookie_length);
        return true;
    }

    byte_vector dtls13_fake_client_default_extensions(const dtls13_fake_client& client, const byte_vector& cookie,
                                                      const bool early_data = false,
                                                      const bool include_key_share = true) {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC}));
        writer.write_bytes(make_extension(extension_supported_groups, byte_vector{0x00, 0x02, 0x00, 0x1D}));
        writer.write_bytes(
                make_extension(extension_signature_algorithms, byte_vector{0x00, 0x04, 0x08, 0x04, 0x04, 0x03}));
        if (include_key_share) {
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(0x001D);
            share_writer.write_be16(32);
            share_writer.write_bytes(client.public_bytes);
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(share.size()));
            data_writer.write_bytes(share);
            writer.write_bytes(make_extension(extension_key_share, data));
        }
        if (!cookie.empty()) {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(cookie.size()));
            data_writer.write_bytes(cookie);
            writer.write_bytes(make_extension(extension_cookie, data));
        }
        if (early_data) {
            writer.write_bytes(make_extension(extension_early_data, byte_vector()));
        }
        return extensions;
    }

    byte_vector dtls13_make_psk_extension(const byte_vector& ticket, const byte_vector& binder,
                                          const uint32_t age = 0) {
        byte_vector identity;
        byte_writer identity_writer(identity);
        identity_writer.write_be16(static_cast<uint16_t>(ticket.size()));
        identity_writer.write_bytes(ticket);
        identity_writer.write_be32(age);
        byte_vector binders;
        byte_writer binders_writer(binders);
        binders_writer.write_u8(static_cast<uint8_t>(binder.size()));
        binders_writer.write_bytes(binder);
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(identity.size()));
        writer.write_bytes(identity);
        writer.write_be16(static_cast<uint16_t>(binders.size()));
        writer.write_bytes(binders);
        return make_extension(extension_pre_shared_key, data);
    }

    byte_vector dtls13_build_psk_client_hello(const dtls13_fake_client& client, const byte_vector& random,
                                              const byte_vector& cookie, const byte_vector& suites,
                                              const byte_vector& ticket, const bool corrupt_binder = false,
                                              const bool early_data = false, const uint32_t age = 0) {
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        byte_vector extensions = dtls13_fake_client_default_extensions(client, cookie, early_data);
        const byte_vector psk_extension = dtls13_make_psk_extension(ticket, byte_vector(hash_length, 0x00), age);
        extensions.insert(extensions.end(), psk_extension.begin(), psk_extension.end());
        byte_vector body = dtls13_client_hello_body(random, cookie, suites, extensions);
        const size_t offset = body.size() - hash_length - 3;
        const byte_vector finished_key =
                tls_hkdf_expand_label(hash, client.psk.view(), "finished", const_byte_view(), hash_length);
        const byte_vector partial = tls_hash_digest(hash, const_byte_view(body.data(), offset));
        const byte_vector binder = tls_hmac(hash, finished_key.view(), partial.view());
        memory_copy(body.data() + offset + 3, binder.data(), hash_length);
        if (corrupt_binder) {
            body[offset + 3] = static_cast<byte_t>(body[offset + 3] ^ 0xFFU);
        }
        return body;
    }

    void dtls13_fake_client_send_plain(dtls13_fake_client& client, udp_socket& socket, const uint8_t type,
                                       const byte_vector& body, const bool record = true) {
        const byte_vector message = dtls_serialize_handshake(type, client.next_message_sequence++, body.view());
        if (record) {
            dtls13_append_transcript(client.transcript, type, body);
        }
        const byte_vector datagram =
                dtls13_seal_plaintext(tls_content_type::handshake, 0, client.plain_sequence++, message.view());
        socket.send(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
    }

    void dtls13_fake_client_send_alert(udp_socket& socket, const uint8_t level, const uint8_t description) {
        const byte_vector datagram = dtls13_plain_alert(level, description);
        socket.send(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
    }

    bool dtls13_is_hello_retry_body(const byte_vector& body) {
        return body.size() >= 34 && memory_compare(body.data() + 2, hello_retry_random, 32) == 0;
    }

    bool dtls13_fake_client_receive_plain_handshake(udp_socket& socket, const uint8_t expected_type,
                                                    byte_vector& body) {
        byte_vector buffer(65535);
        for (int attempt = 0; attempt < 12; ++attempt) {
            ssize_t received = 0;
            try {
                received = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            } catch (...) {
                return false;
            }
            if (received <= 0) {
                return false;
            }
            const byte_vector datagram(buffer.begin(), buffer.begin() + received);
            if (datagram.empty() || datagram[0] != static_cast<byte_t>(tls_content_type::handshake)) {
                continue;
            }
            size_t consumed = 0;
            tls_content_type type{};
            uint16_t epoch = 0;
            uint64_t sequence = 0;
            byte_vector payload;
            if (!dtls13_open_plaintext(datagram.view(), consumed, type, epoch, sequence, payload)) {
                continue;
            }
            if (epoch != 0 || payload.size() < 12 || payload[0] != expected_type) {
                continue;
            }
            const uint32_t length =
                    (static_cast<uint32_t>(payload[9]) << 16) | (static_cast<uint32_t>(payload[10]) << 8) | payload[11];
            if (payload.size() < 12 + length) {
                continue;
            }
            body.assign(payload.data() + 12, payload.data() + 12 + length);
            return true;
        }
        return false;
    }

    bool dtls13_fake_client_apply_hrr(dtls13_fake_client& client, const byte_vector& hrr_body) {
        byte_reader reader(hrr_body.view());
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
        client.suite = static_cast<tls_cipher_suite>(*cipher);
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        client.transcript = dtls13_message_hash_body(hash, client.transcript);
        dtls13_append_transcript(client.transcript, handshake_server_hello, hrr_body);
        return true;
    }

    bool dtls13_fake_client_derive_keys(dtls13_fake_client& client, const byte_vector& server_hello_body) {
        byte_reader reader(server_hello_body.view());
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
        client.suite = static_cast<tls_cipher_suite>(*cipher);
        dtls13_append_transcript(client.transcript, handshake_server_hello, server_hello_body);
        const_byte_view key_share{};
        const_byte_view psk_selected{};
        if (!find_extension(*extensions, extension_key_share, key_share) || key_share.size() < 36) {
            return false;
        }
        const bool psk_used = !client.psk.empty() && find_extension(*extensions, 0x0029, psk_selected);
        x25519_public_key server_public{};
        for (size_t index = 0; index < 32; ++index) {
            server_public[index] = key_share[4 + index];
        }
        x25519_private_key private_key{};
        for (size_t index = 0; index < 32; ++index) {
            private_key[index] = client.private_bytes[index];
        }
        const x25519_public_key shared = x25519::exchange(private_key, server_public);
        const byte_vector pre_master(shared.begin(), shared.end());
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const byte_vector zeros(hash_length, 0);
        const const_byte_view psk_ikm = psk_used ? client.psk.view() : zeros.view();
        const byte_vector early_secret = tls_hkdf_extract(hash, zeros.view(), psk_ikm);
        const byte_vector derived =
                tls_hkdf_expand_label(hash, early_secret.view(), "derived", const_byte_view(), hash_length);
        client.handshake_secret = tls_hkdf_extract(hash, derived.view(), pre_master.view());
        client.client_hs_secret =
                tls13_derive_secret(hash, client.handshake_secret.view(), "c hs traffic", client.transcript.view());
        client.server_hs_secret =
                tls13_derive_secret(hash, client.handshake_secret.view(), "s hs traffic", client.transcript.view());
        client.hs_write = dtls13_test_layer(2, client.suite, client.client_hs_secret);
        client.hs_read = dtls13_test_layer(2, client.suite, client.server_hs_secret);
        client.keys_ready = true;
        return true;
    }

    bool dtls13_fake_client_receive_handshake(dtls13_fake_client& client, udp_socket& socket,
                                              const uint8_t expected_type, byte_vector& body,
                                              const bool record = true) {
        byte_vector buffer(65535);
        for (int attempt = 0; attempt < 12; ++attempt) {
            ssize_t received = 0;
            try {
                received = socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            } catch (...) {
                return false;
            }
            if (received <= 0) {
                return false;
            }
            const byte_vector datagram(buffer.begin(), buffer.begin() + received);
            if (datagram.empty() || (datagram[0] & 0xE0U) != 0x20U) {
                continue;
            }
            size_t consumed = 0;
            tls_content_type inner{};
            const optional<byte_vector> opened =
                    client.hs_read.open(const_byte_view(datagram.data(), datagram.size()), consumed, inner);
            if (!opened || inner != tls_content_type::handshake || opened->size() < 12) {
                continue;
            }
            if ((*opened)[0] != expected_type) {
                continue;
            }
            const uint32_t length = (static_cast<uint32_t>((*opened)[9]) << 16) |
                                    (static_cast<uint32_t>((*opened)[10]) << 8) | (*opened)[11];
            if (opened->size() < 12 + length) {
                continue;
            }
            body.assign(opened->data() + 12, opened->data() + 12 + length);
            if (record) {
                dtls13_append_transcript(client.transcript, expected_type, body);
            }
            return true;
        }
        return false;
    }

    void dtls13_fake_client_send_encrypted(dtls13_fake_client& client, udp_socket& socket, const uint8_t type,
                                           const byte_vector& body, const bool record = true) {
        const byte_vector message = dtls_serialize_handshake(type, client.next_message_sequence++, body.view());
        if (record) {
            dtls13_append_transcript(client.transcript, type, body);
        }
        const byte_vector datagram = client.hs_write.seal(tls_content_type::handshake, message.view());
        socket.send(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
    }

    byte_vector dtls13_fake_client_finished_body(const dtls13_fake_client& client) {
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const byte_vector finished_key =
                tls_hkdf_expand_label(hash, client.client_hs_secret.view(), "finished", const_byte_view(), hash_length);
        const byte_vector hash_value = tls_hash_digest(hash, client.transcript.view());
        return tls_hmac(hash, finished_key.view(), hash_value.view());
    }

    void dtls13_fake_client_send_finished(dtls13_fake_client& client, udp_socket& socket,
                                          const_byte_view override_verify = const_byte_view()) {
        const byte_vector verify = override_verify.empty()
                                           ? dtls13_fake_client_finished_body(client)
                                           : byte_vector(override_verify.begin(), override_verify.end());
        const byte_vector message =
                dtls_serialize_handshake(handshake_finished, client.next_message_sequence++, verify.view());
        dtls13_append_transcript(client.transcript, handshake_finished, verify);
        const byte_vector datagram = client.hs_write.seal(tls_content_type::handshake, message.view());
        socket.send(memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
    }

    byte_vector dtls13_fake_client_certificate_verify_body(const dtls13_fake_client& client, const private_key& key) {
        const uint16_t scheme = preferred_signature_code(key);
        const optional<signature_algorithm> algorithm = dtls13_signature_for_scheme(scheme);
        if (!algorithm) {
            return {};
        }
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const byte_vector hash_value = tls_hash_digest(hash, client.transcript.view());
        const byte_vector content = make_certificate_verify_content("client", hash_value.view());
        const byte_vector signature = key.sign(*algorithm, content.view());
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(scheme);
        writer.write_be16(static_cast<uint16_t>(signature.size()));
        writer.write_bytes(signature);
        return body;
    }

    void dtls13_fake_client_derive_application(dtls13_fake_client& client) {
        const tls_hash hash =
                client.suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t hash_length = tls_hash_size(hash);
        const byte_vector zeros(hash_length, 0);
        const byte_vector derived =
                tls_hkdf_expand_label(hash, client.handshake_secret.view(), "derived", const_byte_view(), hash_length);
        client.master_secret = tls_hkdf_extract(hash, derived.view(), zeros.view());
        client.client_app_secret =
                tls13_derive_secret(hash, client.master_secret.view(), "c ap traffic", client.transcript.view());
        client.server_app_secret =
                tls13_derive_secret(hash, client.master_secret.view(), "s ap traffic", client.transcript.view());
        client.app_write = dtls13_test_layer(3, client.suite, client.client_app_secret);
        client.app_read = dtls13_test_layer(3, client.suite, client.server_app_secret);
    }

    bool dtls13_fake_client_begin_with_hrr(dtls13_fake_client& client, udp_socket& socket, const byte_vector& random,
                                           const byte_vector& suites) {
        if (client.public_bytes.empty()) {
            dtls13_fake_client_generate_keys(client);
        }
        const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
        const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
        dtls13_fake_client_send_plain(client, socket, handshake_client_hello, first_body);
        byte_vector hrr_body;
        if (!dtls13_fake_client_receive_plain_handshake(socket, handshake_server_hello, hrr_body)) {
            return false;
        }
        if (!dtls13_is_hello_retry_body(hrr_body)) {
            return false;
        }
        byte_vector cookie;
        if (!dtls13_extract_hrr_cookie_body(hrr_body, cookie)) {
            return false;
        }
        if (!dtls13_fake_client_apply_hrr(client, hrr_body)) {
            return false;
        }
        const byte_vector second_extensions = dtls13_fake_client_default_extensions(client, cookie);
        const byte_vector second_body = dtls13_client_hello_body(random, cookie, suites, second_extensions);
        dtls13_fake_client_send_plain(client, socket, handshake_client_hello, second_body);
        byte_vector server_hello_body;
        if (!dtls13_fake_client_receive_plain_handshake(socket, handshake_server_hello, server_hello_body)) {
            return false;
        }
        if (dtls13_is_hello_retry_body(server_hello_body)) {
            return false;
        }
        return dtls13_fake_client_derive_keys(client, server_hello_body);
    }

    bool dtls13_fake_client_receive_server_flight(dtls13_fake_client& client, udp_socket& socket,
                                                  const bool expect_certificate_request) {
        byte_vector body;
        if (!dtls13_fake_client_receive_handshake(client, socket, handshake_encrypted_extensions, body)) {
            return false;
        }
        if (expect_certificate_request) {
            if (!dtls13_fake_client_receive_handshake(client, socket, handshake_certificate_request, body)) {
                return false;
            }
        }
        if (!dtls13_fake_client_receive_handshake(client, socket, handshake_certificate, body)) {
            return false;
        }
        if (!dtls13_fake_client_receive_handshake(client, socket, handshake_certificate_verify, body)) {
            return false;
        }
        if (!dtls13_fake_client_receive_handshake(client, socket, handshake_finished, body)) {
            return false;
        }
        dtls13_fake_client_derive_application(client);
        return true;
    }

    struct dtls13_two_sided_outcome {
        bool client_ok{false};
        bool server_ok{false};
        bool early_sent{false};
        bool client_early_accepted{false};
        bool server_early_accepted{false};
        bool client_session_reused{false};
        bool server_session_reused{false};
        shared_ptr<tls_session> session;
        string client_error;
        string server_error;
    };

    dtls13_two_sided_outcome dtls13_run_two_sided(ssl_context& server_context,
                                                  const shared_ptr<tls_session>& client_session, const bool early_data,
                                                  const string& client_ciphers = string(),
                                                  const function<void(ssl_stream&, ssl_stream&)>& after = {},
                                                  const size_t early_payload_size = 0,
                                                  const function<void(ssl_context&)>& configure_client = {},
                                                  const function<void(ssl_stream&)>& prepare_client = {}) {
        dtls13_two_sided_outcome outcome;
        udp_socket server_socket;
        udp_socket client_socket;
        server_socket.open(ip_family::inet4);
        client_socket.open(ip_family::inet4);
        const auto bind_address = ip_address::parse("127.0.0.1", ports(0));
        if (!bind_address) {
            return outcome;
        }
        server_socket.bind(*bind_address);
        client_socket.bind(*bind_address);
        const auto server_endpoint = server_socket.local_endpoint();
        const auto client_endpoint = client_socket.local_endpoint();
        if (!server_endpoint || !client_endpoint) {
            return outcome;
        }
        server_socket.connect(*client_endpoint);
        client_socket.connect(*server_endpoint);
        ssl_stream server_stream(server_context);
        server_stream.set_fd(server_socket.native_handle());
        bool server_ok = false;
        string server_error;
        thread worker([&]() {
            try {
                server_stream.accept();
                server_ok = true;
            } catch (...) {
                server_error = server_stream.last_error();
            }
        });
        ssl_context client_context(ssl_method::dtls_client);
        client_context.set_max_version(tls_version::tls_1_3);
        client_context.set_verify_mode(ssl_verify::none);
        if (!client_ciphers.empty()) {
            client_context.set_ciphersuites(client_ciphers);
        }
        if (configure_client) {
            configure_client(client_context);
        }
        if (early_data) {
            client_context.enable_early_data();
        }
        ssl_stream client_stream(client_context);
        client_stream.set_fd(client_socket.native_handle());
        if (client_session != nullptr) {
            client_stream.set_session(client_session);
        }
        if (prepare_client) {
            prepare_client(client_stream);
        }
        if (early_data) {
            if (early_payload_size == 0) {
                outcome.early_sent = client_stream.write_early_data("early", 5);
            } else {
                const byte_vector payload(early_payload_size, 0x65);
                outcome.early_sent = client_stream.write_early_data(payload.data(), payload.size());
            }
        }
        outcome.client_ok = client_stream.connect();
        outcome.client_error = client_stream.last_error();
        worker.join();
        outcome.server_ok = server_ok;
        outcome.server_error = server_error;
        if (server_ok) {
            outcome.client_early_accepted = client_stream.early_data_accepted();
            outcome.server_early_accepted = server_stream.early_data_accepted();
            outcome.client_session_reused = client_stream.session_reused();
            outcome.server_session_reused = server_stream.session_reused();
        }
        outcome.session = client_stream.session();
        if (after) {
            after(client_stream, server_stream);
        }
        client_stream.close();
        server_stream.close();
        return outcome;
    }
} // namespace


TEST(Dtls13RecordTest, PlaintextRoundTrip) {
    const byte_vector payload = text_bytes("dtls13 plaintext handshake");
    const byte_vector record = dtls13_seal_plaintext(tls_content_type::handshake, 0, 7, payload.view());
    ASSERT_EQ(record.size(), 13 + payload.size());
    size_t consumed = 0;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector opened;
    ASSERT_TRUE(dtls13_open_plaintext(record.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, record.size());
    EXPECT_EQ(type, tls_content_type::handshake);
    EXPECT_EQ(epoch, 0);
    EXPECT_EQ(sequence, 7u);
    EXPECT_EQ(opened, payload);
}

TEST(Dtls13RecordTest, EncryptedRoundTripAllSuites) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector payload = text_bytes("dtls13 application data");
        const byte_vector record = sender.seal(tls_content_type::application_data, payload.view());
        ASSERT_FALSE(record.empty());
        EXPECT_GE(record.size(), dtls13_header_min_size + 16);
        size_t consumed = 0;
        tls_content_type type{};
        const optional<byte_vector> opened = open_record(receiver, record, type, consumed);
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(consumed, record.size());
        EXPECT_EQ(type, tls_content_type::application_data);
        EXPECT_EQ(*opened, payload);
    }
}

TEST(Dtls13RecordTest, SequenceNumberIsMaskedOnWire) {
    dtls13_record_layer sender = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::handshake, text_bytes("x").view());
    ASSERT_FALSE(record.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    dtls13_record_layer receiver = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, TamperedRecordIsRejected) {
    dtls13_record_layer sender = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    byte_vector record = sender.seal(tls_content_type::handshake, text_bytes("finished").view());
    ASSERT_FALSE(record.empty());
    record[record.size() - 1] = static_cast<byte_t>(record[record.size() - 1] ^ 0x01U);
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, ReplayedRecordIsRejected) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("once").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, OutOfOrderWithinEpochIsAccepted) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("first").view());
    const byte_vector second = sender.seal(tls_content_type::application_data, text_bytes("second").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, second, type, consumed).has_value());
    EXPECT_TRUE(open_record(receiver, first, type, consumed).has_value());
}

TEST(Dtls13RecordTest, AckRoundTrip) {
    vector<dtls13_record_number> numbers;
    numbers.push_back(dtls13_record_number{2, 5});
    numbers.push_back(dtls13_record_number{3, 0x0102030405ULL});
    const byte_vector body = dtls13_record_layer::serialize_ack(numbers);
    const optional<vector<dtls13_record_number>> parsed = dtls13_record_layer::parse_ack(body.view());
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->size(), 2u);
    EXPECT_EQ((*parsed)[0].epoch, 2u);
    EXPECT_EQ((*parsed)[0].sequence, 5u);
    EXPECT_EQ((*parsed)[1].epoch, 3u);
    EXPECT_EQ((*parsed)[1].sequence, 0x0102030405ULL);
}

TEST(Dtls13RecordTest, MalformedAckIsRejected) {
    byte_vector body;
    body.push_back(0x00);
    body.push_back(0x10);
    EXPECT_FALSE(dtls13_record_layer::parse_ack(body.view()).has_value());
}

TEST(Dtls13RecordTest, PlaintextOpenRejectsShortAndTruncatedDatagrams) {
    size_t consumed = 123;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector payload;
    const byte_vector short_datagram(12, 0x17);
    EXPECT_FALSE(dtls13_open_plaintext(short_datagram.view(), consumed, type, epoch, sequence, payload).has_value());
    byte_vector record = dtls13_seal_plaintext(tls_content_type::handshake, 0, 1, text_bytes("body").view());
    ASSERT_GT(record.size(), 13u);
    record.resize(record.size() - 1);
    EXPECT_FALSE(dtls13_open_plaintext(record.view(), consumed, type, epoch, sequence, payload).has_value());
    const byte_vector empty_payload = dtls13_seal_plaintext(tls_content_type::alert, 1, 2, const_byte_view());
    const optional<size_t> opened =
            dtls13_open_plaintext(empty_payload.view(), consumed, type, epoch, sequence, payload);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, empty_payload.size());
    EXPECT_EQ(type, tls_content_type::alert);
    EXPECT_EQ(epoch, 1);
    EXPECT_EQ(sequence, 2u);
    EXPECT_TRUE(payload.empty());
}

TEST(Dtls13RecordTest, LayerRejectsUninitializedAndUnsupportedSuites) {
    dtls13_record_layer layer;
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_FALSE(layer.open(text_bytes("x").view(), consumed, type).has_value());

    const byte_vector secret(32, 0x11);
    const byte_vector key = byte_vector(16, 0x22);
    const byte_vector iv = byte_vector(12, 0x33);
    dtls13_record_layer unsupported;
    unsupported.init(2, tls_cipher_suite::tls_chacha20_poly1305_sha256, secret.view(), key.view(), iv.view());
    EXPECT_TRUE(unsupported.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    EXPECT_FALSE(unsupported.open(text_bytes("x").view(), consumed, type).has_value());

    dtls13_record_layer invalid_iv;
    invalid_iv.init(2, tls_cipher_suite::tls_aes_128_gcm_sha256, secret.view(), key.view(),
                    byte_vector(11, 0x33).view());
    EXPECT_TRUE(invalid_iv.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    EXPECT_FALSE(invalid_iv.open(byte_vector(32, 0x44).view(), consumed, type).has_value());

    dtls13_record_layer big;
    big.init(2, tls_cipher_suite::tls_aes_128_gcm_sha256, secret.view(), key.view(), iv.view());
    const byte_vector oversized(dtls13_max_plaintext + 1, 0x55);
    EXPECT_TRUE(big.seal(tls_content_type::application_data, oversized.view()).empty());
}

TEST(Dtls13RecordTest, InvalidKeyMaterialIsRejectedBySealAndOpen) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    const tls_hash hash = tls_hash::sha256;
    const byte_vector secret = initial_secret(suite);
    const byte_vector iv = tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), 12);
    const byte_vector invalid_key(17, 0x22);
    dtls13_record_layer sealing;
    sealing.init(3, suite, secret.view(), invalid_key.view(), iv.view());
    EXPECT_THROW(static_cast<void>(sealing.seal(tls_content_type::application_data, text_bytes("invalid key").view())),
                 value_exception);

    dtls13_record_layer sender = make_layer(3, suite);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("valid key").view());
    ASSERT_FALSE(record.empty());
    dtls13_record_layer opening;
    opening.init(3, suite, secret.view(), invalid_key.view(), iv.view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_THROW(static_cast<void>(open_record(opening, record, type, consumed)), value_exception);
}

TEST(Dtls13RecordTest, ResetRestoresSequenceAndReplayState) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    ASSERT_FALSE(record.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    EXPECT_EQ(sender.epoch(), 3u);
    sender.reset();
    receiver.reset();
    EXPECT_EQ(sender.next_sequence(), 0u);
    const byte_vector again = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, again, type, consumed).has_value());
    receiver.reset();
    EXPECT_TRUE(open_record(receiver, again, type, consumed).has_value());
}

TEST(Dtls13RecordTest, ParsesHeaderVariantsAndRejectsInvalidFlags) {
    const byte_vector payload = text_bytes("hdr");
    const byte_vector with_length = dtls13_seal_plaintext(tls_content_type::handshake, 0, 5, payload.view());
    size_t consumed = 0;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector opened;
    ASSERT_TRUE(dtls13_open_plaintext(with_length.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, with_length.size());
    EXPECT_EQ(type, tls_content_type::handshake);
    EXPECT_EQ(epoch, 0);
    EXPECT_EQ(sequence, 5u);
    EXPECT_EQ(opened, payload);

    const byte_vector empty_payload = dtls13_seal_plaintext(tls_content_type::alert, 2, 9, const_byte_view());
    ASSERT_EQ(empty_payload.size(), 13u);
    ASSERT_TRUE(dtls13_open_plaintext(empty_payload.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, 13u);
    EXPECT_EQ(type, tls_content_type::alert);
    EXPECT_EQ(epoch, 2);
    EXPECT_EQ(sequence, 9u);
    EXPECT_TRUE(opened.empty());

    const byte_vector high_fields =
            dtls13_seal_plaintext(tls_content_type::application_data, 0x1234, 0x010203040506ULL, payload.view());
    ASSERT_TRUE(dtls13_open_plaintext(high_fields.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, high_fields.size());
    EXPECT_EQ(type, tls_content_type::application_data);
    EXPECT_EQ(epoch, 0x1234);
    EXPECT_EQ(sequence, 0x010203040506ULL);
    EXPECT_EQ(opened, payload);

    byte_vector truncated_header = with_length;
    truncated_header.resize(12);
    EXPECT_FALSE(dtls13_open_plaintext(truncated_header.view(), consumed, type, epoch, sequence, opened).has_value());
    byte_vector length_overrun = with_length;
    length_overrun[11] = 0x00;
    length_overrun[12] = 0x04;
    EXPECT_FALSE(dtls13_open_plaintext(length_overrun.view(), consumed, type, epoch, sequence, opened).has_value());
    byte_vector truncated_payload = with_length;
    truncated_payload.resize(truncated_payload.size() - 1);
    EXPECT_FALSE(dtls13_open_plaintext(truncated_payload.view(), consumed, type, epoch, sequence, opened).has_value());

    dtls13_record_layer layer = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    byte_vector no_length{0x2B, 0x00, 0x00};
    no_length.insert(no_length.end(), 16, 0x00);
    EXPECT_FALSE(layer.open(no_length.view(), consumed, type).has_value());
    byte_vector bad_flags(19, 0x00);
    EXPECT_FALSE(layer.open(bad_flags.view(), consumed, type).has_value());
    byte_vector reserved_flag(19, 0x00);
    reserved_flag[0] = 0x30;
    EXPECT_FALSE(layer.open(reserved_flag.view(), consumed, type).has_value());
    const byte_vector truncated_encrypted(2, 0x20);
    EXPECT_FALSE(layer.open(truncated_encrypted.view(), consumed, type).has_value());
}

TEST(Dtls13RecordTest, EncryptedOpenRejectsTruncatedEmptyAndReplayedRecords) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("payload").view());
    ASSERT_FALSE(record.empty());
    size_t consumed = 0;
    tls_content_type type{};
    byte_vector truncated(record.begin(), record.begin() + 10);
    EXPECT_FALSE(open_record(receiver, truncated, type, consumed).has_value());
    byte_vector short_header = record;
    short_header[0] = static_cast<byte_t>(0xA0);
    EXPECT_FALSE(open_record(receiver, short_header, type, consumed).has_value());
    byte_vector wrong_epoch = record;
    wrong_epoch[0] = static_cast<byte_t>(0xA0 | 2);
    EXPECT_FALSE(open_record(receiver, wrong_epoch, type, consumed).has_value());
    uint64_t record_number = 0;
    const optional<byte_vector> opened = receiver.open(record.view(), consumed, type, &record_number);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(record_number, 0u);
    EXPECT_EQ(*opened, text_bytes("payload"));
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, AckParsingRejectsTruncatedAndOddLengths) {
    byte_vector empty;
    EXPECT_FALSE(dtls13_record_layer::parse_ack(empty.view()).has_value());
    byte_vector odd{0x00, 0x0F};
    EXPECT_FALSE(dtls13_record_layer::parse_ack(odd.view()).has_value());
    byte_vector overrun{0x00, 0x10, 0x00};
    EXPECT_FALSE(dtls13_record_layer::parse_ack(overrun.view()).has_value());
    byte_vector zero{0x00, 0x00};
    const optional<vector<dtls13_record_number>> none = dtls13_record_layer::parse_ack(zero.view());
    ASSERT_TRUE(none.has_value());
    EXPECT_TRUE(none->empty());
    vector<dtls13_record_number> many;
    many.push_back(dtls13_record_number{1, 2});
    const byte_vector body = dtls13_record_layer::serialize_ack(many);
    byte_vector truncated_body(body.begin(), body.end() - 1);
    byte_vector declared{0x00, 0x10};
    declared.insert(declared.end(), truncated_body.begin() + 2, truncated_body.end());
    EXPECT_FALSE(dtls13_record_layer::parse_ack(declared.view()).has_value());
}

TEST(Dtls13RecordTest, RekeyPreservesSequenceAndSwitchesKeys) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector old_secret = initial_secret(suite);
        const byte_vector new_secret = dtls13_update_traffic_secret(suite, old_secret.view());
        ASSERT_FALSE(new_secret.empty());
        const byte_vector before = sender.seal(tls_content_type::application_data, text_bytes("before").view());
        const byte_vector stale = sender.seal(tls_content_type::application_data, text_bytes("stale").view());
        size_t consumed = 0;
        tls_content_type type{};
        ASSERT_TRUE(open_record(receiver, before, type, consumed).has_value());
        const uint64_t sequence = sender.next_sequence();
        ASSERT_TRUE(sender.rekey(new_secret.view()));
        ASSERT_TRUE(receiver.rekey(new_secret.view()));
        EXPECT_EQ(sender.next_sequence(), sequence);
        EXPECT_EQ(sender.epoch(), 3u);
        EXPECT_EQ(receiver.epoch(), 3u);
        const byte_vector after = sender.seal(tls_content_type::application_data, text_bytes("after").view());
        ASSERT_FALSE(after.empty());
        EXPECT_EQ(sender.next_sequence(), sequence + 1);
        EXPECT_TRUE(open_record(receiver, after, type, consumed).has_value());
        EXPECT_FALSE(open_record(receiver, after, type, consumed).has_value());
        EXPECT_FALSE(open_record(receiver, stale, type, consumed).has_value());
    }
}

TEST(Dtls13RecordTest, RekeyPreservesReplayWindow) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("once").view());
    size_t consumed = 0;
    tls_content_type type{};
    ASSERT_TRUE(open_record(receiver, record, type, consumed).has_value());
    const byte_vector old_secret = initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector new_secret =
            dtls13_update_traffic_secret(tls_cipher_suite::tls_aes_128_gcm_sha256, old_secret.view());
    ASSERT_FALSE(new_secret.empty());
    ASSERT_TRUE(receiver.rekey(new_secret.view()));
    ASSERT_TRUE(receiver.rekey(old_secret.view()));
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, RekeyRejectsInvalidSecrets) {
    dtls13_record_layer layer = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    EXPECT_FALSE(layer.rekey(const_byte_view()));
    const byte_vector short_secret(16, 0x22);
    EXPECT_FALSE(layer.rekey(short_secret.view()));
    dtls13_record_layer uninitialized;
    EXPECT_FALSE(uninitialized.rekey(initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view()));
    dtls13_record_layer unsupported;
    const byte_vector secret(32, 0x11);
    const byte_vector key(16, 0x22);
    const byte_vector iv(12, 0x33);
    unsupported.init(2, tls_cipher_suite::tls_chacha20_poly1305_sha256, secret.view(), key.view(), iv.view());
    EXPECT_FALSE(unsupported.rekey(secret.view()));
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    ASSERT_FALSE(receiver.rekey(short_secret.view()));
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("still old").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, TrafficUpdateAndKeyUpdateParsing) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        const byte_vector current = initial_secret(suite);
        const byte_vector next = dtls13_update_traffic_secret(suite, current.view());
        ASSERT_EQ(next.size(), current.size());
        EXPECT_NE(next, current);
    }
    EXPECT_TRUE(dtls13_update_traffic_secret(tls_cipher_suite::tls_chacha20_poly1305_sha256,
                                             initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view())
                        .empty());
    EXPECT_TRUE(dtls13_update_traffic_secret(tls_cipher_suite::tls_aes_256_gcm_sha384,
                                             initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view())
                        .empty());
    uint8_t request_update = 0xFF;
    EXPECT_FALSE(dtls13_parse_key_update(const_byte_view(), request_update));
    const byte_vector empty;
    EXPECT_FALSE(dtls13_parse_key_update(empty.view(), request_update));
    const byte_vector two{0, 1};
    EXPECT_FALSE(dtls13_parse_key_update(two.view(), request_update));
    const byte_vector invalid{2};
    EXPECT_FALSE(dtls13_parse_key_update(invalid.view(), request_update));
    const byte_vector update_not_requested{0};
    ASSERT_TRUE(dtls13_parse_key_update(update_not_requested.view(), request_update));
    EXPECT_EQ(request_update, 0u);
    const byte_vector update_requested{1};
    ASSERT_TRUE(dtls13_parse_key_update(update_requested.view(), request_update));
    EXPECT_EQ(request_update, 1u);
}

TEST(Dtls13RecordTest, KeyUpdateRecordAdvancesReceiverKeys) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector body{1};
        const byte_vector message = dtls_serialize_handshake(handshake_key_update, 0, body.view());
        const byte_vector record = sender.seal(tls_content_type::handshake, message.view());
        size_t consumed = 0;
        tls_content_type type{};
        const optional<byte_vector> opened = open_record(receiver, record, type, consumed);
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(type, tls_content_type::handshake);
        ASSERT_GE(opened->size(), 13u);
        EXPECT_EQ((*opened)[0], handshake_key_update);
        uint8_t request_update = 0;
        ASSERT_TRUE(dtls13_parse_key_update(const_byte_view(opened->data() + 12, 1), request_update));
        EXPECT_EQ(request_update, 1u);
        const byte_vector old_secret = initial_secret(suite);
        const byte_vector new_secret = dtls13_update_traffic_secret(suite, old_secret.view());
        ASSERT_FALSE(new_secret.empty());
        ASSERT_TRUE(sender.rekey(new_secret.view()));
        ASSERT_TRUE(receiver.rekey(new_secret.view()));
        const byte_vector next = sender.seal(tls_content_type::application_data, text_bytes("post").view());
        const optional<byte_vector> next_opened = open_record(receiver, next, type, consumed);
        ASSERT_TRUE(next_opened.has_value());
        EXPECT_EQ(*next_opened, text_bytes("post"));
    }
}

TEST(Dtls13RecordTest, RejectsTruncatedAndTinyEncryptedHeaders) {
    dtls13_record_layer layer = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    size_t consumed = 0;
    tls_content_type type{};
    byte_vector tiny{0x27, 0x00, 0x00, 0x05};
    tiny.insert(tiny.end(), 5, 0xAA);
    EXPECT_FALSE(layer.open(tiny.view(), consumed, type).has_value());
    const byte_vector short8{0x27, 0x00, 0x00};
    EXPECT_FALSE(layer.open(short8.view(), consumed, type).has_value());
    const byte_vector short16{0x2F, 0x00, 0x00, 0x00};
    EXPECT_FALSE(layer.open(short16.view(), consumed, type).has_value());
    const byte_vector short16_min{0x2F, 0x00, 0x00};
    EXPECT_FALSE(layer.open(short16_min.view(), consumed, type).has_value());
}

TEST(Dtls13RecordTest, OpensCraftedEightBitSequenceRecordAndRejectsBadIv) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer layer = make_layer(3, suite);
    size_t consumed = 0;
    tls_content_type type{};
    byte_vector eight_bit{0x27, 0x00, 0x00, 0x10};
    eight_bit.insert(eight_bit.end(), 16, 0x5A);
    EXPECT_FALSE(layer.open(eight_bit.view(), consumed, type).has_value());
    const byte_vector secret = initial_secret(suite);
    const byte_vector key(16, 0x22);
    dtls13_record_layer bad_iv;
    bad_iv.init(3, suite, secret.view(), key.view(), byte_vector(11, 0x33).view());
    byte_vector packed{0x2F, 0x00, 0x00, 0x00, 0x10};
    packed.insert(packed.end(), 16, 0x5A);
    EXPECT_FALSE(bad_iv.open(packed.view(), consumed, type).has_value());
}

TEST(Dtls13RecordTest, UnwrapsSequenceNumbersAcrossMaskBoundary) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer sender = make_layer(3, suite);
    dtls13_record_layer receiver = make_layer(3, suite);
    size_t consumed = 0;
    tls_content_type type{};
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("a").view());
    ASSERT_TRUE(open_record(receiver, first, type, consumed).has_value());
    const byte_vector ciphertext(16, 0x55);
    const byte_vector mask = dtls13_test_mask(suite, ciphertext.view());
    const uint16_t wire = static_cast<uint16_t>(0x9000U ^ static_cast<uint16_t>((mask[0] << 8) | mask[1]));
    byte_vector crafted;
    byte_writer crafted_writer(crafted);
    crafted_writer.write_u8(0x2F);
    crafted_writer.write_be16(wire);
    crafted_writer.write_be16(16);
    crafted_writer.write_bytes(ciphertext);
    EXPECT_FALSE(receiver.open(crafted.view(), consumed, type).has_value());

    dtls13_record_layer long_sender = make_layer(3, suite);
    dtls13_record_layer long_receiver = make_layer(3, suite);
    for (size_t index = 0; index < 131; ++index) {
        const byte_vector record = long_sender.seal(tls_content_type::application_data, text_bytes("x").view());
        ASSERT_TRUE(open_record(long_receiver, record, type, consumed).has_value());
    }
    EXPECT_EQ(long_sender.next_sequence(), 131u);
    const byte_vector short_ciphertext(16, 0x66);
    const byte_vector short_mask = dtls13_test_mask(suite, short_ciphertext.view());
    byte_vector crafted_short;
    byte_writer crafted_short_writer(crafted_short);
    crafted_short_writer.write_u8(0x27);
    crafted_short_writer.write_u8(short_mask[0]);
    crafted_short_writer.write_be16(16);
    crafted_short_writer.write_bytes(short_ciphertext);
    EXPECT_FALSE(long_receiver.open(crafted_short.view(), consumed, type).has_value());
}

TEST(Dtls13RecordTest, RejectsSequenceExactlyHalfRangeBehindExpected) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer sender = make_layer(3, suite);
    dtls13_record_layer receiver = make_layer(3, suite);
    size_t consumed = 0;
    tls_content_type type{};
    for (size_t index = 0; index < 32768; ++index) {
        const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("x").view());
        ASSERT_TRUE(open_record(receiver, record, type, consumed).has_value());
    }
    for (size_t index = 32768; index < 65536; ++index) {
        (void) sender.seal(tls_content_type::application_data, text_bytes("skip").view());
    }
    const byte_vector edge = sender.seal(tls_content_type::application_data, text_bytes("edge").view());
    EXPECT_FALSE(open_record(receiver, edge, type, consumed).has_value());
}

TEST(Dtls13RecordTest, AcceptsSequenceExactlyHalfRangeAheadOfExpected) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer sender = make_layer(3, suite);
    dtls13_record_layer receiver = make_layer(3, suite);
    for (size_t index = 0; index < 32768; ++index) {
        (void) sender.seal(tls_content_type::application_data, text_bytes("skip").view());
    }
    size_t consumed = 0;
    tls_content_type type{};
    const byte_vector edge = sender.seal(tls_content_type::application_data, text_bytes("edge").view());
    const optional<byte_vector> opened = open_record(receiver, edge, type, consumed);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, text_bytes("edge"));
}

TEST(Dtls13RecordTest, HandlesEmptyRecordsZeroContentTypeAndPadding) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer sender = make_layer(3, suite);
    dtls13_record_layer receiver = make_layer(3, suite);
    size_t consumed = 0;
    tls_content_type type{};
    const byte_vector empty_record = sender.seal(tls_content_type::alert, const_byte_view());
    ASSERT_FALSE(empty_record.empty());
    const optional<byte_vector> opened = open_record(receiver, empty_record, type, consumed);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(type, tls_content_type::alert);
    EXPECT_TRUE(opened->empty());

    dtls13_record_layer zero_sender = make_layer(3, suite);
    dtls13_record_layer zero_receiver = make_layer(3, suite);
    const byte_vector all_zero = zero_sender.seal(static_cast<tls_content_type>(0), byte_vector{0, 0}.view());
    ASSERT_FALSE(all_zero.empty());
    EXPECT_FALSE(open_record(zero_receiver, all_zero, type, consumed).has_value());
    const byte_vector trailing = zero_sender.seal(static_cast<tls_content_type>(0), byte_vector{0, 0, 7}.view());
    const optional<byte_vector> trailing_opened = open_record(zero_receiver, trailing, type, consumed);
    ASSERT_TRUE(trailing_opened.has_value());
    EXPECT_EQ(type, static_cast<tls_content_type>(7));
    EXPECT_EQ(*trailing_opened, (byte_vector{0, 0}));
}

TEST(Dtls13RecordTest, AckRoundTripManyEntries) {
    vector<dtls13_record_number> numbers;
    for (uint64_t index = 0; index < 64; ++index) {
        numbers.push_back(dtls13_record_number{static_cast<uint64_t>(index % 4), index * 3 + 1});
    }
    const byte_vector body = dtls13_record_layer::serialize_ack(numbers);
    ASSERT_EQ(body.size(), 2 + 64 * 16);
    const optional<vector<dtls13_record_number>> parsed = dtls13_record_layer::parse_ack(body.view());
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->size(), 64u);
    for (size_t index = 0; index < 64; ++index) {
        EXPECT_EQ((*parsed)[index].epoch, static_cast<uint64_t>(index % 4));
        EXPECT_EQ((*parsed)[index].sequence, index * 3 + 1);
    }
}

TEST(Dtls13ClientResidualTest, RejectsMalformedEncryptedExtensions) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    const function<void(ssl_stream&)> set_session = [&](ssl_stream& stream) { stream.set_session(session); };
    const auto run_variant = [&](const function<void(ssl_stream&)>& prepare,
                                 const function<void(udp_socket&, const ip_address&, dtls13_fake_server&)>& sender) {
        return run_dtls13_client_with(
                function<void(ssl_context&)>(), prepare,
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    sender(server, peer, srv);
                });
    };
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions, byte_vector());
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed EncryptedExtensions"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector body{0x00, 0x05, 0xAA, 0xBB};
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions, body);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed EncryptedExtensions"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    byte_vector extensions = make_extension(extension_alpn, byte_vector{0x00, 0x02, 0x05, 0x68});
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body(extensions));
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_key_update, byte_vector{0x00});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected DTLS 1.3 handshake message"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    byte_vector extensions = make_extension(extension_alpn, byte_vector{0x00, 0x03, 0x02, 0x68, 0x32});
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body(extensions));
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_key_update, byte_vector{0x00});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected DTLS 1.3 handshake message"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector extensions = make_extension(extension_early_data, byte_vector());
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body(extensions));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unsolicited early_data extension"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_variant(set_session, [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector extensions = make_extension(extension_alpn, byte_vector{0x00, 0x01});
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body(extensions));
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_key_update, byte_vector{0x00});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected DTLS 1.3 handshake message"), string::npos) << result.error.data();
    }
}

TEST(Dtls13ClientResidualTest, RejectsMalformedCertificateAndCertificateVerify) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    vector<x509_cert> chain;
    private_key key;
    ASSERT_TRUE(dtls13_load_server_identity(chain, key));
    const byte_vector valid_certificate = make_certificate13(const_byte_view(), chain);
    const auto certificate_body = [](const byte_vector& list) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(static_cast<uint32_t>(list.size()));
        writer.write_bytes(list);
        return body;
    };
    const auto run_after_ee = [&](const function<void(udp_socket&, const ip_address&, dtls13_fake_server&)>& sender) {
        return run_dtls13_client_with(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body());
                    sender(server, peer, srv);
                });
    };
    const auto expect_certificate_error = [&](const byte_vector& body, const char* expected) {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate, body);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect_certificate_error(byte_vector(), "malformed DTLS 1.3 Certificate");
    expect_certificate_error(byte_vector{0x02, 0xAA}, "malformed DTLS 1.3 Certificate");
    expect_certificate_error(byte_vector{0x00, 0x00}, "malformed DTLS 1.3 Certificate");
    expect_certificate_error(byte_vector{0x00, 0x00, 0x00, 0x10, 0x01}, "malformed DTLS 1.3 Certificate");
    expect_certificate_error(certificate_body(byte_vector{}), "peer certificate list is empty");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00}), "malformed DTLS 1.3 certificate list");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x01}), "malformed DTLS 1.3 certificate list");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x05, 0xAA, 0xBB}),
                             "malformed DTLS 1.3 certificate list");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x01, 0xAA}),
                             "malformed DTLS 1.3 certificate list");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x00, 0x00, 0x05, 0xAA}),
                             "malformed DTLS 1.3 certificate list");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x02, 0xAA, 0xBB, 0x00, 0x00}),
                             "failed to parse peer certificate");
    expect_certificate_error(certificate_body(byte_vector{0x00, 0x00, 0x00, 0x00, 0x02, 0x11, 0x22}),
                             "failed to parse peer certificate");
    {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate_verify,
                                                      byte_vector{0x08, 0x04, 0x00, 0x00});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("CertificateVerify before Certificate"), string::npos) << result.error.data();
    }
    const auto expect_cv_error = [&](const byte_vector& cv_body, const char* expected) {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate, valid_certificate);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate_verify, cv_body);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect_cv_error(byte_vector(), "malformed CertificateVerify");
    expect_cv_error(byte_vector{0x08}, "malformed CertificateVerify");
    expect_cv_error(byte_vector{0x08, 0x04, 0x00}, "malformed CertificateVerify");
    expect_cv_error(byte_vector{0x08, 0x04, 0x00, 0x05, 0xAA}, "malformed CertificateVerify");
    expect_cv_error(byte_vector{0x02, 0x01, 0x00, 0x00}, "unsupported CertificateVerify signature scheme");
    expect_cv_error(byte_vector{0x08, 0x04, 0x00, 0x00}, "CertificateVerify signature verification failed");
    expect_cv_error(byte_vector{0x08, 0x05, 0x00, 0x00}, "CertificateVerify signature verification failed");
    expect_cv_error(byte_vector{0x04, 0x03, 0x00, 0x00}, "CertificateVerify signature verification failed");
    expect_cv_error(byte_vector{0x05, 0x03, 0x00, 0x00}, "CertificateVerify signature verification failed");
}

TEST(Dtls13ClientResidualTest, RejectsMalformedCertificateRequestFinishedAndIncompleteFlight) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    const auto run_after_ee = [&](const function<void(udp_socket&, const ip_address&, dtls13_fake_server&)>& sender) {
        return run_dtls13_client_with(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body());
                    sender(server, peer, srv);
                });
    };
    {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, 13, byte_vector());
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed CertificateRequest"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, 13, byte_vector{0x02, 0xAA});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("malformed CertificateRequest"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector wrong(32, 0x00);
                    dtls13_fake_server_send_finished(server, peer, srv, wrong.view());
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server Finished verification failed"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result =
                run_after_ee([&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_key_update, byte_vector{0x00});
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected DTLS 1.3 handshake message"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(),
                                                    false)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body());
                    dtls13_fake_server_send_finished(server, peer, srv);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("incomplete DTLS 1.3 server flight"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client_with(
                [](ssl_context& context) { context.set_verify_mode(ssl_verify::peer); },
                [](ssl_stream& stream) { stream.set_peer_identity("localhost"); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    vector<x509_cert> chain;
                    private_key key;
                    if (!dtls13_load_server_identity(chain, key)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(),
                                                    false)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body());
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate,
                                                      make_certificate13(const_byte_view(), chain));
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate_verify,
                                                      dtls13_fake_certificate_verify_body(srv, key));
                    dtls13_fake_server_send_finished(server, peer, srv);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server certificate verification failed"), string::npos) << result.error.data();
    }
}

TEST(Dtls13ClientResidualTest, CompletesNonPskHandshakeAndExchangesApplicationData) {
    vector<x509_cert> chain;
    private_key key;
    ASSERT_TRUE(dtls13_load_server_identity(chain, key));
    bool server_saw_finished = false;
    bool server_saw_application = false;
    ssize_t written = -1;
    ssize_t received_count = -1;
    char read_buffer[16] = {};
    const dtls_client_result result = run_dtls13_client_full(
            [&](ssl_context& context) {
                context.set_verify_mode(ssl_verify::peer);
                ASSERT_TRUE(context.load_verify_locations(resource_path("test-server.crt"), path()));
            },
            [&](ssl_stream& stream) { stream.set_sni_hostname("localhost"); },
            [&](ssl_stream& stream) {
                EXPECT_EQ(stream.write(nullptr, 5), -1);
                EXPECT_EQ(stream.read(nullptr, 5), -1);
                written = stream.write("ping", 4);
                received_count = stream.read(read_buffer, 4);
                EXPECT_FALSE(stream.write_early_data("x", 1));
            },
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                dtls13_client_hello_info hello;
                if (!extract_dtls13_client_hello(first, hello)) {
                    return;
                }
                dtls13_fake_server srv;
                if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(),
                                                false)) {
                    return;
                }
                dtls13_send_to(server, peer, srv.server_hello_record);
                dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                  dtls13_fake_server_ee_body());
                dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate,
                                                  make_certificate13(const_byte_view(), chain));
                dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate_verify,
                                                  dtls13_fake_certificate_verify_body(srv, key));
                dtls13_fake_server_send_finished(server, peer, srv);
                dtls13_fake_server_derive_application(srv);
                dtls13_fake_server_send_ticket(server, peer, srv);
                server.set_receive_timeout(milliseconds(2000));
                for (int attempt = 0; attempt < 8 && !server_saw_application; ++attempt) {
                    byte_vector datagram;
                    ip_address from;
                    if (!dtls13_receive_from(server, datagram, from)) {
                        break;
                    }
                    if (datagram.empty() || (datagram[0] & 0xE0U) != 0x20U) {
                        continue;
                    }
                    size_t consumed = 0;
                    tls_content_type inner{};
                    const_byte_view view(datagram.data(), datagram.size());
                    const optional<byte_vector> finished_record = srv.hs_read.open(view, consumed, inner);
                    if (finished_record) {
                        if (inner == tls_content_type::handshake && !finished_record->empty() &&
                            (*finished_record)[0] == handshake_finished) {
                            server_saw_finished = true;
                        }
                        continue;
                    }
                    const optional<byte_vector> application = srv.app_read.open(view, consumed, inner);
                    if (!application) {
                        continue;
                    }
                    if (inner == tls_content_type::application_data && *application == text_bytes("ping")) {
                        server_saw_application = true;
                        const byte_vector pong = text_bytes("pong");
                        const byte_vector record = srv.app_write.seal(tls_content_type::application_data, pong.view());
                        dtls13_send_to(server, peer, record);
                    }
                }
            });
    EXPECT_TRUE(result.established) << result.error.data();
    EXPECT_TRUE(server_saw_finished);
    EXPECT_TRUE(server_saw_application);
    EXPECT_EQ(written, 4);
    EXPECT_EQ(received_count, 4);
    EXPECT_EQ(memcmp(read_buffer, "pong", 4), 0);
}

TEST(Dtls13ClientResidualTest, AnswersCertificateRequestWithAndWithoutCertificate) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    const auto run_case = [&](const bool with_certificate, vector<uint8_t>& seen) {
        const dtls_client_result result = run_dtls13_client_with(
                [&](ssl_context& context) {
                    if (with_certificate) {
                        EXPECT_TRUE(context.load_certificate(resource_path("test-server.crt"),
                                                             resource_path("test-server.key")));
                    }
                },
                [&](ssl_stream& stream) { stream.set_session(session); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                    dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                      dtls13_fake_server_ee_body());
                    dtls13_fake_server_send_handshake(server, peer, srv, 13, byte_vector{0x00});
                    dtls13_fake_server_send_finished(server, peer, srv);
                    dtls13_fake_server_derive_application(srv);
                    dtls13_fake_server_send_ticket(server, peer, srv);
                    server.set_receive_timeout(milliseconds(1500));
                    const size_t expected_count = with_certificate ? 3u : 2u;
                    for (int attempt = 0; attempt < 10 && seen.size() < expected_count; ++attempt) {
                        byte_vector datagram;
                        ip_address from;
                        if (!dtls13_receive_from(server, datagram, from)) {
                            break;
                        }
                        if (datagram.empty() || (datagram[0] & 0xE0U) != 0x20U) {
                            continue;
                        }
                        size_t consumed = 0;
                        tls_content_type inner{};
                        const optional<byte_vector> opened =
                                srv.hs_read.open(const_byte_view(datagram.data(), datagram.size()), consumed, inner);
                        if (!opened || inner != tls_content_type::handshake || opened->empty()) {
                            continue;
                        }
                        const uint8_t type = (*opened)[0];
                        if (type == handshake_certificate || type == handshake_certificate_verify ||
                            type == handshake_finished) {
                            seen.push_back(type);
                        }
                    }
                });
        EXPECT_TRUE(result.established) << result.error.data();
    };
    vector<uint8_t> with_certificate;
    run_case(true, with_certificate);
    ASSERT_EQ(with_certificate.size(), 3u);
    EXPECT_EQ(with_certificate[0], handshake_certificate);
    EXPECT_EQ(with_certificate[1], handshake_certificate_verify);
    EXPECT_EQ(with_certificate[2], handshake_finished);
    vector<uint8_t> without_certificate;
    run_case(false, without_certificate);
    ASSERT_EQ(without_certificate.size(), 2u);
    EXPECT_EQ(without_certificate[0], handshake_certificate);
    EXPECT_EQ(without_certificate[1], handshake_finished);
}

TEST(Dtls13ClientResidualTest, WriteEarlyDataValidatesSessionsAndInputs) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    const shared_ptr<tls_session> valid = dtls13_make_session(suite, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(valid != nullptr);
    const auto try_early = [&](const function<void(ssl_context&)>& configure, const shared_ptr<tls_session>& session,
                               const void* buffer, const size_t size) {
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        if (configure) {
            configure(context);
        }
        udp_socket socket;
        socket.open(ip_family::inet4);
        const auto bind = ip_address::parse("127.0.0.1", ports(0));
        if (!bind) {
            return false;
        }
        socket.bind(*bind);
        ssl_stream stream(context);
        stream.set_fd(socket.native_handle());
        if (session != nullptr) {
            stream.set_session(session);
        }
        const bool result = stream.write_early_data(buffer, size);
        stream.close();
        return result;
    };
    const function<void(ssl_context&)> no_config = function<void(ssl_context&)>();
    const char data[] = "early";
    EXPECT_FALSE(try_early(no_config, nullptr, data, 5));
    EXPECT_FALSE(try_early(no_config,
                           dtls13_make_session(suite, tls_version::tls_1_3, seconds(1), 0x5A, true,
                                               system_clock::now() - seconds(1000)),
                           data, 5));
    EXPECT_FALSE(try_early(
            no_config,
            dtls13_make_session(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, tls_version::tls_1_2, seconds(300)),
            data, 5));
    EXPECT_FALSE(
            try_early(no_config, dtls13_make_session(suite, tls_version::tls_1_3, seconds(300), 0x5A, false), data, 5));
    EXPECT_FALSE(try_early(
            no_config,
            dtls13_make_session(tls_cipher_suite::tls_chacha20_poly1305_sha256, tls_version::tls_1_3, seconds(300)),
            data, 5));
    EXPECT_FALSE(
            try_early([](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                      dtls13_make_session(tls_cipher_suite::tls_aes_256_gcm_sha384, tls_version::tls_1_3, seconds(300)),
                      data, 5));
    EXPECT_FALSE(try_early(no_config, valid, nullptr, 5));
    EXPECT_FALSE(try_early(no_config, valid, data, 0));
    EXPECT_FALSE(try_early(no_config, valid, data, 4097));
    EXPECT_FALSE(try_early(no_config, valid, data, 5));
}

TEST(Dtls13ClientResidualTest, RejectsMalformedHelloRetryRequestCookiesAndDuplicateSuites) {
    const auto expect_hrr_error = [&](const byte_vector& cookie_value, const char* expected) {
        byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
        const byte_vector cookie_extension = make_extension(extension_cookie, cookie_value);
        extensions.insert(extensions.end(), cookie_extension.begin(), cookie_extension.end());
        const byte_vector body = dtls13_hrr_body(0x1301, extensions);
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    (void) first;
                    dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect_hrr_error(byte_vector{0x00, 0x00}, "HelloRetryRequest is missing a cookie");
    expect_hrr_error(byte_vector{0x00, 0x05, 0x01, 0x02}, "malformed HelloRetryRequest cookie");
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const char data[] = "early";
    {
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        context.set_ciphersuites("TLS_AES_128_GCM_SHA256:TLS_AES_128_GCM_SHA256:ECDHE-RSA-AES128-GCM-SHA256");
        udp_socket socket;
        socket.open(ip_family::inet4);
        const auto bind = ip_address::parse("127.0.0.1", ports(0));
        ASSERT_TRUE(bind.has_value());
        socket.bind(*bind);
        ssl_stream stream(context);
        stream.set_fd(socket.native_handle());
        stream.set_session(session);
        EXPECT_FALSE(stream.write_early_data(data, 5));
        EXPECT_FALSE(stream.write_early_data(data, 5));
        stream.close();
    }
}

TEST(Dtls13ClientResidualTest, WriteEarlyDataRequiresExplicitProfileOptIn) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const auto try_write = [&](const bool enable) {
        ssl_context context(ssl_method::dtls_client);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
        if (enable) {
            context.enable_early_data();
        }
        udp_socket server;
        server.open(ip_family::inet4);
        const auto bind = ip_address::parse("127.0.0.1", ports(0));
        if (!bind) {
            return false;
        }
        server.bind(*bind);
        const auto server_endpoint = server.local_endpoint();
        if (!server_endpoint) {
            return false;
        }
        udp_socket socket;
        socket.open(ip_family::inet4);
        socket.bind(*bind);
        socket.connect(*server_endpoint);
        ssl_stream stream(context);
        stream.set_fd(socket.native_handle());
        stream.set_session(session);
        const bool result = stream.write_early_data("early", 5);
        stream.close();
        return result;
    };
    EXPECT_FALSE(try_write(false));
    EXPECT_TRUE(try_write(true));
}

TEST(Dtls13ClientResidualTest, SendsEarlyDataWithFakeServer) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    bool early_sent = false;
    bool second_early = true;
    bool early_accepted = false;
    bool peer_certificate_valid = true;
    const dtls_client_result result = run_dtls13_client_full(
            [](ssl_context& context) { context.enable_early_data(); },
            [&](ssl_stream& stream) {
                stream.set_session(session);
                early_sent = stream.write_early_data("early", 5);
                second_early = stream.write_early_data("early", 5);
            },
            [&](ssl_stream& stream) {
                early_accepted = stream.early_data_accepted();
                peer_certificate_valid = stream.peer_certificate().is_valid();
            },
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                dtls13_client_hello_info hello;
                if (!extract_dtls13_client_hello(first, hello)) {
                    return;
                }
                dtls13_fake_server srv;
                if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
                    return;
                }
                dtls13_send_to(server, peer, srv.server_hello_record);
                dtls13_send_to(server, peer,
                               srv.hs_write.seal(tls_content_type::application_data, text_bytes("pre").view()));
                const byte_vector extensions = make_extension(extension_early_data, byte_vector());
                dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                                  dtls13_fake_server_ee_body(extensions));
                dtls13_fake_server_send_finished(server, peer, srv);
                dtls13_fake_server_derive_application(srv);
                dtls13_fake_server_send_ticket(server, peer, srv);
            });
    EXPECT_TRUE(early_sent);
    EXPECT_FALSE(second_early);
    EXPECT_TRUE(early_accepted);
    EXPECT_FALSE(peer_certificate_valid);
    EXPECT_TRUE(result.established) << result.error.data();
}

TEST(Dtls13ClientResidualTest, SkipsUnusableSessionsDuringClientHello) {
    struct probe_result {
        dtls_client_result result;
        bool offers_psk{true};
        bool resumable{false};
    };
    const auto probe = [&](const function<void(ssl_context&)>& configure, const shared_ptr<tls_session>& session) {
        probe_result outcome;
        outcome.result = run_dtls13_client_with(
                configure,
                [&](ssl_stream& stream) {
                    if (session != nullptr) {
                        stream.set_session(session);
                        outcome.resumable = stream.session_resumable();
                    }
                },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (extract_dtls13_client_hello(first, hello)) {
                        const_byte_view psk_extension{};
                        outcome.offers_psk =
                                find_extension(hello.extensions.view(), extension_pre_shared_key, psk_extension);
                    }
                    dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                });
        return outcome;
    };
    const function<void(ssl_context&)> no_config = function<void(ssl_context&)>();
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    {
        const probe_result outcome = probe(no_config, dtls13_make_session(suite, tls_version::tls_1_3, seconds(1), 0x5A,
                                                                          true, system_clock::now() - seconds(1000)));
        EXPECT_FALSE(outcome.offers_psk);
        EXPECT_FALSE(outcome.result.established);
    }
    {
        const probe_result outcome =
                probe(no_config, dtls13_make_session(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
                                                     tls_version::tls_1_2, seconds(300)));
        EXPECT_FALSE(outcome.offers_psk);
    }
    {
        const probe_result outcome =
                probe(no_config, dtls13_make_session(suite, tls_version::tls_1_3, seconds(300), 0x5A, false));
        EXPECT_FALSE(outcome.offers_psk);
    }
    {
        const probe_result outcome =
                probe(no_config, dtls13_make_session(tls_cipher_suite::tls_chacha20_poly1305_sha256,
                                                     tls_version::tls_1_3, seconds(300)));
        EXPECT_FALSE(outcome.offers_psk);
    }
    {
        const probe_result outcome = probe(
                [](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                dtls13_make_session(tls_cipher_suite::tls_aes_256_gcm_sha384, tls_version::tls_1_3, seconds(300)));
        EXPECT_FALSE(outcome.offers_psk);
    }
    {
        const probe_result outcome = probe(no_config, dtls13_make_session(suite, tls_version::tls_1_3, seconds(300)));
        EXPECT_TRUE(outcome.offers_psk);
        EXPECT_TRUE(outcome.resumable);
        EXPECT_FALSE(outcome.result.established);
        EXPECT_NE(outcome.result.error.find("fatal DTLS 1.3 alert"), string::npos) << outcome.result.error.data();
    }
}

TEST(Dtls13ClientResidualTest, RejectsInvalidHelloRetryRequests) {
    const auto hrr_extensions = [](const bool with_cookie) {
        byte_vector extensions = make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC});
        if (with_cookie) {
            byte_vector cookie_data;
            byte_writer writer(cookie_data);
            writer.write_be16(4);
            writer.write_bytes(byte_vector{0x11, 0x22, 0x33, 0x44});
            const byte_vector cookie_extension = make_extension(extension_cookie, cookie_data);
            extensions.insert(extensions.end(), cookie_extension.begin(), cookie_extension.end());
        }
        return extensions;
    };
    const auto hrr_with_tail = [](const byte_vector& tail) {
        byte_vector body;
        byte_writer writer(body);
        writer.write_be16(dtls13_legacy_version);
        writer.write_bytes(const_byte_view(hello_retry_random, sizeof(hello_retry_random)));
        writer.write_bytes(tail);
        return body;
    };
    const auto expect_hrr_error = [&](const byte_vector& body, const char* expected) {
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    expect_hrr_error(hrr_with_tail(byte_vector()), "malformed HelloRetryRequest");
    expect_hrr_error(hrr_with_tail(byte_vector{0x00}), "malformed HelloRetryRequest");
    expect_hrr_error(hrr_with_tail(byte_vector{0x05, 0x11, 0x22}), "malformed HelloRetryRequest");
    expect_hrr_error(hrr_with_tail(byte_vector{0x00, 0x13, 0x01, 0x00, 0x00, 0x0A}), "malformed HelloRetryRequest");
    {
        const dtls_client_result result = run_dtls13_client_with(
                [](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_send_to(server, peer,
                                   dtls13_plain_handshake(handshake_server_hello, 0,
                                                          dtls13_hrr_body(0x1302, hrr_extensions(false))));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected a cipher suite we did not offer"), string::npos)
                << result.error.data();
    }
    {
        dtls13_client_hello_info second;
        bool second_received = false;
        const byte_vector extensions = hrr_extensions(true);
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    const byte_vector hrr = dtls13_hrr_body(0x1301, extensions);
                    dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, hrr));
                    server.set_receive_timeout(milliseconds(1500));
                    for (int attempt = 0; attempt < 10 && !second_received; ++attempt) {
                        byte_vector datagram;
                        ip_address from;
                        if (!dtls13_receive_from(server, datagram, from)) {
                            break;
                        }
                        if (extract_dtls13_client_hello(datagram, second)) {
                            second_received = true;
                        }
                    }
                    dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_server_hello, 1, hrr));
                });
        EXPECT_TRUE(second_received);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("unexpected second HelloRetryRequest"), string::npos) << result.error.data();
    }
    {
        const shared_ptr<tls_session> session =
                dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
        ASSERT_TRUE(session != nullptr);
        dtls13_client_hello_info second;
        bool second_received = false;
        bool second_offers_psk = true;
        const byte_vector extensions = hrr_extensions(true);
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_send_to(
                            server, peer,
                            dtls13_plain_handshake(handshake_server_hello, 0, dtls13_hrr_body(0x1302, extensions)));
                    server.set_receive_timeout(milliseconds(1500));
                    for (int attempt = 0; attempt < 10 && !second_received; ++attempt) {
                        byte_vector datagram;
                        ip_address from;
                        if (!dtls13_receive_from(server, datagram, from)) {
                            break;
                        }
                        if (extract_dtls13_client_hello(datagram, second)) {
                            second_received = true;
                        }
                    }
                    if (second_received) {
                        const_byte_view psk_extension{};
                        second_offers_psk =
                                find_extension(second.extensions.view(), extension_pre_shared_key, psk_extension);
                    }
                    dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                });
        EXPECT_TRUE(second_received);
        EXPECT_FALSE(second_offers_psk);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        dtls13_client_hello_info second;
        bool second_received = false;
        const byte_vector extensions = hrr_extensions(true);
        const dtls_client_result result =
                run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                       [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                           dtls13_send_to(server, peer,
                                                          dtls13_plain_handshake(handshake_server_hello, 0,
                                                                                 dtls13_hrr_body(0x1301, extensions)));
                                           server.set_receive_timeout(milliseconds(1500));
                                           for (int attempt = 0; attempt < 10 && !second_received; ++attempt) {
                                               byte_vector datagram;
                                               ip_address from;
                                               if (!dtls13_receive_from(server, datagram, from)) {
                                                   break;
                                               }
                                               if (extract_dtls13_client_hello(datagram, second)) {
                                                   second_received = true;
                                               }
                                           }
                                           dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                                       });
        EXPECT_TRUE(second_received);
        EXPECT_FALSE(second.cookie.empty());
        EXPECT_FALSE(result.established);
    }
}

TEST(Dtls13ClientResidualTest, RejectsInvalidPskSelectionsAndSuites) {
    {
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(),
                                                    true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected an unoffered pre_shared_key"), string::npos)
                << result.error.data();
    }
    {
        const shared_ptr<tls_session> session =
                dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
        ASSERT_TRUE(session != nullptr);
        const byte_vector psk = dtls13_session_psk(session);
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_client_hello_info hello;
                    if (!extract_dtls13_client_hello(first, hello)) {
                        return;
                    }
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_256_gcm_sha384, psk, true)) {
                        return;
                    }
                    dtls13_send_to(server, peer, srv.server_hello_record);
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected a cipher suite inconsistent with pre_shared_key"), string::npos)
                << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client_with(
                [](ssl_context& context) { context.set_ciphersuites("TLS_AES_128_GCM_SHA256"); },
                function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_send_to(server, peer,
                                   dtls13_plain_handshake(handshake_server_hello, 0,
                                                          dtls13_server_hello_body(0x1302, byte_vector())));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("server selected a cipher suite we did not offer"), string::npos)
                << result.error.data();
    }
}

TEST(Dtls13ServerResidualTest, RejectsMalformedClientHellos) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    dtls13_fake_client probe;
    dtls13_fake_client_generate_keys(probe);
    const byte_vector random(32, 0x11);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    const byte_vector extensions = dtls13_fake_client_default_extensions(probe, byte_vector());
    const byte_vector full_hello = dtls13_client_hello_body(random, byte_vector(), suites, extensions);
    const auto run_hello = [&](const byte_vector& body) {
        return run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, body);
        });
    };
    {
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_send_plain(client, client_socket, handshake_certificate, byte_vector{0x00, 0x00, 0x00});
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("expected ClientHello"), string::npos) << result.error.data();
    }
    const size_t truncations[] = {1, 20, 34, 35, 36, 37, 38, 40, 42, 43, 44, 45, 46};
    for (const size_t length: truncations) {
        const byte_vector truncated(full_hello.begin(), full_hello.begin() + static_cast<ptrdiff_t>(length));
        const dtls_server_result result = run_hello(truncated);
        EXPECT_FALSE(result.accepted) << length;
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << length << ": " << result.error.data();
    }
    {
        byte_vector bad_version = full_hello;
        bad_version[0] = 0x03;
        bad_version[1] = 0x03;
        const dtls_server_result result = run_hello(bad_version);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported DTLS version"), string::npos) << result.error.data();
    }
    const byte_vector key_share_extension = dtls13_fake_client_key_share_extension(probe);
    const auto expect_not_offered = [&](const byte_vector& versions_extension) {
        byte_vector custom;
        byte_writer writer(custom);
        writer.write_bytes(versions_extension);
        writer.write_bytes(key_share_extension);
        const byte_vector body = dtls13_client_hello_body(random, byte_vector(), suites, custom);
        const dtls_server_result result = run_hello(body);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 was not offered"), string::npos) << result.error.data();
    };
    {
        byte_vector custom;
        byte_writer writer(custom);
        writer.write_bytes(key_share_extension);
        const byte_vector body = dtls13_client_hello_body(random, byte_vector(), suites, custom);
        const dtls_server_result result = run_hello(body);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 was not offered"), string::npos) << result.error.data();
    }
    expect_not_offered(make_extension(extension_supported_versions, byte_vector()));
    expect_not_offered(make_extension(extension_supported_versions, byte_vector{0x00, 0xFE, 0xFC}));
    expect_not_offered(make_extension(extension_supported_versions, byte_vector{0x02, 0x03, 0x04, 0x03, 0x03}));
}

TEST(Dtls13ServerResidualTest, HandlesCookieAndHelloRetryRequestFlows) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    context.set_alpn_protos({"h2", "http/1.1"});
    const byte_vector random(32, 0x22);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    const auto cookie_extension = [](const byte_vector& cookie) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(cookie.size()));
        writer.write_bytes(cookie);
        return make_extension(extension_cookie, data);
    };
    const auto share_value = [](const dtls13_fake_client& client) {
        byte_vector share;
        byte_writer share_writer(share);
        share_writer.write_be16(0x001D);
        share_writer.write_be16(32);
        share_writer.write_bytes(client.public_bytes);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(share.size()));
        data_writer.write_bytes(share);
        return data;
    };
    const auto base_extensions = [&](const byte_vector& key_share, const byte_vector& cookie,
                                     const byte_vector& extra) {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0x02, 0xFE, 0xFC}));
        writer.write_bytes(make_extension(extension_supported_groups, byte_vector{0x00, 0x02, 0x00, 0x1D}));
        writer.write_bytes(
                make_extension(extension_signature_algorithms, byte_vector{0x00, 0x04, 0x08, 0x04, 0x04, 0x03}));
        if (!key_share.empty()) {
            writer.write_bytes(make_extension(extension_key_share, key_share));
        }
        if (!cookie.empty()) {
            writer.write_bytes(cookie_extension(cookie));
        }
        writer.write_bytes(extra);
        return extensions;
    };
    const auto run_with_hrr =
            [&](const function<void(dtls13_fake_client&, udp_socket&, const byte_vector&)>& second_sender) {
                return run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
                    dtls13_fake_client client;
                    dtls13_fake_client_generate_keys(client);
                    const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
                    const byte_vector first_body =
                            dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
                    dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, first_body);
                    byte_vector hrr_body;
                    if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
                        return;
                    }
                    byte_vector cookie;
                    if (!dtls13_is_hello_retry_body(hrr_body) || !dtls13_extract_hrr_cookie_body(hrr_body, cookie)) {
                        return;
                    }
                    second_sender(client, client_socket, cookie);
                });
            };
    {
        const byte_vector no_key_share = base_extensions(byte_vector(), byte_vector(), byte_vector());
        const byte_vector body = dtls13_client_hello_body(
                random, byte_vector(), suites,
                dtls13_fake_client_default_extensions(dtls13_fake_client(), byte_vector(), false, false));
        (void) no_key_share;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            const byte_vector extensions = dtls13_fake_client_default_extensions(client, byte_vector(), false, false);
            const byte_vector hello = dtls13_client_hello_body(random, byte_vector(), suites, extensions);
            dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, hello);
        });
        (void) body;
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("failed to compute the DTLS 1.3 cookie"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    (void) cookie;
                    dtls13_fake_client_send_plain(client, socket, handshake_certificate, byte_vector{0x00, 0x00, 0x00});
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("expected ClientHello with cookie"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    (void) cookie;
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, byte_vector{0xFE, 0xFD});
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("malformed ClientHello"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    const byte_vector bad_cookie{0x01, 0x02};
                    const byte_vector extensions = base_extensions(share_value(client), bad_cookie, byte_vector());
                    const byte_vector hello = dtls13_client_hello_body(random, bad_cookie, suites, extensions);
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 cookie verification failed"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    byte_vector bad_cookie = cookie;
                    bad_cookie[bad_cookie.size() - 1] = static_cast<byte_t>(bad_cookie[bad_cookie.size() - 1] ^ 0xFFU);
                    const byte_vector extensions = base_extensions(share_value(client), bad_cookie, byte_vector());
                    const byte_vector hello = dtls13_client_hello_body(random, bad_cookie, suites, extensions);
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("DTLS 1.3 cookie verification failed"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    const byte_vector hello = dtls13_client_hello_body(
                            random, cookie, suites, dtls13_fake_client_default_extensions(client, cookie));
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                    dtls13_fake_client_send_alert(socket, 2, 40);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    const byte_vector extensions = base_extensions(byte_vector(), cookie, byte_vector());
                    const byte_vector hello = dtls13_client_hello_body(random, cookie, suites, extensions);
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                    dtls13_fake_client_send_alert(socket, 2, 40);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported client key share"), string::npos) << result.error.data();
    }
    const auto expect_key_share_error = [&](const function<byte_vector(const dtls13_fake_client&)>& builder) {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    const byte_vector extensions = base_extensions(builder(client), cookie, byte_vector());
                    const byte_vector hello = dtls13_client_hello_body(random, cookie, suites, extensions);
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                    dtls13_fake_client_send_alert(socket, 2, 40);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported client key share"), string::npos) << result.error.data();
    };
    expect_key_share_error([](const dtls13_fake_client& client) {
        byte_vector share = [&]() {
            byte_vector value;
            byte_writer writer(value);
            writer.write_be16(0x001D);
            writer.write_be16(32);
            writer.write_bytes(client.public_bytes);
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(value.size()));
            data_writer.write_bytes(value);
            return data;
        }();
        share.pop_back();
        return share;
    });
    expect_key_share_error([](const dtls13_fake_client& client) {
        byte_vector share;
        byte_writer writer(share);
        writer.write_be16(0x001D);
        writer.write_be16(32);
        writer.write_bytes(client.public_bytes);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(share.size()));
        data_writer.write_bytes(share);
        data[1] = 35;
        return data;
    });
    expect_key_share_error([](const dtls13_fake_client& client) {
        byte_vector share;
        byte_writer writer(share);
        writer.write_be16(0x001E);
        writer.write_be16(32);
        writer.write_bytes(client.public_bytes);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(share.size()));
        data_writer.write_bytes(share);
        return data;
    });
    expect_key_share_error([](const dtls13_fake_client&) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(36);
        writer.write_be16(0x001D);
        writer.write_be16(33);
        writer.write_bytes(byte_vector(33, 0x44));
        return data;
    });
    const auto expect_alpn_result = [&](const byte_vector& alpn_value) {
        bool got_hrr = false;
        const dtls_server_result result =
                run_with_hrr([&](dtls13_fake_client& client, udp_socket& socket, const byte_vector& cookie) {
                    got_hrr = true;
                    const byte_vector extra = make_extension(extension_alpn, alpn_value);
                    const byte_vector extensions = base_extensions(share_value(client), cookie, extra);
                    const byte_vector hello = dtls13_client_hello_body(random, cookie, suites, extensions);
                    dtls13_fake_client_send_plain(client, socket, handshake_client_hello, hello);
                    dtls13_fake_client_send_alert(socket, 2, 40);
                });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    };
    expect_alpn_result(byte_vector{0x00});
    expect_alpn_result(byte_vector{0x00, 0x05, 0x02, 0x68, 0x32});
    expect_alpn_result(byte_vector{0x00, 0x02, 0x02, 0x68});
    expect_alpn_result(byte_vector{0x00, 0x08, 0x02, 0x78, 0x79, 0x02, 0x68, 0x32});
    expect_alpn_result(byte_vector{0x00, 0x08, 0x02, 0x78, 0x79, 0x02, 0x7A, 0x7A});
}

TEST(Dtls13ServerResidualTest, AcceptsValidCookieWithoutHelloRetryRequest) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x33);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    dtls13_fake_client client;
    dtls13_fake_client_generate_keys(client);
    const byte_vector extensions = dtls13_fake_client_default_extensions(client, byte_vector());
    const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, extensions);
    byte_vector cookie;
    bool got_cookie = false;
    {
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client sender;
            sender.public_bytes = client.public_bytes;
            dtls13_fake_client_send_plain(sender, client_socket, handshake_client_hello, first_body);
            byte_vector hrr_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
                return;
            }
            if (!dtls13_is_hello_retry_body(hrr_body)) {
                return;
            }
            got_cookie = dtls13_extract_hrr_cookie_body(hrr_body, cookie);
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_FALSE(result.accepted);
    }
    ASSERT_TRUE(got_cookie);
    {
        const byte_vector bad_suites{0x13, 0x03};
        const byte_vector good_extensions = dtls13_fake_client_default_extensions(client, cookie);
        const byte_vector body = dtls13_client_hello_body(random, cookie, bad_suites, good_extensions);
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client sender;
            sender.public_bytes = client.public_bytes;
            dtls13_fake_client_send_plain(sender, client_socket, handshake_client_hello, body);
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("no common DTLS 1.3 cipher suite"), string::npos) << result.error.data();
    }
    {
        const byte_vector good_extensions = dtls13_fake_client_default_extensions(client, cookie);
        const byte_vector body = dtls13_client_hello_body(random, cookie, suites, good_extensions);
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client sender;
            sender.public_bytes = client.public_bytes;
            dtls13_fake_client_send_plain(sender, client_socket, handshake_client_hello, body);
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(Dtls13PostHandshakeResidualTest, HandlesKeyUpdateAndApplicationData) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    ssize_t first_read = -2;
    ssize_t null_write = 0;
    ssize_t reply_write = -1;
    ssize_t big_write = -1;
    char buffer[16] = {};
    bool server_rekeyed = false;
    const dtls_client_result result = run_dtls13_client_full(
            function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
            [&](ssl_stream& stream) {
                first_read = stream.read(buffer, 8);
                null_write = stream.write(nullptr, 5);
                reply_write = stream.write("reply", 5);
                const byte_vector big(20000, 0x41);
                big_write = stream.write(big.data(), big.size());
            },
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                dtls13_fake_server srv;
                if (!dtls13_fake_server_complete_psk(server, peer, first, psk, false, srv)) {
                    return;
                }
                dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_key_update, byte_vector{0x01});
                const byte_vector next_server_secret =
                        dtls13_update_traffic_secret(srv.suite, srv.server_app_secret.view());
                if (next_server_secret.empty() || !srv.app_write.rekey(next_server_secret.view())) {
                    return;
                }
                server_rekeyed = true;
                dtls13_fake_server_send_application(server, peer, srv, text_bytes("hello"));
            });
    EXPECT_TRUE(result.established) << result.error.data();
    EXPECT_TRUE(server_rekeyed);
    EXPECT_EQ(first_read, 5);
    EXPECT_EQ(memcmp(buffer, "hello", 5), 0);
    EXPECT_EQ(null_write, -1);
    EXPECT_EQ(reply_write, 5);
    EXPECT_EQ(big_write, 20000);
}

TEST(Dtls13PostHandshakeResidualTest, HandlesMalformedPostHandshakeRecordsAndTickets) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    struct post_outcome {
        dtls_client_result result;
        ssize_t count{-2};
        string error;
    };
    const auto run_tail = [&](const function<void(udp_socket&, const ip_address&, dtls13_fake_server&)>& tail,
                              const function<ssize_t(ssl_stream&)>& action) {
        post_outcome outcome;
        outcome.result = run_dtls13_client_full(
                function<void(ssl_context&)>(), [&](ssl_stream& stream) { stream.set_session(session); },
                [&](ssl_stream& stream) {
                    outcome.count = action(stream);
                    outcome.error = stream.last_error();
                },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_fake_server srv;
                    if (!dtls13_fake_server_complete_psk(server, peer, first, psk, false, srv)) {
                        return;
                    }
                    tail(server, peer, srv);
                });
        return outcome;
    };
    const auto make_body = [](const function<void(byte_writer&)>& fill) {
        byte_vector body;
        byte_writer writer(body);
        fill(writer);
        return body;
    };
    const auto read_once = [](ssl_stream& stream) -> ssize_t {
        char buffer[16] = {};
        return stream.read(buffer, 8);
    };
    vector<byte_vector> malformed_tickets;
    malformed_tickets.push_back(byte_vector());
    malformed_tickets.push_back(make_body([](byte_writer& writer) { writer.write_be32(300); }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
    }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(4);
    }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(1);
        writer.write_u8(0xAA);
    }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(1);
        writer.write_u8(0xAA);
        writer.write_be16(5);
    }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(1);
        writer.write_u8(0xAA);
        writer.write_be16(1);
        writer.write_u8(0xBB);
    }));
    malformed_tickets.push_back(make_body([](byte_writer& writer) {
        writer.write_be32(300);
        writer.write_be32(0x11223344U);
        writer.write_u8(1);
        writer.write_u8(0xAA);
        writer.write_be16(1);
        writer.write_u8(0xBB);
        writer.write_be16(4);
        writer.write_u8(0xCC);
    }));
    for (const byte_vector& ticket_body: malformed_tickets) {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_new_session_ticket,
                                                           ticket_body);
                },
                read_once);
        EXPECT_TRUE(outcome.result.established) << outcome.result.error.data();
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("malformed NewSessionTicket"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector body = dtls13_new_session_ticket_body(0, 0x11223344U, byte_vector{1, 2, 3, 4},
                                                                            byte_vector(16, 0x77));
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_new_session_ticket, body);
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("ok"));
                },
                read_once);
        EXPECT_TRUE(outcome.result.established) << outcome.result.error.data();
        EXPECT_EQ(outcome.count, 2);
        EXPECT_TRUE(outcome.error.empty());
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_new_session_ticket,
                                                           byte_vector());
                },
                read_once);
        EXPECT_TRUE(outcome.result.established) << outcome.result.error.data();
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("malformed NewSessionTicket"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector payload{0x0B, 0x00};
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::handshake, payload.view()));
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("malformed encrypted DTLS 1.3 handshake"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    byte_vector message = dtls_serialize_handshake(handshake_certificate, srv.next_message_sequence++,
                                                                   byte_vector(5, 0x11).view());
                    message.resize(message.size() - 2);
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::handshake, message.view()));
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("truncated encrypted fragment"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector message =
                            dtls_serialize_handshake(30, srv.next_message_sequence++, byte_vector{0x01}.view());
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::handshake, message.view()));
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("invalid encrypted DTLS 1.3 fragment"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector ticket_body = dtls13_new_session_ticket_body(
                            300, 0x11223344U, byte_vector{1, 2, 3, 4}, byte_vector(16, 0x77));
                    const byte_vector message = dtls_serialize_handshake(
                            handshake_new_session_ticket, srv.next_message_sequence++, ticket_body.view());
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::handshake, message.view()));
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::handshake, message.view()));
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("dup"));
                },
                read_once);
        EXPECT_TRUE(outcome.result.established) << outcome.result.error.data();
        EXPECT_EQ(outcome.count, 3);
        EXPECT_TRUE(outcome.error.empty());
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_certificate,
                                                           byte_vector{0x00, 0x00, 0x00});
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("unexpected post-handshake message"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_t alert[2] = {1, static_cast<byte_t>(tls_alert::close_notify)};
                    dtls13_send_to(server, peer,
                                   srv.app_write.seal(tls_content_type::alert, const_byte_view(alert, 2)));
                },
                read_once);
        EXPECT_EQ(outcome.count, 0);
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_t alert[2] = {2, 40};
                    dtls13_send_to(server, peer,
                                   srv.app_write.seal(tls_content_type::alert, const_byte_view(alert, 2)));
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("fatal DTLS 1.3 alert"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector payload{2};
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::alert, payload.view()));
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("x"));
                },
                read_once);
        EXPECT_EQ(outcome.count, 1);
        EXPECT_TRUE(outcome.error.empty());
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    const byte_vector payload{1, 5};
                    dtls13_send_to(server, peer, srv.app_write.seal(tls_content_type::alert, payload.view()));
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("x"));
                },
                read_once);
        EXPECT_EQ(outcome.count, 1);
        EXPECT_TRUE(outcome.error.empty());
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_key_update, byte_vector{2});
                },
                read_once);
        EXPECT_EQ(outcome.count, -1);
        EXPECT_NE(outcome.error.find("malformed KeyUpdate"), string::npos) << outcome.error.data();
    }
    {
        const post_outcome outcome = run_tail(
                [&](udp_socket& server, const ip_address& peer, dtls13_fake_server& srv) {
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_key_update, byte_vector{0});
                    const byte_vector next_server_secret =
                            dtls13_update_traffic_secret(srv.suite, srv.server_app_secret.view());
                    if (next_server_secret.empty() || !srv.app_write.rekey(next_server_secret.view())) {
                        return;
                    }
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("zero"));
                },
                read_once);
        EXPECT_TRUE(outcome.result.established) << outcome.result.error.data();
        EXPECT_EQ(outcome.count, 4);
        EXPECT_TRUE(outcome.error.empty());
    }
}

TEST(Dtls13PostHandshakeResidualTest, HandlesTicketCollectionEdgeCases) {
    const shared_ptr<tls_session> session =
            dtls13_make_session(tls_cipher_suite::tls_aes_128_gcm_sha256, tls_version::tls_1_3, seconds(300));
    ASSERT_TRUE(session != nullptr);
    const byte_vector psk = dtls13_session_psk(session);
    const auto prepare = [&](ssl_stream& stream) { stream.set_session(session); };
    const auto send_flight_only = [&](udp_socket& server, const ip_address& peer, const byte_vector& first,
                                      dtls13_fake_server& srv) {
        dtls13_client_hello_info hello;
        if (!extract_dtls13_client_hello(first, hello)) {
            return false;
        }
        if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, psk, true)) {
            return false;
        }
        dtls13_send_to(server, peer, srv.server_hello_record);
        dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                          dtls13_fake_server_ee_body());
        dtls13_fake_server_send_finished(server, peer, srv);
        dtls13_fake_server_derive_application(srv);
        return true;
    };
    vector<x509_cert> chain;
    private_key key;
    ASSERT_TRUE(dtls13_load_server_identity(chain, key));
    const auto send_certificate_flight = [&](udp_socket& server, const ip_address& peer, const byte_vector& first,
                                             dtls13_fake_server& srv) {
        dtls13_client_hello_info hello;
        if (!extract_dtls13_client_hello(first, hello)) {
            return false;
        }
        if (!dtls13_fake_server_prepare(srv, hello, tls_cipher_suite::tls_aes_128_gcm_sha256, byte_vector(), false)) {
            return false;
        }
        dtls13_send_to(server, peer, srv.server_hello_record);
        dtls13_fake_server_send_handshake(server, peer, srv, handshake_encrypted_extensions,
                                          dtls13_fake_server_ee_body());
        dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate,
                                          make_certificate13(const_byte_view(), chain));
        dtls13_fake_server_send_handshake(server, peer, srv, handshake_certificate_verify,
                                          dtls13_fake_certificate_verify_body(srv, key));
        dtls13_fake_server_send_finished(server, peer, srv);
        dtls13_fake_server_derive_application(srv);
        return true;
    };
    {
        const dtls_client_result result =
                run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                       [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                           dtls13_fake_server srv;
                                           if (!send_certificate_flight(server, peer, first, srv)) {
                                               return;
                                           }
                                           dtls13_fake_server_send_post_handshake(
                                                   server, peer, srv, handshake_new_session_ticket, byte_vector());
                                       });
        EXPECT_TRUE(result.established) << result.error.data();
        EXPECT_NE(result.error.find("malformed NewSessionTicket"), string::npos) << result.error.data();
    }
    {
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_fake_server srv;
                    if (!send_certificate_flight(server, peer, first, srv)) {
                        return;
                    }
                    const byte_vector body = dtls13_new_session_ticket_body(300, 0x11223344U, byte_vector{1, 2, 3, 4},
                                                                            byte_vector(16, 0x77));
                    const byte_vector message = dtls_serialize_handshake(handshake_new_session_ticket,
                                                                         srv.next_message_sequence++, body.view());
                    const byte_vector first_record = srv.app_write.seal(tls_content_type::handshake, message.view());
                    const byte_vector second_record = srv.app_write.seal(tls_content_type::handshake, message.view());
                    byte_vector combined = first_record;
                    combined.insert(combined.end(), second_record.begin(), second_record.end());
                    dtls13_send_to(server, peer, combined);
                });
        EXPECT_TRUE(result.established) << result.error.data();
        EXPECT_TRUE(result.error.empty());
    }
    {
        ssize_t count = -2;
        char buffer[8] = {};
        const dtls_client_result result = run_dtls13_client_full(
                function<void(ssl_context&)>(), prepare, [&](ssl_stream& stream) { count = stream.read(buffer, 8); },
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    dtls13_fake_server srv;
                    if (!send_flight_only(server, peer, first, srv)) {
                        return;
                    }
                    const byte_vector body = dtls13_new_session_ticket_body(300, 0, byte_vector{1}, byte_vector());
                    dtls13_fake_server_send_post_handshake(server, peer, srv, handshake_new_session_ticket, body);
                    dtls13_fake_server_send_application(server, peer, srv, text_bytes("ok"));
                });
        EXPECT_TRUE(result.established) << result.error.data();
        EXPECT_EQ(count, 2);
    }
    {
        const dtls_client_result result =
                run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                       [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                           dtls13_fake_server srv;
                                           send_certificate_flight(server, peer, first, srv);
                                       });
        EXPECT_TRUE(result.established) << result.error.data();
        EXPECT_TRUE(result.error.empty());
    }
}

TEST(Dtls13ServerResidualTest, CompletesHandshakeWithFakeClient) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x55);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    bool client_done = false;
    const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
            return;
        }
        if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
            return;
        }
        dtls13_fake_client_send_finished(client, client_socket);
        client_done = true;
    });
    EXPECT_TRUE(client_done);
    EXPECT_TRUE(result.accepted) << result.error.data();
    EXPECT_TRUE(result.error.empty());
}

TEST(Dtls13ServerResidualTest, HandlesClientAuthenticationAndFlightErrors) {
    const byte_vector random(32, 0x66);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    vector<x509_cert> client_chain;
    private_key client_key;
    ASSERT_TRUE(dtls13_load_server_identity(client_chain, client_key));
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                return;
            }
            const byte_vector wrong(32, 0x00);
            dtls13_fake_client_send_finished(client, client_socket, wrong.view());
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("client Finished verification failed"), string::npos) << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_encrypted_extensions,
                                              byte_vector{0x00, 0x00});
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unexpected client handshake message"), string::npos) << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate_verify,
                                              byte_vector{0x08, 0x04, 0x00, 0x00});
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("CertificateVerify without client certificate"), string::npos)
                << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::peer);
        context.require_client_certificate();
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        ASSERT_TRUE(context.load_verify_locations(resource_path("test-server.crt"), path()));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, true)) {
                return;
            }
            const byte_vector finished_verify = dtls13_fake_client_finished_body(client);
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate,
                                              make_certificate13(const_byte_view(), client_chain));
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate_verify,
                                              dtls13_fake_client_certificate_verify_body(client, client_key));
            dtls13_fake_client_send_finished(client, client_socket, finished_verify.view());
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_TRUE(result.accepted) << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::peer);
        context.require_client_certificate();
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, true)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate,
                                              make_certificate13(const_byte_view(), client_chain));
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("client certificate verification failed"), string::npos) << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::peer);
        context.require_client_certificate();
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        ASSERT_TRUE(context.load_verify_locations(resource_path("test-server.crt"), path()));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, true)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate,
                                              make_certificate13(const_byte_view(), client_chain));
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate_verify,
                                              byte_vector{0x08, 0x04, 0x00, 0x00});
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("CertificateVerify signature verification failed"), string::npos)
                << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::peer);
        context.require_client_certificate();
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        ASSERT_TRUE(context.load_verify_locations(resource_path("test-server.crt"), path()));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, true)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate,
                                              make_certificate13(const_byte_view(), client_chain));
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate_verify,
                                              byte_vector{0x02, 0x01, 0x00, 0x00});
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("unsupported CertificateVerify signature scheme"), string::npos)
                << result.error.data();
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, true)) {
                return;
            }
            dtls13_fake_client_send_encrypted(client, client_socket, handshake_certificate,
                                              make_certificate13(const_byte_view(), vector<x509_cert>()));
            client_done = true;
        });
        EXPECT_TRUE(client_done);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("peer certificate list is empty"), string::npos) << result.error.data();
    }
}

TEST(Dtls13ServerResidualTest, ReceivesClientKeyUpdateAndRejectsClientTicket) {
    const byte_vector random(32, 0x67);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        ssize_t read_count = -2;
        char buffer[16] = {};
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(
                context,
                [&](udp_socket& client_socket) {
                    dtls13_fake_client client;
                    if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                        return;
                    }
                    if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                        return;
                    }
                    dtls13_fake_client_send_finished(client, client_socket);
                    const byte_vector update_message = dtls_serialize_handshake(
                            handshake_key_update, client.next_message_sequence++, byte_vector{1}.view());
                    const byte_vector update_record =
                            client.app_write.seal(tls_content_type::handshake, update_message.view());
                    client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(update_record.data()),
                                                               update_record.size()));
                    const byte_vector next_client_secret =
                            dtls13_update_traffic_secret(client.suite, client.client_app_secret.view());
                    if (next_client_secret.empty() || !client.app_write.rekey(next_client_secret.view())) {
                        return;
                    }
                    const byte_vector app_record =
                            client.app_write.seal(tls_content_type::application_data, text_bytes("post").view());
                    client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(app_record.data()),
                                                               app_record.size()));
                    client_done = true;
                },
                [&](ssl_stream& stream) { read_count = stream.read(buffer, 8); });
        EXPECT_TRUE(client_done);
        EXPECT_TRUE(result.accepted) << result.error.data();
        EXPECT_EQ(read_count, 4);
        EXPECT_EQ(memcmp(buffer, "post", 4), 0);
    }
    {
        ssl_context context(ssl_method::dtls_server);
        context.set_max_version(tls_version::tls_1_3);
        context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        ssize_t read_count = -2;
        char buffer[16] = {};
        string post_error;
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(
                context,
                [&](udp_socket& client_socket) {
                    dtls13_fake_client client;
                    if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
                        return;
                    }
                    if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                        return;
                    }
                    dtls13_fake_client_send_finished(client, client_socket);
                    const byte_vector body =
                            dtls13_new_session_ticket_body(300, 0, byte_vector{1, 2, 3, 4}, byte_vector(16, 0x77));
                    const byte_vector message = dtls_serialize_handshake(handshake_new_session_ticket,
                                                                         client.next_message_sequence++, body.view());
                    const byte_vector record = client.app_write.seal(tls_content_type::handshake, message.view());
                    client_socket.send(
                            memory_view<const char>(reinterpret_cast<const char*>(record.data()), record.size()));
                    client_done = true;
                },
                [&](ssl_stream& stream) {
                    read_count = stream.read(buffer, 8);
                    post_error = stream.last_error();
                });
        EXPECT_TRUE(client_done);
        EXPECT_TRUE(result.accepted) << result.error.data();
        EXPECT_EQ(read_count, -1);
        EXPECT_NE(post_error.find("unexpected NewSessionTicket from client"), string::npos) << post_error.data();
    }
}

TEST(Dtls13ResumptionResidualTest, ResumptionAndEarlyDataWithPersistentContext) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.enable_early_data();
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    EXPECT_TRUE(initial.session->resumable());
    EXPECT_FALSE(initial.client_session_reused);
    const dtls13_two_sided_outcome resumed = dtls13_run_two_sided(server_context, initial.session, false);
    EXPECT_TRUE(resumed.client_ok) << resumed.client_error.data();
    EXPECT_TRUE(resumed.server_ok) << resumed.server_error.data();
    EXPECT_TRUE(resumed.client_session_reused);
    EXPECT_TRUE(resumed.server_session_reused);
    EXPECT_FALSE(resumed.client_early_accepted);
    const dtls13_two_sided_outcome early = dtls13_run_two_sided(server_context, initial.session, true);
    EXPECT_TRUE(early.early_sent);
    EXPECT_TRUE(early.client_ok) << early.client_error.data();
    EXPECT_TRUE(early.server_ok) << early.server_error.data();
    EXPECT_TRUE(early.client_session_reused);
    EXPECT_TRUE(early.client_early_accepted);
    EXPECT_TRUE(early.server_early_accepted);
    {
        const dtls13_two_sided_outcome replay = dtls13_run_two_sided(server_context, initial.session, true);
        EXPECT_TRUE(replay.early_sent);
        EXPECT_TRUE(replay.client_ok) << replay.client_error.data();
        EXPECT_TRUE(replay.server_ok) << replay.server_error.data();
        EXPECT_FALSE(replay.client_early_accepted);
        EXPECT_FALSE(replay.server_early_accepted);
    }
    {
        const byte_vector secret = dtls13_session_psk(initial.session);
        const byte_vector ticket(initial.session->ticket().begin(), initial.session->ticket().end());
        const optional<tls_session> old_session =
                tls_session::create(tls_version::tls_1_3, initial.session->cipher_suite(), const_byte_view(),
                                    secret.view(), ticket.view(), system_clock::now() - seconds(120), seconds(300));
        ASSERT_TRUE(old_session.has_value());
        const dtls13_two_sided_outcome aged =
                dtls13_run_two_sided(server_context, make_shared<tls_session>(*old_session), true);
        EXPECT_TRUE(aged.early_sent);
        EXPECT_TRUE(aged.client_ok) << aged.client_error.data();
        EXPECT_TRUE(aged.server_ok) << aged.server_error.data();
        EXPECT_FALSE(aged.client_early_accepted);
        EXPECT_FALSE(aged.server_early_accepted);
    }
}

TEST(Dtls13RetransmissionResidualTest, ClientRetransmitsWhenServerIsSilent) {
    bool retransmitted = false;
    const dtls_client_result result =
            run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                   [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                       (void) first;
                                       this_thread::sleep_for(milliseconds(1200));
                                       byte_vector datagram;
                                       ip_address from;
                                       retransmitted = dtls13_receive_from(server, datagram, from);
                                       dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                                   });
    EXPECT_TRUE(retransmitted);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(Dtls13RetransmissionResidualTest, HandlesDuplicateClientHelloAndRetransmitsFlight) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x78);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    {
        bool got_second_hrr = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_generate_keys(client);
            const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
            const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
            dtls13_append_transcript(client.transcript, handshake_client_hello, first_body);
            client.next_message_sequence = 1;
            const byte_vector first_datagram = dtls13_plain_handshake(handshake_client_hello, 0, first_body);
            const auto send_raw = [&](const byte_vector& datagram) {
                client_socket.send(
                        memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
            };
            send_raw(first_datagram);
            byte_vector hrr_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
                return;
            }
            if (!dtls13_is_hello_retry_body(hrr_body)) {
                return;
            }
            this_thread::sleep_for(milliseconds(1100));
            send_raw(first_datagram);
            byte_vector resent_body;
            if (dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, resent_body) &&
                dtls13_is_hello_retry_body(resent_body)) {
                got_second_hrr = true;
            }
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_TRUE(got_second_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        bool got_hrr = false;
        bool client_done = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_generate_keys(client);
            const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
            const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
            dtls13_append_transcript(client.transcript, handshake_client_hello, first_body);
            client.next_message_sequence = 1;
            const byte_vector first_datagram = dtls13_plain_handshake(handshake_client_hello, 0, first_body);
            const auto send_raw = [&](const byte_vector& datagram) {
                client_socket.send(
                        memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
            };
            send_raw(first_datagram);
            byte_vector hrr_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
                return;
            }
            if (!dtls13_is_hello_retry_body(hrr_body)) {
                return;
            }
            got_hrr = true;
            byte_vector cookie;
            if (!dtls13_extract_hrr_cookie_body(hrr_body, cookie)) {
                return;
            }
            if (!dtls13_fake_client_apply_hrr(client, hrr_body)) {
                return;
            }
            send_raw(first_datagram);
            const byte_vector second_extensions = dtls13_fake_client_default_extensions(client, cookie);
            const byte_vector second_body = dtls13_client_hello_body(random, cookie, suites, second_extensions);
            dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, second_body);
            byte_vector sh_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, sh_body)) {
                return;
            }
            if (dtls13_is_hello_retry_body(sh_body) || !dtls13_fake_client_derive_keys(client, sh_body)) {
                return;
            }
            if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
                return;
            }
            dtls13_fake_client_send_finished(client, client_socket);
            client_done = true;
        });
        EXPECT_TRUE(got_hrr);
        EXPECT_TRUE(client_done);
        EXPECT_TRUE(result.accepted) << result.error.data();
    }
    {
        size_t queued = 0;
        bool got_hrr = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_generate_keys(client);
            const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
            const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
            dtls13_append_transcript(client.transcript, handshake_client_hello, first_body);
            client.next_message_sequence = 1;
            const byte_vector first_datagram = dtls13_plain_handshake(handshake_client_hello, 0, first_body);
            client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(first_datagram.data()),
                                                       first_datagram.size()));
            byte_vector hrr_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
                return;
            }
            if (!dtls13_is_hello_retry_body(hrr_body)) {
                return;
            }
            got_hrr = true;
            byte_vector cookie;
            if (!dtls13_extract_hrr_cookie_body(hrr_body, cookie) || !dtls13_fake_client_apply_hrr(client, hrr_body)) {
                return;
            }
            const byte_vector second_extensions = dtls13_fake_client_default_extensions(client, cookie);
            const byte_vector second_body = dtls13_client_hello_body(random, cookie, suites, second_extensions);
            dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, second_body);
            byte_vector sh_body;
            if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, sh_body)) {
                return;
            }
            if (dtls13_is_hello_retry_body(sh_body) || !dtls13_fake_client_derive_keys(client, sh_body)) {
                return;
            }
            this_thread::sleep_for(milliseconds(1200));
            client_socket.set_receive_timeout(milliseconds(400));
            byte_vector buffer(65535);
            for (int attempt = 0; attempt < 32; ++attempt) {
                ssize_t received = 0;
                try {
                    received = client_socket.receive(
                            memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
                } catch (...) {
                    break;
                }
                if (received <= 0) {
                    break;
                }
                ++queued;
            }
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_TRUE(got_hrr);
        EXPECT_GE(queued, 8u);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(Dtls13ClientResidualTest, RejectsMalformedServerHelloVariants) {
    dtls13_fake_client probe;
    dtls13_fake_client_generate_keys(probe);
    const auto share_value = [&]() {
        byte_vector share;
        byte_writer share_writer(share);
        share_writer.write_be16(0x001D);
        share_writer.write_be16(32);
        share_writer.write_bytes(probe.public_bytes);
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(share.size()));
        data_writer.write_bytes(share);
        return data;
    }();
    const auto make_extensions = [&](const byte_vector& key_share_value) {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0xFE, 0xFC}));
        if (!key_share_value.empty()) {
            writer.write_bytes(make_extension(extension_key_share, key_share_value));
        }
        return extensions;
    };
    const byte_vector full_body = dtls13_server_hello_body(0x1301, make_extensions(share_value));
    const auto expect_error_body = [&](const byte_vector& body, const char* expected) {
        const dtls_client_result result = run_dtls13_client_with(
                function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    (void) first;
                    dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_server_hello, 0, body));
                });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find(expected), string::npos) << result.error.data();
    };
    const size_t truncations[] = {1, 20, 34, 35, 36, 37, 38, 39, 40};
    for (const size_t length: truncations) {
        const byte_vector truncated(full_body.begin(), full_body.begin() + static_cast<ptrdiff_t>(length));
        expect_error_body(truncated, "malformed ServerHello");
    }
    {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0xFE}));
        writer.write_bytes(make_extension(extension_key_share, share_value));
        expect_error_body(dtls13_server_hello_body(0x1301, extensions), "server did not select DTLS 1.3");
    }
    {
        byte_vector extensions;
        byte_writer writer(extensions);
        writer.write_bytes(make_extension(extension_supported_versions, byte_vector{0x03, 0x03}));
        writer.write_bytes(make_extension(extension_key_share, share_value));
        expect_error_body(dtls13_server_hello_body(0x1301, extensions), "server did not select DTLS 1.3");
    }
    expect_error_body(dtls13_server_hello_body(0x1301, make_extensions(byte_vector())), "unsupported server key share");
    expect_error_body(dtls13_server_hello_body(0x1301, make_extensions(byte_vector{0x00, 0x1D})),
                      "unsupported server key share");
    {
        byte_vector bad_group;
        byte_writer writer(bad_group);
        writer.write_be16(0x001E);
        writer.write_be16(0x0020);
        writer.write_bytes(byte_vector(32, 0x44));
        expect_error_body(dtls13_server_hello_body(0x1301, make_extensions(bad_group)), "unsupported server key share");
    }
    {
        byte_vector bad_length;
        byte_writer writer(bad_length);
        writer.write_be16(0x001D);
        writer.write_be16(0x0021);
        writer.write_bytes(byte_vector(32, 0x44));
        expect_error_body(dtls13_server_hello_body(0x1301, make_extensions(bad_length)),
                          "unsupported server key share");
    }
}

TEST(Dtls13ClientResidualTest, HandlesWeirdPlaintextRecordsDuringHandshake) {
    const dtls_client_result result = run_dtls13_client_with(
            function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
            [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                (void) first;
                const byte_vector malformed_ack{0x00, 0x01};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(static_cast<tls_content_type>(dtls13_content_type_ack), 3, 0,
                                                     malformed_ack.view()));
                const byte_vector empty_ack{0x00, 0x00};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(static_cast<tls_content_type>(dtls13_content_type_ack), 3, 1,
                                                     empty_ack.view()));
                const byte_vector tiny{0x01};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(static_cast<tls_content_type>(20), 0, 0, tiny.view()));
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(static_cast<tls_content_type>(23), 0, 0, tiny.view()));
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(static_cast<tls_content_type>(24), 0, 0, tiny.view()));
                const byte_vector truncated_header{22, 0x00, 0x00};
                dtls13_send_to(server, peer, truncated_header);
                const byte_vector skip_short_flag{0x30, 0x01, 0x02};
                dtls13_send_to(server, peer, skip_short_flag);
                const byte_vector skip_length_overrun{0x24, 0x01, 0x00, 0x20};
                dtls13_send_to(server, peer, skip_length_overrun);
                const byte_t short_alert[1] = {2};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(tls_content_type::alert, 0, 0, const_byte_view(short_alert, 1)));
                const byte_t notice[2] = {1, 5};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(tls_content_type::alert, 0, 1, const_byte_view(notice, 2)));
                const byte_t close_alert[2] = {1, static_cast<byte_t>(tls_alert::close_notify)};
                dtls13_send_to(server, peer,
                               dtls13_seal_plaintext(tls_content_type::alert, 0, 2, const_byte_view(close_alert, 2)));
                const byte_vector duplicate_body{0x00, 0x00, 0x00};
                const byte_vector duplicate_message =
                        dtls_serialize_handshake(handshake_certificate, 0, duplicate_body.view());
                const byte_vector duplicate_record =
                        dtls13_seal_plaintext(tls_content_type::handshake, 0, 0, duplicate_message.view());
                byte_vector twice = duplicate_record;
                twice.insert(twice.end(), duplicate_record.begin(), duplicate_record.end());
                dtls13_send_to(server, peer, twice);
                dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
            });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("expected DTLS 1.3 ServerHello"), string::npos) << result.error.data();
}

TEST(Dtls13ClientResidualTest, ConnectFailsWhenSocketCannotSend) {
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    udp_socket socket;
    socket.open(ip_family::inet4);
    const auto bind = ip_address::parse("127.0.0.1", ports(0));
    ASSERT_TRUE(bind.has_value());
    socket.bind(*bind);
    const auto endpoint = socket.local_endpoint();
    ASSERT_TRUE(endpoint.has_value());
    socket.connect(*endpoint);
    const auto handle = socket.native_handle();
    ssl_stream stream(context);
    stream.set_fd(handle);
    EXPECT_EQ(stream.write("x", 1), -1);
    socket.close();
    const bool connected = stream.connect();
    const string error = stream.last_error();
    EXPECT_FALSE(connected);
    EXPECT_NE(error.find("send failed"), string::npos) << error.data();
}

TEST(Dtls13ResumptionResidualTest, SessionCacheEvictionAndSuiteFiltering) {
    {
        ssl_context server_context(ssl_method::dtls_server);
        server_context.set_max_version(tls_version::tls_1_3);
        server_context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(
                server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        server_context.set_session_cache_size(1_B);
        const dtls13_two_sided_outcome first = dtls13_run_two_sided(server_context, nullptr, false);
        EXPECT_TRUE(first.client_ok) << first.client_error.data();
        EXPECT_TRUE(first.server_ok) << first.server_error.data();
        ASSERT_TRUE(first.session != nullptr);
        const dtls13_two_sided_outcome second = dtls13_run_two_sided(server_context, nullptr, false);
        EXPECT_TRUE(second.client_ok) << second.client_error.data();
        EXPECT_TRUE(second.server_ok) << second.server_error.data();
        ASSERT_TRUE(second.session != nullptr);
        const dtls13_two_sided_outcome fallback = dtls13_run_two_sided(server_context, first.session, false);
        EXPECT_TRUE(fallback.client_ok) << fallback.client_error.data();
        EXPECT_TRUE(fallback.server_ok) << fallback.server_error.data();
    }
    {
        ssl_context server_context(ssl_method::dtls_server);
        server_context.set_max_version(tls_version::tls_1_3);
        server_context.set_verify_mode(ssl_verify::none);
        ASSERT_TRUE(
                server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
        const dtls13_two_sided_outcome initial =
                dtls13_run_two_sided(server_context, nullptr, false, "TLS_AES_256_GCM_SHA384");
        EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
        EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
        ASSERT_TRUE(initial.session != nullptr);
        EXPECT_EQ(initial.session->cipher_suite(), tls_cipher_suite::tls_aes_256_gcm_sha384);
        server_context.set_ciphersuites("TLS_AES_128_GCM_SHA256");
        const dtls13_two_sided_outcome fallback = dtls13_run_two_sided(server_context, initial.session, false);
        EXPECT_TRUE(fallback.client_ok) << fallback.client_error.data();
        EXPECT_TRUE(fallback.server_ok) << fallback.server_error.data();
        EXPECT_FALSE(fallback.client_session_reused);
    }
}

TEST(Dtls13ServerResidualTest, HandlesMalformedAndUnknownPskOffers) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x44);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    const auto identity_bytes = [](const byte_vector& ticket) {
        byte_vector identity;
        byte_writer writer(identity);
        writer.write_be16(static_cast<uint16_t>(ticket.size()));
        writer.write_bytes(ticket);
        writer.write_be32(0x00000010U);
        return identity;
    };
    const auto binder_blob = [](const byte_vector& binder) {
        byte_vector blob;
        byte_writer writer(blob);
        writer.write_u8(static_cast<uint8_t>(binder.size()));
        writer.write_bytes(binder);
        return blob;
    };
    const auto wrap_psk = [](const byte_vector& identities, const byte_vector& binders) {
        byte_vector value;
        byte_writer writer(value);
        writer.write_be16(static_cast<uint16_t>(identities.size()));
        writer.write_bytes(identities);
        writer.write_be16(static_cast<uint16_t>(binders.size()));
        writer.write_bytes(binders);
        return value;
    };
    const byte_vector identity = identity_bytes(byte_vector(4, 0x44));
    const byte_vector binder = binder_blob(byte_vector(32, 0xBB));
    byte_vector missing_binders;
    {
        byte_writer writer(missing_binders);
        writer.write_be16(static_cast<uint16_t>(identity.size()));
        writer.write_bytes(identity);
    }
    byte_vector zero_binders = missing_binders;
    {
        byte_writer writer(zero_binders);
        writer.write_be16(0);
    }
    vector<byte_vector> offers;
    offers.push_back(byte_vector());
    offers.push_back(byte_vector{0x00, 0x04, 0x01});
    offers.push_back(missing_binders);
    offers.push_back(zero_binders);
    offers.push_back(wrap_psk(identity, byte_vector{0x05, 0xAA, 0xBB}));
    offers.push_back(wrap_psk(byte_vector{0x00}, binder));
    offers.push_back(wrap_psk(byte_vector{0x00, 0x00}, binder));
    offers.push_back(wrap_psk(identity_bytes(byte_vector()), binder));
    offers.push_back(wrap_psk(identity_bytes(byte_vector(16, 0x44)), binder));
    for (const byte_vector& offer: offers) {
        bool got_hrr = false;
        const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
            dtls13_fake_client client;
            dtls13_fake_client_generate_keys(client);
            byte_vector extensions = dtls13_fake_client_default_extensions(client, byte_vector());
            const byte_vector psk_extension = make_extension(extension_pre_shared_key, offer);
            extensions.insert(extensions.end(), psk_extension.begin(), psk_extension.end());
            const byte_vector body = dtls13_client_hello_body(random, byte_vector(), suites, extensions);
            dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, body);
            byte_vector hrr_body;
            if (dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body) &&
                dtls13_is_hello_retry_body(hrr_body)) {
                got_hrr = true;
            }
            dtls13_fake_client_send_alert(client_socket, 2, 40);
        });
        EXPECT_TRUE(got_hrr);
        EXPECT_FALSE(result.accepted);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(Dtls13ResumptionResidualTest, ServerAcceptsPskOnlyAfterHelloRetryRequest) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const shared_ptr<tls_session> session = initial.session;
    const byte_vector secret(session->secret().begin(), session->secret().end());
    const byte_vector ticket(session->ticket().begin(), session->ticket().end());
    const byte_vector random(32, 0x79);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    bool got_hrr = false;
    const dtls_server_result result = run_dtls13_server_connection(server_context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        client.suite = session->cipher_suite();
        client.psk = secret;
        const byte_vector first_body =
                dtls13_build_psk_client_hello(client, random, byte_vector(), suites, ticket, true);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, first_body);
        byte_vector hrr_body;
        if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
            return;
        }
        if (!dtls13_is_hello_retry_body(hrr_body)) {
            return;
        }
        got_hrr = true;
        byte_vector cookie;
        if (!dtls13_extract_hrr_cookie_body(hrr_body, cookie)) {
            return;
        }
        const byte_vector second_body = dtls13_build_psk_client_hello(client, random, cookie, suites, ticket, false);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, second_body);
        dtls13_fake_client_send_alert(client_socket, 2, 40);
    });
    EXPECT_TRUE(got_hrr);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(Dtls13ResumptionResidualTest, ServerBuffersCraftedEarlyRecordsWhenEarlyDataRejected) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const shared_ptr<tls_session> session = initial.session;
    const byte_vector secret(session->secret().begin(), session->secret().end());
    const byte_vector ticket(session->ticket().begin(), session->ticket().end());
    const byte_vector random(32, 0x7B);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    const dtls_server_result result = run_dtls13_server_connection(server_context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        client.suite = session->cipher_suite();
        client.psk = secret;
        const byte_vector body =
                dtls13_build_psk_client_hello(client, random, byte_vector(), suites, ticket, false, true, 0xFFFFFFFFU);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, body);
        const auto send_raw = [&](const byte_vector& datagram) {
            client_socket.send(
                    memory_view<const char>(reinterpret_cast<const char*>(datagram.data()), datagram.size()));
        };
        send_raw(byte_vector{0x31, 0xAA, 0xBB});
        send_raw(byte_vector{0x21, 0x11, 0x22, 0x33});
        send_raw(byte_vector{0x25, 0x00, 0x00});
        send_raw(byte_vector{0x25, 0x00, 0x00, 0x20});
        send_raw(byte_vector{0x29, 0x00, 0x01, 0xAA, 0xBB});
        send_raw(byte_vector{0x2D, 0x00, 0x01, 0x00, 0x02, 0xAA, 0xBB});
        dtls13_fake_client_send_alert(client_socket, 2, 40);
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(Dtls13ResumptionResidualTest, ServerRejectsExcessivePendingEarlyRecords) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const shared_ptr<tls_session> session = initial.session;
    const byte_vector secret(session->secret().begin(), session->secret().end());
    const byte_vector ticket(session->ticket().begin(), session->ticket().end());
    const byte_vector random(32, 0x7C);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    const dtls_server_result result = run_dtls13_server_connection(server_context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        client.suite = session->cipher_suite();
        client.psk = secret;
        const byte_vector body =
                dtls13_build_psk_client_hello(client, random, byte_vector(), suites, ticket, false, true, 0xFFFFFFFFU);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, body);
        for (size_t index = 0; index <= dtls_max_pending_records; ++index) {
            const byte_vector early_record{0x31, 0xAA, 0xBB};
            client_socket.send(
                    memory_view<const char>(reinterpret_cast<const char*>(early_record.data()), early_record.size()));
        }
    });
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("pending early record limit exceeded"), string::npos) << result.error.data();
}

TEST(Dtls13ServerResidualTest, RejectsHandshakeWhenServerCertificateIsMissing) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    const byte_vector random(32, 0x7A);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    bool got_hrr = false;
    const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        const byte_vector first_extensions = dtls13_fake_client_default_extensions(client, byte_vector());
        const byte_vector first_body = dtls13_client_hello_body(random, byte_vector(), suites, first_extensions);
        dtls13_append_transcript(client.transcript, handshake_client_hello, first_body);
        client.next_message_sequence = 1;
        const byte_vector first_datagram = dtls13_plain_handshake(handshake_client_hello, 0, first_body);
        client_socket.send(
                memory_view<const char>(reinterpret_cast<const char*>(first_datagram.data()), first_datagram.size()));
        byte_vector hrr_body;
        if (!dtls13_fake_client_receive_plain_handshake(client_socket, handshake_server_hello, hrr_body)) {
            return;
        }
        if (!dtls13_is_hello_retry_body(hrr_body)) {
            return;
        }
        got_hrr = true;
        byte_vector cookie;
        if (!dtls13_extract_hrr_cookie_body(hrr_body, cookie) || !dtls13_fake_client_apply_hrr(client, hrr_body)) {
            return;
        }
        const byte_vector second_extensions = dtls13_fake_client_default_extensions(client, cookie);
        const byte_vector second_body = dtls13_client_hello_body(random, cookie, suites, second_extensions);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, second_body);
        dtls13_fake_client_send_alert(client_socket, 2, 40);
    });
    EXPECT_TRUE(got_hrr);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("server certificate is not configured"), string::npos) << result.error.data();
}

TEST(Dtls13ClientResidualTest, ReadsAndWritesFailOnBrokenSocketAfterHandshake) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_alpn_protos({"h2", "http/1.1"});
    ssl_context client_context(ssl_method::dtls_client);
    client_context.set_max_version(tls_version::tls_1_3);
    client_context.set_verify_mode(ssl_verify::none);
    client_context.set_alpn_protos({"h2"});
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
    ssl_stream server_stream(server_context);
    server_stream.set_fd(server_socket.native_handle());
    bool server_ok = false;
    string server_error;
    thread worker([&]() {
        try {
            server_stream.accept();
            server_ok = true;
        } catch (...) {
            server_error = server_stream.last_error();
        }
    });
    ssl_stream client_stream(client_context);
    client_stream.set_fd(client_socket.native_handle());
    const bool connected = client_stream.connect();
    const string client_error = client_stream.last_error();
    worker.join();
    EXPECT_TRUE(connected) << client_error.data();
    EXPECT_TRUE(server_ok) << server_error.data();
    if (connected && server_ok) {
        EXPECT_TRUE(client_stream.session_resumable());
        EXPECT_FALSE(server_stream.session_resumable());
        EXPECT_TRUE(client_stream.peer_certificate().is_valid());
        EXPECT_EQ(client_stream.alpn_negotiated(), string("h2"));
        EXPECT_EQ(server_stream.alpn_negotiated(), string("h2"));
        client_socket.close();
        char buffer[8] = {};
        EXPECT_EQ(client_stream.write("x", 1), -1);
        EXPECT_EQ(client_stream.read(buffer, 1), -1);
    }
    client_stream.close();
    server_stream.close();
}

TEST(Dtls13ClientResidualTest, HandlesZeroLengthDatagramsAndFragmentedClientHello) {
    {
        const dtls_client_result result =
                run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                       [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                           (void) first;
                                           dtls13_send_to(server, peer, byte_vector());
                                           dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                                       });
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
    {
        vector<string> protocols;
        for (int index = 0; index < 100; ++index) {
            protocols.push_back("protocol_" + to_string(index));
        }
        bool got_datagram = false;
        const dtls_client_result result = run_dtls13_client_with(
                [&](ssl_context& context) { context.set_alpn_protos(protocols); }, function<void(ssl_stream&)>(),
                [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                    got_datagram = !first.empty();
                    dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                });
        EXPECT_TRUE(got_datagram);
        EXPECT_FALSE(result.established);
        EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
    }
}

TEST(Dtls13RecordTest, SealHandlesManyContentSizes) {
    const tls_cipher_suite suite = tls_cipher_suite::tls_aes_128_gcm_sha256;
    dtls13_record_layer sender = make_layer(3, suite);
    dtls13_record_layer receiver = make_layer(3, suite);
    const size_t sizes[] = {0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 255, 256, 511, 512, 1023};
    for (const size_t size: sizes) {
        byte_vector payload;
        payload.resize(size);
        for (size_t index = 0; index < size; ++index) {
            payload[index] = static_cast<byte_t>(index + 1);
        }
        const byte_vector record = sender.seal(tls_content_type::application_data, payload.view());
        ASSERT_FALSE(record.empty()) << size;
        size_t consumed = 0;
        tls_content_type type{};
        const optional<byte_vector> opened = open_record(receiver, record, type, consumed);
        ASSERT_TRUE(opened.has_value()) << size;
        EXPECT_EQ(type, tls_content_type::application_data);
        EXPECT_EQ(*opened, payload);
    }
}

TEST(Dtls13ClientResidualTest, AcceptsTwelveByteHandshakeRecordHeader) {
    const dtls_client_result result = run_dtls13_client_with(
            function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
            [](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                (void) first;
                dtls13_send_to(server, peer, dtls13_plain_handshake(handshake_hello_request, 0, byte_vector()));
            });
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("expected DTLS 1.3 ServerHello"), string::npos) << result.error.data();
}

TEST(Dtls13ServerResidualTest, DoesNotEmitEmptyHandshakeFragments) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x44);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    int received = 0;
    const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        const byte_vector extensions = dtls13_fake_client_default_extensions(client, byte_vector());
        const byte_vector hello = dtls13_client_hello_body(random, byte_vector(), suites, extensions);
        dtls13_fake_client_send_plain(client, client_socket, handshake_client_hello, hello);
        client_socket.set_receive_timeout(milliseconds(200));
        byte_vector datagram;
        ip_address from;
        while (dtls13_receive_from(client_socket, datagram, from)) {
            ++received;
        }
        dtls13_fake_client_send_alert(client_socket, 2, 40);
    });
    EXPECT_EQ(received, 1);
    EXPECT_FALSE(result.accepted);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(Dtls13ResumptionResidualTest, SessionCacheSizeOneKeepsStoredTicket) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    server_context.set_session_cache_size(1_B);
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const dtls13_two_sided_outcome resumed = dtls13_run_two_sided(server_context, initial.session, false);
    EXPECT_TRUE(resumed.client_ok) << resumed.client_error.data();
    EXPECT_TRUE(resumed.server_ok) << resumed.server_error.data();
    EXPECT_TRUE(resumed.client_session_reused);
    EXPECT_TRUE(resumed.server_session_reused);
}

TEST(Dtls13ResumptionResidualTest, AcceptsEarlyDataAtExactLimit) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.enable_early_data();
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const dtls13_two_sided_outcome early = dtls13_run_two_sided(server_context, initial.session, true, string(),
                                                                function<void(ssl_stream&, ssl_stream&)>(), 4096);
    EXPECT_TRUE(early.early_sent);
    EXPECT_TRUE(early.client_ok) << early.client_error.data();
    EXPECT_TRUE(early.server_ok) << early.server_error.data();
    EXPECT_TRUE(early.client_early_accepted);
    EXPECT_TRUE(early.server_early_accepted);
}

TEST(Dtls13ResumptionResidualTest, EarlyDataRequiresServerOptIn) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    const dtls13_two_sided_outcome early = dtls13_run_two_sided(server_context, initial.session, true);
    EXPECT_TRUE(early.early_sent);
    EXPECT_TRUE(early.client_ok) << early.client_error.data();
    EXPECT_TRUE(early.server_ok) << early.server_error.data();
    EXPECT_TRUE(early.client_session_reused);
    EXPECT_FALSE(early.client_early_accepted);
    EXPECT_FALSE(early.server_early_accepted);
}

TEST(Dtls13ResumptionResidualTest, ReplayCapacityRejectsNewEarlyDataWithoutEviction) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    server_context.enable_early_data();
    server_context.set_early_data_replay_capacity(1);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome first = dtls13_run_two_sided(server_context, nullptr, false);
    const dtls13_two_sided_outcome second = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(first.client_ok) << first.client_error.data();
    EXPECT_TRUE(first.server_ok) << first.server_error.data();
    EXPECT_TRUE(second.client_ok) << second.client_error.data();
    EXPECT_TRUE(second.server_ok) << second.server_error.data();
    ASSERT_TRUE(first.session != nullptr);
    ASSERT_TRUE(second.session != nullptr);

    const dtls13_two_sided_outcome accepted = dtls13_run_two_sided(server_context, first.session, true);
    EXPECT_TRUE(accepted.client_ok) << accepted.client_error.data();
    EXPECT_TRUE(accepted.server_ok) << accepted.server_error.data();
    EXPECT_TRUE(accepted.client_session_reused);
    EXPECT_TRUE(accepted.client_early_accepted);
    EXPECT_TRUE(accepted.server_early_accepted);

    const dtls13_two_sided_outcome capacity_rejected = dtls13_run_two_sided(server_context, second.session, true);
    EXPECT_TRUE(capacity_rejected.client_ok) << capacity_rejected.client_error.data();
    EXPECT_TRUE(capacity_rejected.server_ok) << capacity_rejected.server_error.data();
    EXPECT_TRUE(capacity_rejected.client_session_reused);
    EXPECT_FALSE(capacity_rejected.client_early_accepted);
    EXPECT_FALSE(capacity_rejected.server_early_accepted);

    server_context.set_early_data_replay_capacity(2);
    const dtls13_two_sided_outcome replay = dtls13_run_two_sided(server_context, first.session, true);
    EXPECT_TRUE(replay.client_ok) << replay.client_error.data();
    EXPECT_TRUE(replay.server_ok) << replay.server_error.data();
    EXPECT_TRUE(replay.client_session_reused);
    EXPECT_FALSE(replay.client_early_accepted);
    EXPECT_FALSE(replay.server_early_accepted);
}

TEST(Dtls13ResumptionResidualTest, DistinctServerContextsDoNotShareTickets) {
    ssl_context first_context(ssl_method::dtls_server);
    first_context.set_max_version(tls_version::tls_1_3);
    first_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(first_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(first_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);

    ssl_context second_context(ssl_method::dtls_server);
    second_context.set_max_version(tls_version::tls_1_3);
    second_context.set_verify_mode(ssl_verify::none);
    second_context.enable_early_data();
    ASSERT_TRUE(second_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome fallback = dtls13_run_two_sided(second_context, initial.session, true);
    EXPECT_TRUE(fallback.client_ok) << fallback.client_error.data();
    EXPECT_TRUE(fallback.server_ok) << fallback.server_error.data();
    EXPECT_FALSE(fallback.client_session_reused);
    EXPECT_FALSE(fallback.client_early_accepted);
    EXPECT_FALSE(fallback.server_early_accepted);
}

TEST(Dtls13ResumptionResidualTest, SessionReuseFlagControlsTicketsAndPsk) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);

    server_context.enable_session_reuse(false);
    const dtls13_two_sided_outcome blocked = dtls13_run_two_sided(server_context, initial.session, false);
    EXPECT_TRUE(blocked.client_ok) << blocked.client_error.data();
    EXPECT_TRUE(blocked.server_ok) << blocked.server_error.data();
    EXPECT_FALSE(blocked.client_session_reused);
    EXPECT_FALSE(blocked.server_session_reused);

    ssl_context disabled_context(ssl_method::dtls_server);
    disabled_context.set_max_version(tls_version::tls_1_3);
    disabled_context.set_verify_mode(ssl_verify::none);
    disabled_context.enable_session_reuse(false);
    ASSERT_TRUE(disabled_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome fresh = dtls13_run_two_sided(disabled_context, nullptr, false);
    EXPECT_TRUE(fresh.client_ok) << fresh.client_error.data();
    EXPECT_TRUE(fresh.server_ok) << fresh.server_error.data();
    EXPECT_TRUE(fresh.session == nullptr);

    ssl_context issuing_context(ssl_method::dtls_server);
    issuing_context.set_max_version(tls_version::tls_1_3);
    issuing_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(issuing_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome ignored_ticket =
            dtls13_run_two_sided(issuing_context, nullptr, false, string(), function<void(ssl_stream&, ssl_stream&)>(),
                                 0, [](ssl_context& context) { context.enable_session_reuse(false); });
    EXPECT_TRUE(ignored_ticket.client_ok) << ignored_ticket.client_error.data();
    EXPECT_TRUE(ignored_ticket.server_ok) << ignored_ticket.server_error.data();
    EXPECT_TRUE(ignored_ticket.session == nullptr);
}

TEST(Dtls13ResumptionResidualTest, ClientSessionReuseFlagStopsPskOffer) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);

    const dtls13_two_sided_outcome no_offer = dtls13_run_two_sided(
            server_context, initial.session, false, string(), function<void(ssl_stream&, ssl_stream&)>(), 0,
            [](ssl_context& context) { context.enable_session_reuse(false); });
    EXPECT_TRUE(no_offer.client_ok) << no_offer.client_error.data();
    EXPECT_TRUE(no_offer.server_ok) << no_offer.server_error.data();
    EXPECT_FALSE(no_offer.client_session_reused);
    EXPECT_FALSE(no_offer.server_session_reused);
}

TEST(Dtls13ResumptionResidualTest, SetTimeoutBoundsTicketLifetime) {
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    server_context.set_timeout(seconds(1));
    ASSERT_TRUE(server_context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    EXPECT_EQ(initial.session->lifetime().count(), 1);
    this_thread::sleep_for(milliseconds(1100));
    const dtls13_two_sided_outcome expired = dtls13_run_two_sided(server_context, initial.session, false);
    EXPECT_TRUE(expired.client_ok) << expired.client_error.data();
    EXPECT_TRUE(expired.server_ok) << expired.server_error.data();
    EXPECT_FALSE(expired.client_session_reused);
    EXPECT_FALSE(expired.server_session_reused);
}

TEST(Dtls13ResumptionResidualTest, PskResumptionFallsBackWhenClientCertificateChanges) {
    const path server_cert_path = resource_path("test-server.crt");
    const path server_key_path = resource_path("test-server.key");
    const path ca_path = resource_path("crypto/ecc-dtls/ca.crt");
    const path rsa_cert_path = resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path rsa_key_path = resource_path("crypto/ecc-dtls/client-rsa.key");
    const path ec_cert_path = resource_path("crypto/ecc-dtls/client-ec.crt");
    const path ec_key_path = resource_path("crypto/ecc-dtls/client-ec.key");
    if (!ca_path.exists() || !rsa_cert_path.exists() || !rsa_key_path.exists() || !ec_cert_path.exists() ||
        !ec_key_path.exists()) {
        GTEST_SKIP() << "client certificate fixtures are missing";
    }
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    server_context.require_client_certificate();
    server_context.set_revocation_policy(ssl_revocation_policy::strict);
    ASSERT_TRUE(server_context.load_certificate(server_cert_path, server_key_path));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    const auto load_rsa_client = [&](ssl_context& context) {
        ASSERT_TRUE(context.load_certificate(rsa_cert_path, rsa_key_path));
    };
    const auto load_ec_client = [&](ssl_context& context) {
        ASSERT_TRUE(context.load_certificate(ec_cert_path, ec_key_path));
    };
    const function<void(ssl_stream&, ssl_stream&)> no_after;

    const dtls13_two_sided_outcome initial =
            dtls13_run_two_sided(server_context, nullptr, false, string(), no_after, 0, load_rsa_client);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    EXPECT_EQ(initial.session->client_certificate_fingerprint().size(), 32u);

    const dtls13_two_sided_outcome resumed =
            dtls13_run_two_sided(server_context, initial.session, false, string(), no_after, 0, load_rsa_client);
    EXPECT_TRUE(resumed.client_ok) << resumed.client_error.data();
    EXPECT_TRUE(resumed.server_ok) << resumed.server_error.data();
    EXPECT_TRUE(resumed.client_session_reused);
    EXPECT_TRUE(resumed.server_session_reused);

    const dtls13_two_sided_outcome wrong_certificate =
            dtls13_run_two_sided(server_context, initial.session, false, string(), no_after, 0, load_ec_client);
    EXPECT_TRUE(wrong_certificate.client_ok) << wrong_certificate.client_error.data();
    EXPECT_TRUE(wrong_certificate.server_ok) << wrong_certificate.server_error.data();
    EXPECT_FALSE(wrong_certificate.client_session_reused);
    EXPECT_FALSE(wrong_certificate.server_session_reused);

    const dtls13_two_sided_outcome missing_certificate = dtls13_run_two_sided(server_context, initial.session, false);
    EXPECT_FALSE(missing_certificate.server_ok);
    EXPECT_NE(missing_certificate.server_error.find("certificate"), string::npos)
            << missing_certificate.server_error.data();
}

TEST(Dtls13ResumptionResidualTest, ResumptionRequiresMatchingCachedVerificationContext) {
    const path trust_path = resource_path("test-server.crt");
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(server_context.load_certificate(trust_path, resource_path("test-server.key")));
    const function<void(ssl_stream&, ssl_stream&)> no_after;
    const auto verify_localhost = [&](ssl_context& context) {
        context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(context.load_verify_locations(trust_path, path()));
        context.set_revocation_policy(ssl_revocation_policy::strict);
    };
    const auto prepare_localhost = [](ssl_stream& stream) { stream.set_peer_identity("localhost"); };
    const dtls13_two_sided_outcome initial = dtls13_run_two_sided(server_context, nullptr, false, string(), no_after, 0,
                                                                  verify_localhost, prepare_localhost);
    EXPECT_TRUE(initial.client_ok) << initial.client_error.data();
    EXPECT_TRUE(initial.server_ok) << initial.server_error.data();
    ASSERT_TRUE(initial.session != nullptr);
    ASSERT_TRUE(initial.session->verification().has_value());

    const byte_vector secret(dtls13_session_psk(initial.session));
    const byte_vector ticket(initial.session->ticket().begin(), initial.session->ticket().end());
    const optional<tls_session> stripped =
            tls_session::create(initial.session->version(), initial.session->cipher_suite(), initial.session->id(),
                                secret.view(), ticket.view(), initial.session->created(), initial.session->lifetime(),
                                initial.session->extended_master_secret(), initial.session->age_add());
    ASSERT_TRUE(stripped.has_value());
    const dtls13_two_sided_outcome no_metadata =
            dtls13_run_two_sided(server_context, make_shared<tls_session>(*stripped), false, string(), no_after, 0,
                                 verify_localhost, prepare_localhost);
    EXPECT_TRUE(no_metadata.client_ok) << no_metadata.client_error.data();
    EXPECT_TRUE(no_metadata.server_ok) << no_metadata.server_error.data();
    EXPECT_FALSE(no_metadata.client_session_reused);

    const auto prepare_ip = [](ssl_stream& stream) { stream.set_peer_identity("127.0.0.1"); };
    const dtls13_two_sided_outcome changed_identity = dtls13_run_two_sided(
            server_context, initial.session, false, string(), no_after, 0, verify_localhost, prepare_ip);
    EXPECT_TRUE(changed_identity.client_ok) << changed_identity.client_error.data();
    EXPECT_TRUE(changed_identity.server_ok) << changed_identity.server_error.data();
    EXPECT_FALSE(changed_identity.client_session_reused);

    const auto verify_required = [&](ssl_context& context) {
        context.set_verify_mode(ssl_verify::peer);
        ASSERT_TRUE(context.load_verify_locations(trust_path, path()));
        context.set_revocation_policy(ssl_revocation_policy::required);
    };
    const dtls13_two_sided_outcome changed_policy = dtls13_run_two_sided(
            server_context, initial.session, false, string(), no_after, 0, verify_required, prepare_localhost);
    EXPECT_TRUE(changed_policy.client_ok) << changed_policy.client_error.data();
    EXPECT_TRUE(changed_policy.server_ok) << changed_policy.server_error.data();
    EXPECT_FALSE(changed_policy.client_session_reused);
}

TEST(Dtls13ResumptionResidualTest, ServerEnforcesClientCertificateRevocation) {
    const path server_cert = resource_path("test-server.crt");
    const path server_key = resource_path("test-server.key");
    const path ca_path = resource_path("crypto/ecc-dtls/ca.crt");
    const path client_cert = resource_path("crypto/ecc-dtls/client-rsa.crt");
    const path client_key = resource_path("crypto/ecc-dtls/client-rsa.key");
    if (!ca_path.exists() || !client_cert.exists() || !client_key.exists()) {
        GTEST_SKIP() << "client certificate fixtures are missing";
    }
    const auto load_client = [&](ssl_context& context) {
        ASSERT_TRUE(context.load_certificate(client_cert, client_key));
    };
    ssl_context server_context(ssl_method::dtls_server);
    server_context.set_max_version(tls_version::tls_1_3);
    server_context.set_verify_mode(ssl_verify::none);
    server_context.require_client_certificate();
    server_context.set_revocation_policy(ssl_revocation_policy::required);
    ASSERT_TRUE(server_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(server_context.load_verify_locations(ca_path, path()));
    const dtls13_two_sided_outcome missing_revocation = dtls13_run_two_sided(
            server_context, nullptr, false, string(), function<void(ssl_stream&, ssl_stream&)>(), 0, load_client);
    EXPECT_FALSE(missing_revocation.server_ok);
    EXPECT_NE(missing_revocation.server_error.find("revocation"), string::npos)
            << missing_revocation.server_error.data();

    const auto load_self_signed_client = [&](ssl_context& context) {
        ASSERT_TRUE(context.load_certificate(server_cert, server_key));
    };
    ssl_context trust_anchor_context(ssl_method::dtls_server);
    trust_anchor_context.set_max_version(tls_version::tls_1_3);
    trust_anchor_context.set_verify_mode(ssl_verify::none);
    trust_anchor_context.require_client_certificate();
    trust_anchor_context.set_revocation_policy(ssl_revocation_policy::required);
    ASSERT_TRUE(trust_anchor_context.load_certificate(server_cert, server_key));
    ASSERT_TRUE(trust_anchor_context.load_verify_locations(server_cert, path()));
    const dtls13_two_sided_outcome trust_anchor =
            dtls13_run_two_sided(trust_anchor_context, nullptr, false, string(),
                                 function<void(ssl_stream&, ssl_stream&)>(), 0, load_self_signed_client);
    EXPECT_TRUE(trust_anchor.client_ok) << trust_anchor.client_error.data();
    EXPECT_TRUE(trust_anchor.server_ok) << trust_anchor.server_error.data();
}

TEST(Dtls13RetransmissionResidualTest, BackoffDoublesAfterFirstRetransmission) {
    int retransmissions = 0;
    const dtls_client_result result =
            run_dtls13_client_with(function<void(ssl_context&)>(), function<void(ssl_stream&)>(),
                                   [&](udp_socket& server, const ip_address& peer, const byte_vector& first) {
                                       (void) first;
                                       const auto start = steady_clock::now_milliseconds();
                                       while (true) {
                                           const auto elapsed = steady_clock::now_milliseconds() - start;
                                           if (elapsed.count() >= 3600) {
                                               break;
                                           }
                                           server.set_receive_timeout(milliseconds(3600 - elapsed.count()));
                                           byte_vector datagram;
                                           ip_address from;
                                           if (!dtls13_receive_from(server, datagram, from)) {
                                               break;
                                           }
                                           ++retransmissions;
                                       }
                                       dtls13_send_to(server, peer, dtls13_plain_alert(2, 40));
                                   });
    EXPECT_GE(retransmissions, 2);
    EXPECT_FALSE(result.established);
    EXPECT_NE(result.error.find("fatal DTLS 1.3 alert"), string::npos) << result.error.data();
}

TEST(Dtls13ClientResidualTest, TreatsZeroFileDescriptorAsValidForConnect) {
    ssl_context context(ssl_method::dtls_client);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ssl_stream stream(context);
    stream.set_fd(0);
    const bool connected = stream.connect();
    const string error = stream.last_error();
    EXPECT_FALSE(connected);
    EXPECT_EQ(error.find("connection is not initialized"), string::npos) << error.data();
    EXPECT_NE(error.find("send failed"), string::npos) << error.data();
    stream.close();
}

TEST(Dtls13ServerResidualTest, CapsPendingAcksAtSixtyFour) {
    ssl_context context(ssl_method::dtls_server);
    context.set_max_version(tls_version::tls_1_3);
    context.set_verify_mode(ssl_verify::none);
    ASSERT_TRUE(context.load_certificate(resource_path("test-server.crt"), resource_path("test-server.key")));
    const byte_vector random(32, 0x55);
    const byte_vector suites{0x13, 0x01, 0x13, 0x02};
    int ack_count = -1;
    const dtls_server_result result = run_dtls13_server_connection(context, [&](udp_socket& client_socket) {
        const byte_vector alert_payload{1, 0};
        for (uint64_t sequence = 1000; sequence < 1065; ++sequence) {
            const byte_vector record =
                    dtls13_seal_plaintext(tls_content_type::alert, 0, sequence, alert_payload.view());
            client_socket.send(memory_view<const char>(reinterpret_cast<const char*>(record.data()), record.size()));
        }
        dtls13_fake_client client;
        dtls13_fake_client_generate_keys(client);
        if (!dtls13_fake_client_begin_with_hrr(client, client_socket, random, suites)) {
            return;
        }
        if (!dtls13_fake_client_receive_server_flight(client, client_socket, false)) {
            return;
        }
        dtls13_fake_client_send_finished(client, client_socket);
        client_socket.set_receive_timeout(milliseconds(1000));
        for (int attempt = 0; attempt < 16 && ack_count < 0; ++attempt) {
            byte_vector buffer(65535);
            ssize_t received = 0;
            try {
                received =
                        client_socket.receive(memory_view<char>(reinterpret_cast<char*>(buffer.data()), buffer.size()));
            } catch (...) {
                break;
            }
            if (received <= 0) {
                break;
            }
            const byte_vector datagram(buffer.begin(), buffer.begin() + received);
            if (datagram.empty() || datagram[0] != static_cast<byte_t>(dtls13_content_type_ack)) {
                continue;
            }
            size_t consumed = 0;
            tls_content_type type{};
            uint16_t epoch = 0;
            uint64_t sequence = 0;
            byte_vector payload;
            if (!dtls13_open_plaintext(datagram.view(), consumed, type, epoch, sequence, payload)) {
                continue;
            }
            const optional<vector<dtls13_record_number>> numbers = dtls13_record_layer::parse_ack(payload.view());
            if (numbers) {
                ack_count = static_cast<int>(numbers->size());
            }
        }
    });
    EXPECT_TRUE(result.accepted) << result.error.data();
    EXPECT_EQ(ack_count, 64);
}
