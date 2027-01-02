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

NEFORCE_INLINE17 constexpr uint16_t tls12_version = 0x0303;
NEFORCE_INLINE17 constexpr uint16_t tls13_version = 0x0304;
NEFORCE_INLINE17 constexpr uint16_t dtls10_version = 0xFEFF;
NEFORCE_INLINE17 constexpr uint16_t dtls13_version = 0xFEFC;

NEFORCE_INLINE17 constexpr uint8_t handshake_hello_request = 0;
NEFORCE_INLINE17 constexpr uint8_t handshake_client_hello = 1;
NEFORCE_INLINE17 constexpr uint8_t handshake_server_hello = 2;
NEFORCE_INLINE17 constexpr uint8_t handshake_hello_verify_request = 3;
NEFORCE_INLINE17 constexpr uint8_t handshake_new_session_ticket = 4;
NEFORCE_INLINE17 constexpr uint8_t handshake_encrypted_extensions = 8;
NEFORCE_INLINE17 constexpr uint8_t handshake_certificate = 11;
NEFORCE_INLINE17 constexpr uint8_t handshake_server_key_exchange = 12;
NEFORCE_INLINE17 constexpr uint8_t handshake_certificate_request = 13;
NEFORCE_INLINE17 constexpr uint8_t handshake_server_hello_done = 14;
NEFORCE_INLINE17 constexpr uint8_t handshake_certificate_verify = 15;
NEFORCE_INLINE17 constexpr uint8_t handshake_client_key_exchange = 16;
NEFORCE_INLINE17 constexpr uint8_t handshake_finished = 20;
NEFORCE_INLINE17 constexpr uint8_t handshake_key_update = 24;
NEFORCE_INLINE17 constexpr uint8_t handshake_certificate_status = 22;
NEFORCE_INLINE17 constexpr uint8_t handshake_message_hash = 254;

NEFORCE_INLINE17 constexpr uint16_t extension_server_name = 0x0000;
NEFORCE_INLINE17 constexpr uint16_t extension_status_request = 0x0005;
NEFORCE_INLINE17 constexpr uint16_t extension_supported_groups = 0x000A;
NEFORCE_INLINE17 constexpr uint16_t extension_ec_point_formats = 0x000B;
NEFORCE_INLINE17 constexpr uint16_t extension_signature_algorithms = 0x000D;
NEFORCE_INLINE17 constexpr uint16_t extension_alpn = 0x0010;
NEFORCE_INLINE17 constexpr uint16_t extension_encrypt_then_mac = 0x0016;
NEFORCE_INLINE17 constexpr uint16_t extension_extended_master_secret = 0x0017;
NEFORCE_INLINE17 constexpr uint16_t extension_compress_certificate = 0x001B;
NEFORCE_INLINE17 constexpr uint16_t extension_padding = 0x0021;
NEFORCE_INLINE17 constexpr uint16_t extension_session_ticket = 0x0023;
NEFORCE_INLINE17 constexpr uint16_t extension_pre_shared_key = 0x0029;
NEFORCE_INLINE17 constexpr uint16_t extension_early_data = 0x002A;
NEFORCE_INLINE17 constexpr uint16_t extension_supported_versions = 0x002B;
NEFORCE_INLINE17 constexpr uint16_t extension_cookie = 0x002C;
NEFORCE_INLINE17 constexpr uint16_t extension_psk_key_exchange_modes = 0x002D;
NEFORCE_INLINE17 constexpr uint16_t extension_certificate_authorities = 0x002F;
NEFORCE_INLINE17 constexpr uint16_t extension_oid_filters = 0x0030;
NEFORCE_INLINE17 constexpr uint16_t extension_signature_algorithms_cert = 0x0032;
NEFORCE_INLINE17 constexpr uint16_t extension_key_share = 0x0033;
NEFORCE_INLINE17 constexpr uint16_t extension_renegotiation_info = 0xFF01;

NEFORCE_INLINE17 constexpr size_t max_record_size = 18432;
NEFORCE_INLINE17 constexpr auto max_handshake_buffer = 4_MB;
NEFORCE_INLINE17 constexpr size_t dtls_datagram_buffer_size = 65535;
NEFORCE_INLINE17 constexpr size_t dtls_max_pending_records = 64;
NEFORCE_INLINE17 constexpr auto dtls_max_pending_buffer = 256_KB;

