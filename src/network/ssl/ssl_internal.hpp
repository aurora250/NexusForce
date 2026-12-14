#ifndef NEFORCE_SRC_NETWORK_SSL_SSL_INTERNAL_HPP__
#define NEFORCE_SRC_NETWORK_SSL_SSL_INTERNAL_HPP__
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/network/ssl/tls/tls_types.hpp>
#include "tls_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

constexpr uint16_t tls12_version = 0x0303;
constexpr uint16_t tls13_version = 0x0304;
constexpr uint16_t dtls10_version = 0xFEFF;
constexpr uint16_t dtls13_version = 0xFEFC;

constexpr uint8_t handshake_hello_request = 0;
constexpr uint8_t handshake_client_hello = 1;
constexpr uint8_t handshake_server_hello = 2;
constexpr uint8_t handshake_hello_verify_request = 3;
constexpr uint8_t handshake_new_session_ticket = 4;
constexpr uint8_t handshake_encrypted_extensions = 8;
constexpr uint8_t handshake_certificate = 11;
constexpr uint8_t handshake_server_key_exchange = 12;
constexpr uint8_t handshake_certificate_request = 13;
constexpr uint8_t handshake_server_hello_done = 14;
constexpr uint8_t handshake_certificate_verify = 15;
constexpr uint8_t handshake_client_key_exchange = 16;
constexpr uint8_t handshake_finished = 20;
constexpr uint8_t handshake_key_update = 24;
constexpr uint8_t handshake_message_hash = 254;

constexpr uint16_t extension_server_name = 0x0000;
constexpr uint16_t extension_supported_groups = 0x000A;
constexpr uint16_t extension_ec_point_formats = 0x000B;
constexpr uint16_t extension_signature_algorithms = 0x000D;
constexpr uint16_t extension_alpn = 0x0010;
constexpr uint16_t extension_extended_master_secret = 0x0017;
constexpr uint16_t extension_session_ticket = 0x0023;
constexpr uint16_t extension_pre_shared_key = 0x0029;
constexpr uint16_t extension_early_data = 0x002A;
constexpr uint16_t extension_supported_versions = 0x002B;
constexpr uint16_t extension_cookie = 0x002C;
constexpr uint16_t extension_psk_key_exchange_modes = 0x002D;
constexpr uint16_t extension_certificate_authorities = 0x002F;
constexpr uint16_t extension_oid_filters = 0x0032;
constexpr uint16_t extension_key_share = 0x0033;
constexpr uint16_t extension_renegotiation_info = 0xFF01;

constexpr size_t max_record_size = 18432;
constexpr auto max_handshake_buffer = 4_MB;
constexpr size_t dtls_datagram_buffer_size = 65535;
constexpr uint32_t max_ticket_lifetime = 604800;
constexpr milliseconds ticket_age_window = 60000;

constexpr byte_t hello_retry_random[32] = {0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C,
                                           0x02, 0x1E, 0x65, 0xB8, 0x91, 0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB,
                                           0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};

inline int64_t now_seconds() { return system_clock::to_seconds(system_clock::now()).count(); }

inline int64_t steady_milliseconds() noexcept {
    return time_cast<milliseconds>(steady_clock::now().since_epoch()).count();
}

inline void random_fill(byte_vector& out, const size_t size) {
    out.resize(size);
    size_t offset = 0;
    while (offset < size) {
        const uint64_t value = secret::next_uint64();
        for (size_t index = 0; index < 8 && offset < size; ++index, ++offset) {
            out[offset] = static_cast<byte_t>((value >> (8 * index)) & 0xFFU);
        }
    }
}

inline bool contains_string(const vector<string>& values, const string& candidate) {
    for (const string& value: values) {
        if (value == candidate) {
            return true;
        }
    }
    return false;
}

inline byte_vector make_extension(const uint16_t type, const const_byte_view data) {
    byte_vector out;
    byte_writer writer(out);
    writer.write_be16(type);
    writer.write_be16(static_cast<uint16_t>(data.size()));
    writer.write_bytes(data);
    return out;
}

inline byte_vector make_extension(const uint16_t type, const byte_vector& data) {
    return make_extension(type, data.view());
}

inline bool find_extension(const const_byte_view extensions, const uint16_t type, const_byte_view& value) {
    byte_reader reader(extensions);
    while (!reader.exhausted()) {
        const optional<uint16_t> current = reader.read_be16();
        const optional<uint16_t> length = reader.read_be16();
        if (!current || !length) {
            return false;
        }
        const optional<const_byte_view> data = reader.read_bytes(*length);
        if (!data) {
            return false;
        }
        if (*current == type) {
            value = *data;
            return true;
        }
    }
    return false;
}

inline bool has_extension(const const_byte_view extensions, const uint16_t type) {
    const_byte_view value{};
    return find_extension(extensions, type, value);
}