#ifdef NEFORCE_PLATFORM_BSD_LIKE
// FreeBSD and macOS default net.inet.udp.maxdgram is 9216; keep sealed application records below it.
NEFORCE_INLINE17 constexpr auto dtls_max_application_record_size = 8_KB;
#else
NEFORCE_INLINE17 constexpr auto dtls_max_application_record_size = 16_KB;
#endif

NEFORCE_INLINE17 constexpr seconds max_ticket_lifetime = 604800;
NEFORCE_INLINE17 constexpr milliseconds ticket_age_window = 60000;

NEFORCE_INLINE17 constexpr byte_t hello_retry_random[32] = {
        0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11, 0xBE, 0x1D, 0x8C, 0x02, 0x1E, 0x65, 0xB8, 0x91,
        0xC2, 0xA2, 0x11, 0x16, 0x7A, 0xBB, 0x8C, 0x5E, 0x07, 0x9E, 0x09, 0xE2, 0xC8, 0xA8, 0x33, 0x9C};

NEFORCE_INLINE17 constexpr byte_t tls12_downgrade_sentinel[8] = {0x44, 0x4F, 0x57, 0x4E, 0x47, 0x52, 0x44, 0x01};

inline bool is_valid_sni_hostname(const string_view hostname) noexcept {
    if (hostname.empty() || hostname.size() > 255) {
        return false;
    }
    size_t length = hostname.size();
    if (hostname[length - 1] == '.') {
        --length;
        if (length == 0) {
            return false;
        }
    }
    size_t label_start = 0;
    size_t label_count = 0;
    for (size_t index = 0; index <= length; ++index) {
        if (index == length || hostname[index] == '.') {
            const size_t label_length = index - label_start;
            if (label_length == 0 || label_length > 63) {
                return false;
            }
            if (hostname[label_start] == '-' || hostname[index - 1] == '-') {
                return false;
            }
            ++label_count;
            label_start = index + 1;
            continue;
        }
        const char chr = hostname[index];
        const bool digit = is_digit(chr);
        const bool lower = chr >= 'a' && chr <= 'z';
        const bool upper = chr >= 'A' && chr <= 'Z';
        if (!digit && !lower && !upper && chr != '-') {
            return false;
        }
    }
    if (label_count == 4) {
        bool numeric = true;
        size_t start = 0;
        for (size_t index = 0; index <= length && numeric; ++index) {
            if (index == length || hostname[index] == '.') {
                for (size_t position = start; position < index; ++position) {
                    if (!is_digit(hostname[position])) {
                        numeric = false;
                        break;
                    }
                }
                start = index + 1;
            }
        }
        if (numeric) {
            return false;
        }
    }
    return true;
}

inline bool parse_sni_server_name_list(const const_byte_view extension, string& hostname, bool& host_name_present) {
    host_name_present = false;
    if (extension.size() < 2) {
        return false;
    }
    const size_t list_length = (static_cast<size_t>(extension[0]) << 8) | extension[1];
    if (list_length == 0 || list_length != extension.size() - 2) {
        return false;
    }
    size_t offset = 2;
    while (offset < extension.size()) {
        if (offset + 3 > extension.size()) {
            return false;
        }
        const uint8_t name_type = extension[offset];
        const size_t name_length = (static_cast<size_t>(extension[offset + 1]) << 8) | extension[offset + 2];
        offset += 3;
        if (offset + name_length > extension.size()) {
            return false;
        }
        const const_byte_view name(extension.data() + offset, name_length);
        offset += name_length;
        if (name_type == 0) {
            if (host_name_present || name.empty()) {
                return false;
            }
            const string candidate(reinterpret_cast<const char*>(name.data()), name.size());
            if (!is_valid_sni_hostname(candidate.view())) {
                return false;
            }
            hostname = candidate;
            host_name_present = true;
        }
    }
    return true;
}

inline bool parse_alpn_selection(const const_byte_view value, string& selected) {
    if (value.size() < 3) {
        return false;
    }
    const size_t list_length = (static_cast<size_t>(value[0]) << 8) | value[1];
    if (list_length < 2 || list_length != value.size() - 2) {
        return false;
    }
    const size_t protocol_length = value[2];
    if (protocol_length == 0 || protocol_length + 1 != list_length) {
        return false;
    }
    selected.assign(reinterpret_cast<const char*>(value.data() + 3), protocol_length);
    return true;
}

inline bool validate_certificate_authorities(const const_byte_view value) noexcept {
    if (value.size() < 2) {
        return false;
    }
    const size_t authorities_length = (static_cast<size_t>(value[0]) << 8) | value[1];
    if (authorities_length < 3 || value.size() != 2 + authorities_length) {
        return false;
    }
    size_t offset = 2;
    while (offset < value.size()) {
        if (offset + 2 > value.size()) {
            return false;
        }
        const size_t name_length = (static_cast<size_t>(value[offset]) << 8) | value[offset + 1];
        offset += 2;
        if (name_length == 0 || offset + name_length > value.size()) {
            return false;
        }
        offset += name_length;
    }
    return offset == value.size();
}

inline bool validate_oid_filters(const const_byte_view value) noexcept {
    if (value.size() < 2) {
        return false;
    }
    const size_t filters_length = (static_cast<size_t>(value[0]) << 8) | value[1];
    if (value.size() != 2 + filters_length) {
        return false;
    }
    size_t offset = 2;
    while (offset < value.size()) {
        const size_t oid_length = value[offset++];
        if (oid_length == 0 || offset + oid_length > value.size()) {
            return false;
        }
        offset += oid_length;
        if (offset + 2 > value.size()) {
            return false;
        }
        const size_t values_length = (static_cast<size_t>(value[offset]) << 8) | value[offset + 1];
        offset += 2;
        if (offset + values_length > value.size()) {
            return false;
        }
        offset += values_length;
    }
    return offset == value.size();
}

inline void apply_tls12_downgrade_sentinel(byte_vector& random) noexcept {
    if (random.size() < sizeof(tls12_downgrade_sentinel)) {
        return;
    }
    const size_t offset = random.size() - sizeof(tls12_downgrade_sentinel);
    for (size_t index = 0; index < sizeof(tls12_downgrade_sentinel); ++index) {
        random[offset + index] = tls12_downgrade_sentinel[index];
    }
}