// RFC 4492 5.1.2: a TLS client that reads ec_point_formats from the ServerHello must
// find uncompressed(0) in the list; otherwise it aborts with illegal_parameter.
inline bool ec_point_formats_allow_uncompressed(const const_byte_view value) {
    if (value.size() < 2) {
        return false;
    }
    const size_t count = value[0];
    if (count == 0 || count + 1 != value.size()) {
        return false;
    }
    for (size_t index = 0; index < count; ++index) {
        if (value[1 + index] == 0) {
            return true;
        }
    }
    return false;
}

constexpr tls_cipher_suite dtls_suites[] = {
        tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256,
        tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384, tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384};

inline bool is_dtls_suite(const tls_cipher_suite suite) noexcept {
    for (const tls_cipher_suite candidate: dtls_suites) {
        if (candidate == suite) {
            return true;
        }
    }
    return false;
}

inline bool contains_suite(const vector<tls_cipher_suite>& suites, const tls_cipher_suite suite) {
    for (const tls_cipher_suite candidate: suites) {
        if (candidate == suite) {
            return true;
        }
    }
    return false;
}

inline tls_hash hash_for_suite(const tls_cipher_suite suite) noexcept {
    return suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ||
                           suite == tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384 ||
                           suite == tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384
                   ? tls_hash::sha384
                   : tls_hash::sha256;
}

inline optional<signature_algorithm> signature_from_code(const uint16_t code) noexcept {
    switch (code) {
        case 0x0401:
            return signature_algorithm::rsa_pkcs1_sha256;
        case 0x0501:
            return signature_algorithm::rsa_pkcs1_sha384;
        case 0x0601:
            return signature_algorithm::rsa_pkcs1_sha512;
        case 0x0403:
            return signature_algorithm::ecdsa_secp256r1_sha256;
        case 0x0503:
            return signature_algorithm::ecdsa_secp384r1_sha384;
        case 0x0603:
            return signature_algorithm::ecdsa_secp521r1_sha512;
        case 0x0804:
            return signature_algorithm::rsa_pss_rsae_sha256;
        case 0x0805:
            return signature_algorithm::rsa_pss_rsae_sha384;
        case 0x0806:
            return signature_algorithm::rsa_pss_rsae_sha512;
        case 0x0807:
            return signature_algorithm::ed25519;
        default:
            return none;
    }
}

inline uint16_t preferred_signature_code(const private_key& key) {
    switch (key.type()) {
        case public_key::algorithm::rsa:
            return 0x0804;
        case public_key::algorithm::ec: {
            const optional<ec_public_key> ec = key.corresponding_public_key().as_ec();
            if (ec && ec->curve() == ec_curve::secp384r1) {
                return 0x0503;
            }
            return 0x0403;
        }
        case public_key::algorithm::ed25519:
            return 0x0807;
    }
    return 0x0403;
}

inline uint16_t preferred_tls12_signature_code(const private_key& key) {
    switch (key.type()) {
        case public_key::algorithm::rsa:
            return 0x0401;
        case public_key::algorithm::ec: {
            const optional<ec_public_key> ec = key.corresponding_public_key().as_ec();
            if (ec && ec->curve() == ec_curve::secp384r1) {
                return 0x0503;
            }
            return 0x0403;
        }
        case public_key::algorithm::ed25519:
            return 0x0807;
    }
    return 0x0403;
}

inline byte_vector make_certificate12(const vector<x509_cert>& chain) {
    byte_vector list;
    byte_writer list_writer(list);
    for (const x509_cert& certificate: chain) {
        const byte_vector der = certificate.der();
        list_writer.write_be24(static_cast<uint32_t>(der.size()));
        list_writer.write_bytes(der);
    }
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be24(static_cast<uint32_t>(list.size()));
    body_writer.write_bytes(list);
    return body;
}

inline byte_vector make_certificate13(const const_byte_view context, const vector<x509_cert>& chain) {
    byte_vector list;
    byte_writer list_writer(list);
    for (const x509_cert& certificate: chain) {
        const byte_vector der = certificate.der();
        list_writer.write_be24(static_cast<uint32_t>(der.size()));
        list_writer.write_bytes(der);
        list_writer.write_be16(0);
    }
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_u8(static_cast<uint8_t>(context.size()));
    body_writer.write_bytes(context);
    body_writer.write_be24(static_cast<uint32_t>(list.size()));
    body_writer.write_bytes(list);
    return body;
}

inline byte_vector make_certificate_verify_content(const string_view role, const const_byte_view transcript_hash) {
    static constexpr string_view prefix = "TLS 1.3, ";
    static constexpr string_view suffix = " CertificateVerify";
    byte_vector content(64, 0x20);
    content.insert(content.end(), prefix.data(), prefix.data() + prefix.size());
    content.insert(content.end(), role.data(), role.data() + role.size());
    content.insert(content.end(), suffix.data(), suffix.data() + suffix.size());
    content.push_back(0);
    content.insert(content.end(), transcript_hash.begin(), transcript_hash.end());
    return content;
}

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_NETWORK_SSL_SSL_INTERNAL_HPP__