inline bool has_tls12_downgrade_sentinel(const const_byte_view random) noexcept {
    if (random.size() < sizeof(tls12_downgrade_sentinel)) {
        return false;
    }
    const size_t offset = random.size() - sizeof(tls12_downgrade_sentinel);
    for (size_t index = 0; index < sizeof(tls12_downgrade_sentinel); ++index) {
        if (random[offset + index] != tls12_downgrade_sentinel[index]) {
            return false;
        }
    }
    return true;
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

// RFC 7685 3: the padding extension_data field may be empty but every byte must be zero.
inline bool padding_extension_is_valid(const const_byte_view value) noexcept {
    for (size_t index = 0; index < value.size(); ++index) {
        if (value[index] != 0) {
            return false;
        }
    }
    return true;
}

NEFORCE_INLINE17 constexpr tls_cipher_suite dtls_suites[] = {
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

inline bool parse_signature_algorithms_extension(const const_byte_view value, vector<uint16_t>& schemes) {
    schemes.clear();
    if (value.size() < 2) {
        return false;
    }
    const size_t length = (static_cast<size_t>(value[0]) << 8) | value[1];
    if (length == 0 || (length % 2) != 0 || length != value.size() - 2) {
        return false;
    }
    for (size_t offset = 2; offset < value.size(); offset += 2) {
        const auto code = static_cast<uint16_t>((value[offset] << 8) | value[offset + 1]);
        for (const uint16_t existing: schemes) {
            if (existing == code) {
                return false;
            }
        }
        schemes.push_back(code);
    }
    return true;
}

inline bool signature_scheme_matches_key(const private_key& key, const uint16_t scheme, const bool tls13) {
    switch (key.type()) {
        case public_key::algorithm::rsa:
            if (scheme == 0x0804 || scheme == 0x0805 || scheme == 0x0806) {
                return true;
            }
            return !tls13 && (scheme == 0x0401 || scheme == 0x0501 || scheme == 0x0601);
        case public_key::algorithm::ec: {
            const optional<ec_public_key> ec = key.corresponding_public_key().as_ec();
            if (!ec) {
                return false;
            }
            switch (ec->curve()) {
                case ec_curve::secp256r1:
                    return scheme == 0x0403;
                case ec_curve::secp384r1:
                    return scheme == 0x0503;
                case ec_curve::secp521r1:
                    return scheme == 0x0603;
            }
            return false;
        }
        case public_key::algorithm::ed25519:
            return scheme == 0x0807;
    }
    return false;
}

inline bool certificate_chain_supports_signature_schemes(const vector<x509_cert>& chain,
                                                         const vector<uint16_t>& schemes) {
    if (chain.empty() || schemes.empty()) {
        return false;
    }
    for (const x509_cert& certificate: chain) {
        const optional<signature_algorithm> algorithm = certificate.certificate_signature_algorithm();
        if (!algorithm) {
            return false;
        }
        const auto code = static_cast<uint16_t>(*algorithm);
        bool matched = false;
        for (const uint16_t allowed: schemes) {
            if (allowed == code) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            return false;
        }
    }
    return true;
}

inline bool contains_signature_scheme(const vector<uint16_t>& schemes, const uint16_t scheme) {
    for (const uint16_t candidate: schemes) {
        if (candidate == scheme) {
            return true;
        }
    }
    return false;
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

inline byte_vector make_certificate13(const const_byte_view context, const vector<x509_cert>& chain,
                                      const vector<byte_vector>& certificate_extensions) {
    byte_vector list;
    byte_writer list_writer(list);
    for (size_t index = 0; index < chain.size(); ++index) {
        const x509_cert& certificate = chain[index];
        const byte_vector der = certificate.der();
        list_writer.write_be24(static_cast<uint32_t>(der.size()));
        list_writer.write_bytes(der);
        const byte_vector empty_extensions;
        const byte_vector& entry_extensions =
                index < certificate_extensions.size() ? certificate_extensions[index] : empty_extensions;
        list_writer.write_be16(static_cast<uint16_t>(entry_extensions.size()));
        list_writer.write_bytes(entry_extensions);
    }
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_u8(static_cast<uint8_t>(context.size()));
    body_writer.write_bytes(context);
    body_writer.write_be24(static_cast<uint32_t>(list.size()));
    body_writer.write_bytes(list);
    return body;
}

inline byte_vector make_certificate13(const const_byte_view context, const vector<x509_cert>& chain) {
    return make_certificate13(context, chain, vector<byte_vector>());
}

NEFORCE_INLINE17 constexpr uint8_t status_type_ocsp = 1;

inline byte_vector make_status_request_extension_data() {
    constexpr byte_t data[5] = {status_type_ocsp, 0, 0, 0, 0};
    return byte_vector(data, sizeof(data));
}

inline bool parse_status_request_client_extension(const const_byte_view value, bool& requested) {
    requested = false;
    byte_reader reader(value);
    const optional<uint8_t> status_type = reader.read_u8();
    if (!status_type) {
        return false;
    }
    const optional<uint16_t> responder_ids_length = reader.read_be16();
    if (!responder_ids_length || !reader.skip(*responder_ids_length)) {
        return false;
    }
    const optional<uint16_t> request_extensions_length = reader.read_be16();
    if (!request_extensions_length || !reader.skip(*request_extensions_length) || !reader.exhausted()) {
        return false;
    }
    requested = *status_type == status_type_ocsp;
    return true;
}

inline byte_vector make_certificate_status_body(const const_byte_view response) {
    byte_vector body;
    byte_writer writer(body);
    writer.write_u8(status_type_ocsp);
    writer.write_be24(static_cast<uint32_t>(response.size()));
    writer.write_bytes(response);
    return body;
}

inline bool parse_certificate_status(const const_byte_view body, const_byte_view& response) {
    byte_reader reader(body);
    const optional<uint8_t> status_type = reader.read_u8();
    if (!status_type || *status_type != status_type_ocsp) {
        return false;
    }
    const optional<uint32_t> response_length = reader.read_be24();
    if (!response_length || *response_length == 0) {
        return false;
    }
    const optional<const_byte_view> payload = reader.read_bytes(*response_length);
    if (!payload || !reader.exhausted()) {
        return false;
    }
    response = *payload;
    return true;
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
