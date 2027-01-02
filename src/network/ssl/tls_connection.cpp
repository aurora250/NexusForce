#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/utility/byte_size.hpp>
#include <NeForce/network/socket_base.hpp>
#include <NeForce/network/ssl/sni_manager.hpp>
#include "ssl_session_helpers.hpp"
#include "ssl_internal.hpp"
#include "tls_connection.hpp"
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <winsock2.h>
#else
#    include <poll.h>
#    include <sys/select.h>
#    include <sys/socket.h>
#    include <cerrno>
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    using inner::apply_tls12_downgrade_sentinel;
    using inner::certificate_chain_supports_signature_schemes;
    using inner::contains_signature_scheme;
    using inner::contains_string;
    using inner::contains_suite;
    using inner::ec_point_formats_allow_uncompressed;
    using inner::extension_alpn;
    using inner::extension_certificate_authorities;
    using inner::extension_compress_certificate;
    using inner::extension_cookie;
    using inner::extension_early_data;
    using inner::extension_ec_point_formats;
    using inner::extension_encrypt_then_mac;
    using inner::extension_key_share;
    using inner::extension_oid_filters;
    using inner::extension_padding;
    using inner::extension_pre_shared_key;
    using inner::extension_psk_key_exchange_modes;
    using inner::extension_renegotiation_info;
    using inner::extension_server_name;
    using inner::extension_signature_algorithms;
    using inner::extension_signature_algorithms_cert;
    using inner::extension_status_request;
    using inner::extension_supported_groups;
    using inner::extension_supported_versions;
    using inner::find_extension;
    using inner::handshake_certificate;
    using inner::handshake_certificate_request;
    using inner::handshake_certificate_status;
    using inner::handshake_certificate_verify;
    using inner::handshake_client_hello;
    using inner::handshake_client_key_exchange;
    using inner::handshake_encrypted_extensions;
    using inner::handshake_finished;
    using inner::handshake_key_update;
    using inner::handshake_message_hash;
    using inner::handshake_new_session_ticket;
    using inner::handshake_server_hello;
    using inner::handshake_server_hello_done;
    using inner::handshake_server_key_exchange;
    using inner::has_tls12_downgrade_sentinel;
    using inner::hash_for_suite;
    using inner::hello_retry_random;
    using inner::make_certificate12;
    using inner::make_certificate13;
    using inner::make_certificate_status_body;
    using inner::make_certificate_verify_content;
    using inner::make_extension;
    using inner::make_status_request_extension_data;
    using inner::max_handshake_buffer;
    using inner::max_record_size;
    using inner::max_ticket_lifetime;
    using inner::padding_extension_is_valid;
    using inner::parse_alpn_selection;
    using inner::parse_certificate_status;
    using inner::parse_signature_algorithms_extension;
    using inner::parse_sni_server_name_list;
    using inner::parse_status_request_client_extension;
    using inner::random_fill;
    using inner::signature_from_code;
    using inner::signature_scheme_matches_key;
    using inner::ticket_age_window;
    using inner::tls12_version;
    using inner::tls13_version;
    using inner::validate_certificate_authorities;
    using inner::validate_oid_filters;

    byte_vector make_handshake_header(const byte_t type, const size_t body_size) {
        byte_vector out;
        byte_writer writer(out);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body_size));
        return out;
    }

    byte_vector make_handshake(const byte_t type, const byte_vector& body) {
        byte_vector out = make_handshake_header(type, body.size());
        out.insert(out.end(), body);
        return out;
    }

    bool locate_extension(const const_byte_view extensions, const uint16_t type, size_t& offset, size_t& length) {
        size_t position = 0;
        while (position + 4 <= extensions.size()) {
            const auto current = static_cast<uint16_t>((extensions[position] << 8) | extensions[position + 1]);
            const auto size = static_cast<uint16_t>((extensions[position + 2] << 8) | extensions[position + 3]);
            position += 4;
            if (position + size > extensions.size()) {
                return false;
            }
            if (current == type) {
                offset = position;
                length = size;
                return true;
            }
            position += size;
        }
        return false;
    }

    byte_vector make_message_hash(const byte_vector& digest) {
        byte_vector message;
        byte_writer writer(message);
        writer.write_u8(handshake_message_hash);
        writer.write_be24(static_cast<uint32_t>(digest.size()));
        writer.write_bytes(digest);
        return message;
    }

    vector<byte_vector> peer_chain_to_der(const vector<x509_cert>& chain) {
        vector<byte_vector> encoded;
        encoded.reserve(chain.size());
        for (const x509_cert& certificate: chain) {
            if (!certificate.is_valid()) {
                return {};
            }
            byte_vector der = certificate.der();
            if (der.empty()) {
                return {};
            }
            encoded.push_back(move(der));
        }
        return encoded;
    }

    bool parse_peer_chain_der(const vector<byte_vector>& encoded, vector<x509_cert>& chain) {
        vector<x509_cert> parsed;
        parsed.reserve(encoded.size());
        for (const byte_vector& der: encoded) {
            const optional<x509_cert> certificate = x509_cert::parse(const_byte_view(der.data(), der.size()));
            if (!certificate) {
                return false;
            }
            parsed.push_back(*certificate);
        }
        chain = move(parsed);
        return true;
    }

    tls_session attach_peer_certificates(tls_session session, const vector<x509_cert>& chain) {
        if (!session.is_valid() || chain.empty()) {
            return session;
        }
        const vector<byte_vector> encoded = peer_chain_to_der(chain);
        if (encoded.empty()) {
            return tls_session();
        }
        return session.with_peer_certificates(encoded);
    }

    bool ocsp_response_targets_certificate(const ocsp_response& response, const x509_cert& certificate,
                                           const vector<x509_cert>& chain, const bool issuer_in_chain,
                                           const x509_store& trust_store) {
        for (const x509_cert& issuer: chain) {
            if (response.find_status(certificate, issuer)) {
                return true;
            }
        }
        const vector<x509_cert> embedded = response.certificates();
        for (const x509_cert& issuer: embedded) {
            if (response.find_status(certificate, issuer)) {
                return true;
            }
        }
        if (issuer_in_chain) {
            return false;
        }
        // The issuer can be a trust anchor omitted from the peer chain.
        // Resolve the actual trusted issuer so the OCSP CertID (including issuerKeyHash) is verified against it.
        const optional<x509_cert> trusted_issuer = trust_store.find_issuer(certificate);
        return trusted_issuer.has_value() && response.find_status(certificate, *trusted_issuer);
    }

    struct stapled_ocsp_verification {
        bool ok{true};
        uint8_t alert{0};
        string message;
    };

    stapled_ocsp_verification verify_stapled_ocsp(const x509_store& trust_store, const vector<x509_cert>& chain,
                                                  const vector<ocsp_response>& responses, const string_view hostname,
                                                  const size_t max_depth, const bool require_stapled,
                                                  const bool require_proof) {
        stapled_ocsp_verification outcome;
        bool present = false;
        for (const ocsp_response& response: responses) {
            if (response.is_valid()) {
                present = true;
                break;
            }
        }
        if (!present && require_stapled) {
            outcome.ok = false;
            outcome.alert = static_cast<uint8_t>(tls_alert::bad_certificate_status_response);
            outcome.message = "server did not provide the required OCSP stapling response";
            return outcome;
        }
        for (size_t index = 0; index < responses.size(); ++index) {
            const ocsp_response& response = responses[index];
            if (!response.is_valid()) {
                continue;
            }
            if (index >= chain.size()) {
                outcome.ok = false;
                outcome.alert = static_cast<uint8_t>(tls_alert::bad_certificate_status_response);
                outcome.message = "server OCSP stapling response does not match the peer certificate chain";
                return outcome;
            }
            const x509_cert& certificate = chain[index];
            bool issuer_in_chain = false;
            for (const x509_cert& candidate: chain) {
                if (candidate.subject().equals(certificate.issuer()) && certificate.verify_signature(candidate)) {
                    issuer_in_chain = true;
                    break;
                }
            }
            if (!ocsp_response_targets_certificate(response, certificate, chain, issuer_in_chain, trust_store)) {
                outcome.ok = false;
                outcome.alert = static_cast<uint8_t>(tls_alert::bad_certificate_status_response);
                outcome.message = "server OCSP stapling response does not match the peer certificate chain";
                return outcome;
            }
        }
        x509_store store = trust_store;
        for (const ocsp_response& response: responses) {
            if (response.is_valid()) {
                store.add_ocsp_response(response);
            }
        }
        if (require_proof) {
            store.set_revocation_mode(x509_revocation_mode::require);
        } else if (present) {
            store.set_revocation_mode(x509_revocation_mode::strict);
        }
        const x509_verify_result verified = store.verify(chain, hostname, max_depth, x509_purpose::server_auth);
        if (verified) {
            return outcome;
        }
        outcome.ok = false;
        if (verified.error == x509_verify_error::revoked) {
            outcome.alert = static_cast<uint8_t>(tls_alert::certificate_revoked);
            outcome.message = "server certificate has been revoked by the OCSP responder";
        } else {
            outcome.alert = static_cast<uint8_t>(tls_alert::bad_certificate_status_response);
            outcome.message = "server OCSP stapling response verification failed";
            if (!verified.message.empty()) {
                outcome.message += ": ";
                outcome.message += verified.message;
            }
        }
        return outcome;
    }

    bool is_hello_retry_request(const byte_vector& server_hello) noexcept {
        if (server_hello.size() < 2 + sizeof(hello_retry_random)) {
            return false;
        }
        for (size_t index = 0; index < sizeof(hello_retry_random); ++index) {
            if (server_hello[2 + index] != hello_retry_random[index]) {
                return false;
            }
        }
        return true;
    }

    bool is_supported_record_version(const byte_t major, const byte_t minor) noexcept {
        return major == 0x03 && minor <= 0x04;
    }

    bool is_supported_record_type(const byte_t type) noexcept {
        return type == static_cast<byte_t>(tls_content_type::change_cipher_spec) ||
               type == static_cast<byte_t>(tls_content_type::alert) ||
               type == static_cast<byte_t>(tls_content_type::handshake) ||
               type == static_cast<byte_t>(tls_content_type::application_data);
    }

    bool is_ecc_cipher_suite(const uint16_t suite) noexcept {
        return (suite >= 0xC001 && suite <= 0xC0FF) || (suite >= 0xCCA8 && suite <= 0xCCAD) ||
               (suite >= 0x1301 && suite <= 0x1305);
    }

    bool client_offers_ecc_suite(const const_byte_view suites) noexcept {
        for (size_t offset = 0; offset + 1 < suites.size(); offset += 2) {
            const auto suite = static_cast<uint16_t>((suites[offset] << 8) | suites[offset + 1]);
            if (is_ecc_cipher_suite(suite)) {
                return true;
            }
        }
        return false;
    }

    bool supported_groups_include_ecc_group(const vector<tls_extension>& extensions) {
        const_byte_view groups{};
        if (!tls_find_extension(extensions, extension_supported_groups, groups) || groups.size() < 2) {
            return false;
        }
        const size_t length = (static_cast<size_t>(groups[0]) << 8) | groups[1];
        if (length + 2 != groups.size() || (length % 2) != 0) {
            return false;
        }
        for (size_t offset = 2; offset + 1 < groups.size(); offset += 2) {
            const auto group = static_cast<uint16_t>((groups[offset] << 8) | groups[offset + 1]);
            if (group >= 0x0017 && group <= 0x001E) {
                return true;
            }
        }
        return false;
    }

    bool parse_extensions_strict(const const_byte_view extensions, vector<tls_extension>& parsed) {
        const optional<vector<tls_extension>> result = tls_parse_extensions(extensions);
        if (!result) {
            return false;
        }
        parsed = *result;
        return true;
    }

    bool extension_types_allowed(const vector<tls_extension>& extensions, const uint16_t* allowed, const size_t count) {
        for (const tls_extension& extension: extensions) {
            bool permitted = false;
            for (size_t index = 0; index < count; ++index) {
                if (allowed[index] == extension.type) {
                    permitted = true;
                    break;
                }
            }
            if (!permitted) {
                return false;
            }
        }
        return true;
    }


    struct client_hello_fields {
        uint16_t legacy_version{0};
        byte_vector random;
        byte_vector session_id;
        byte_vector suites;
        byte_vector compression;
        byte_vector extensions;
    };

    bool parse_client_hello_fields(const const_byte_view body, client_hello_fields& fields) {
        byte_reader input(body);
        const optional<uint16_t> legacy_version = input.read_be16();
        const optional<const_byte_view> random = input.read_bytes(32);
        const optional<uint8_t> session_length = input.read_u8();
        if (!legacy_version || !random || !session_length) {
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
        if (!extensions || !input.exhausted()) {
            return false;
        }
        fields.legacy_version = *legacy_version;
        fields.random.assign(*random);
        fields.session_id.assign(*session);
        fields.suites.assign(*suites);
        fields.compression.assign(*compression);
        fields.extensions.assign(*extensions);
        return true;
    }

    byte_vector make_hello_retry_request(const const_byte_view session_id, const tls_cipher_suite suite,
                                         const const_byte_view cookie) {
        byte_vector extensions;
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(tls13_version);
            const byte_vector ext = make_extension(extension_supported_versions, data);
            extensions.insert(extensions.end(), ext);
        }
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(0x001d);
            const byte_vector ext = make_extension(extension_key_share, data);
            extensions.insert(extensions.end(), ext);
        }
        {
            const byte_vector data(cookie);
            const byte_vector ext = make_extension(extension_cookie, data);
            extensions.insert(extensions.end(), ext);
        }
        byte_vector body;
        byte_writer body_writer(body);
        body_writer.write_be16(tls12_version);
        body.insert(body.end(), hello_retry_random);
        body_writer.write_u8(static_cast<uint8_t>(session_id.size()));
        body_writer.write_bytes(session_id);
        body_writer.write_be16(static_cast<uint16_t>(suite));
        body_writer.write_u8(0);
        body_writer.write_be16(static_cast<uint16_t>(extensions.size()));
        body_writer.write_bytes(extensions);
        return body;
    }

    enum class key_share_status {
        absent,
        usable,
        unsupported
    };

    key_share_status read_x25519_key_share(const vector<tls_extension>& extensions, const_byte_view& peer_public) {
        const_byte_view key_share{};
        if (!tls_find_extension(extensions, extension_key_share, key_share)) {
            return key_share_status::absent;
        }
        byte_reader share(key_share);
        const optional<uint16_t> shares_length = share.read_be16();
        if (!shares_length) {
            return key_share_status::unsupported;
        }
        const optional<const_byte_view> shares = share.read_bytes(*shares_length);
        if (!shares || !share.exhausted()) {
            return key_share_status::unsupported;
        }
        byte_reader entries(*shares);
        while (!entries.exhausted()) {
            const optional<uint16_t> group = entries.read_be16();
            const optional<uint16_t> length = entries.read_be16();
            if (!group || !length) {
                return key_share_status::unsupported;
            }
            const optional<const_byte_view> value = entries.read_bytes(*length);
            if (!value) {
                return key_share_status::unsupported;
            }
            if (*group == 0x001d && value->size() == 32) {
                peer_public = *value;
                return key_share_status::usable;
            }
        }
        return key_share_status::unsupported;
    }

    bool supported_groups_include_x25519(const vector<tls_extension>& extensions) {
        const_byte_view groups{};
        if (!tls_find_extension(extensions, extension_supported_groups, groups) || groups.size() < 2) {
            return false;
        }
        const auto length = static_cast<uint16_t>((groups[0] << 8) | groups[1]);
        if (static_cast<size_t>(length) + 2 != groups.size() || (length % 2) != 0) {
            return false;
        }
        for (size_t offset = 2; offset + 1 < groups.size(); offset += 2) {
            if (static_cast<uint16_t>((groups[offset] << 8) | groups[offset + 1]) == 0x001d) {
                return true;
            }
        }
        return false;
    }

    bool extension_value_equal(const vector<tls_extension>& lhs, const vector<tls_extension>& rhs,
                               const uint16_t type) {
        const_byte_view left{};
        const_byte_view right{};
        const bool has_left = tls_find_extension(lhs, type, left);
        const bool has_right = tls_find_extension(rhs, type, right);
        if (has_left != has_right) {
            return false;
        }
        if (!has_left) {
            return true;
        }
        return left.size() == right.size() &&
               (left.empty() || memory_compare(left.data(), right.data(), left.size()) == 0);
    }

    bool client_hello_consistent(const client_hello_fields& first, const client_hello_fields& second,
                                 const vector<tls_extension>& first_extensions,
                                 const vector<tls_extension>& second_extensions) {
        const auto same = [](const byte_vector& lhs, const byte_vector& rhs) {
            return lhs.size() == rhs.size() && (lhs.empty() || memory_compare(lhs.data(), rhs.data(), lhs.size()) == 0);
        };
        return first.legacy_version == second.legacy_version && same(first.random, second.random) &&
               same(first.session_id, second.session_id) && same(first.suites, second.suites) &&
               same(first.compression, second.compression) &&
               extension_value_equal(first_extensions, second_extensions, extension_server_name) &&
               extension_value_equal(first_extensions, second_extensions, extension_alpn) &&
               extension_value_equal(first_extensions, second_extensions, extension_supported_versions) &&
               extension_value_equal(first_extensions, second_extensions, extension_signature_algorithms) &&
               extension_value_equal(first_extensions, second_extensions, extension_signature_algorithms_cert);
    }

    uint8_t classify_failure_alert(const string_view message) noexcept {
        const auto alert = [](const tls_alert value) { return static_cast<uint8_t>(value); };
        if (message.contains("record too large")) {
            return alert(tls_alert::record_overflow);
        }
        if (message.contains("client certificate is required") || message.contains("client certificate is missing") ||
            message.contains("server certificate missing") || message.contains("certificate list is empty") ||
            message.contains("certificate is required")) {
            return alert(tls_alert::certificate_required);
        }
        if (message.contains("certificate verification failed") ||
            message.contains("failed to parse peer certificate") ||
            message.contains("failed to parse client certificate") ||
            message.contains("certificate signature failure")) {
            return alert(tls_alert::bad_certificate);
        }
        if (message.contains("CertificateVerify signature verification failed") ||
            message.contains("Finished verification failed") || message.contains("record authentication failed") ||
            message.contains("failed to seal handshake record") ||
            message.contains("failed to seal post-handshake record")) {
            return alert(tls_alert::decrypt_error);
        }
        if (message.contains("unrequested extension") || message.contains("contains an unrequested") ||
            message.contains("certificate entry extension")) {
            return alert(tls_alert::unsupported_extension);
        }
        if (message.contains("unexpected handshake message") ||
            message.contains("unexpected client handshake message") || message.contains("unexpected record type") ||
            message.contains("unexpected post-handshake message") || message.contains("unexpected plaintext record") ||
            message.contains("CertificateVerify before Certificate") || message.contains("expected ")) {
            return alert(tls_alert::unexpected_message);
        }
        if (message.contains("malformed") || message.contains("invalid") || message.contains("empty ") ||
            message.contains("limit exceeded") || message.contains("too long") || message.contains("too many") ||
            message.contains("not offer") || message.contains("unoffered") || message.contains("mismatch") ||
            message.contains("missing ") || message.contains("unsupported") || message.contains("no common") ||
            message.contains("does not include uncompressed") || message.contains("selected TLS 1.2 while") ||
            message.contains("downgrade") || message.contains("binder") || message.contains("early_data") ||
            message.contains("legacy_session_id") || message.contains("without") || message.contains("required")) {
            return alert(tls_alert::illegal_parameter);
        }
        return alert(tls_alert::handshake_failure);
    }
} // namespace


ssl_context::tls_connection::tls_connection(shared_ptr<tls_context_config> config, const native_fd_type fd) :
config_(move(config)),
fd_(fd) {}

void ssl_context::tls_connection::reset(shared_ptr<tls_context_config> config, const native_fd_type fd) {
    config_ = move(config);
    fd_ = fd;
    established_ = false;
    peer_verified_ = false;
    encrypted_read_ = false;
    close_notify_received_ = false;
    close_notify_sent_ = false;
    extended_master_secret_ = false;
    ccs_count_ = 0;
    version_ = tls_version::tls_1_3;
    suite_ = tls_cipher_suite::tls_aes_128_gcm_sha256;
    sni_hostname_.clear();
    peer_identity_.clear();
    io_deadline_.reset();
    io_running_ = nullptr;
    selected_credentials_.reset();
    sni_manager_ = nullptr;
    alpn_.clear();
    requested_chain_.clear();
    client_cert_signature_algorithms_.clear();
    client_cert_fingerprint_.clear();
    resumed_client_cert_fingerprint_.clear();
    prefetched_type_ = 0;
    is_server_ = false;
    transcript_.clear();
    handshake_buffer_.clear();
    has_prefetched_ = false;
    handshake_message_seen_ = false;
    prefetched_message_.clear();
    peer_chain_.clear();
    peer_ocsp_responses_.clear();
    ocsp_requested_ = false;
    session_.reset();
    session_reused_ = false;
    last_error_.clear();
    pre_shared_key_.clear();
    psk_accepted_ = false;
    offered_session_id_.clear();
    negotiated_session_id_.clear();
    master_secret_.clear();
    resumption_master_secret_.clear();
    exporter_master_secret_.clear();
    client_random_.clear();
    server_random_.clear();
    read_app_secret_.clear();
    write_app_secret_.clear();
    client_cert_context_.clear();
    client_cert_requested_ = false;
    client_certificate_sent_ = false;
    read_buffer_.clear();
    read_layer_.reset();
    write_layer_.reset();
    failure_alert_ = static_cast<uint8_t>(tls_alert::handshake_failure);
    offered_suites_.clear();
    offered_tls13_ = false;
    selected_server_credential_ = nullptr;
    client_signature_algorithms_.clear();
    client_signature_algorithms_cert_.clear();
    client_signature_algorithms_present_ = false;
    client_signature_algorithms_cert_present_ = false;
}

bool ssl_context::tls_connection::fail(const string_view message, const uint8_t alert) {
    if (last_error_.empty()) {
        last_error_ = message;
        failure_alert_ = alert != 0 ? alert : classify_failure_alert(message);
    }
    return false;
}

vector<tls_cipher_suite> ssl_context::tls_connection::tls12_client_suites() const {
    vector<tls_cipher_suite> suites;
    if (config_ != nullptr) {
        for (const tls_cipher_suite candidate: config_->suites) {
            const tls_cipher_traits traits = cipher_traits(candidate);
            if (traits.version != tls_version::tls_1_2 || traits.key_length == 0 || contains_suite(suites, candidate)) {
                continue;
            }
            suites.push_back(candidate);
        }
    }
    if (suites.empty()) {
        suites.push_back(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384);
        suites.push_back(tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384);
        suites.push_back(tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256);
        suites.push_back(tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256);
    }
    return suites;
}

vector<tls_cipher_suite> ssl_context::tls_connection::tls12_server_suites(const private_key& key) const {
    const bool rsa = key.type() == public_key::algorithm::rsa;
    vector<tls_cipher_suite> suites;
    if (config_ != nullptr) {
        for (const tls_cipher_suite candidate: config_->suites) {
            const tls_cipher_traits traits = cipher_traits(candidate);
            if (traits.version != tls_version::tls_1_2 || traits.key_length == 0 || contains_suite(suites, candidate)) {
                continue;
            }
            const bool candidate_rsa = candidate == tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256 ||
                                       candidate == tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384 ||
                                       candidate == tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256;
            if (rsa != candidate_rsa) {
                continue;
            }
            suites.push_back(candidate);
        }
    }
    if (suites.empty()) {
        suites.push_back(rsa ? tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256
                             : tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256);
        suites.push_back(rsa ? tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384
                             : tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384);
        suites.push_back(rsa ? tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256
                             : tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256);
    }
    return suites;
}

bool ssl_context::tls_connection::is_valid() const noexcept { return config_ != nullptr && fd_ != invalid_socket; }

bool ssl_context::tls_connection::is_established() const noexcept { return established_; }

const string& ssl_context::tls_connection::last_error() const noexcept { return last_error_; }

void* ssl_context::tls_connection::native_handle() noexcept { return this; }

void ssl_context::tls_connection::set_sni_hostname(const string& hostname) { sni_hostname_ = hostname; }

void ssl_context::tls_connection::set_peer_identity(const string& identity) { peer_identity_ = identity; }

const string& ssl_context::tls_connection::verification_identity() const noexcept {
    if (!peer_identity_.empty()) {
        return peer_identity_;
    }
    if (!sni_hostname_.empty()) {
        return sni_hostname_;
    }
    return config_ ? config_->sni : peer_identity_;
}

byte_vector ssl_context::tls_connection::current_client_certificate_fingerprint() const {
    if (config_ == nullptr || config_->certificate_chain.empty() || !config_->certificate_key.is_valid()) {
        return {};
    }
    const byte_vector der = config_->certificate_chain.front().der();
    if (der.empty()) {
        return {};
    }
    return SHA256::hash(der.view());
}

tls_session ssl_context::tls_connection::attach_session_metadata(tls_session session) const {
    if (!session.is_valid() || config_ == nullptr) {
        return session;
    }
    return inner::attach_session_verification(session, verification_identity().view(), config_->verify_peer,
                                              config_->verify_depth, config_->revocation_policy, config_->ocsp_stapling,
                                              config_->require_ocsp_stapling);
}

bool ssl_context::tls_connection::cached_session_usable() const {
    if (config_ == nullptr || !config_->session_reuse || session_ == nullptr || !session_->resumable()) {
        return false;
    }
    const string& identity = verification_identity();
    if (config_->verify_peer && identity.empty()) {
        return false;
    }
    if (!inner::session_verification_usable(*session_, identity.view(), config_->verify_peer, config_->verify_depth,
                                            config_->revocation_policy, config_->ocsp_stapling,
                                            config_->require_ocsp_stapling, config_->trust_store)) {
        return false;
    }
    if (!session_->client_certificate_fingerprint().empty()) {
        const byte_vector current = current_client_certificate_fingerprint();
        if (current.size() != session_->client_certificate_fingerprint().size() ||
            !constant_time_equal(current.view(), session_->client_certificate_fingerprint())) {
            return false;
        }
    }
    return true;
}

bool ssl_context::tls_connection::verify_server_certificate() {
    if (config_ == nullptr || peer_chain_.empty()) {
        return fail("server certificate is missing", static_cast<uint8_t>(tls_alert::bad_certificate));
    }
    const string& identity = verification_identity();
    if (config_->verify_peer && identity.empty()) {
        return fail("server certificate identity is required", static_cast<uint8_t>(tls_alert::bad_certificate));
    }
    const bool require_stapled =
            config_->require_ocsp_stapling || inner::certificate_requires_ocsp_stapling(peer_chain_.front());
    const bool require_revocation = config_->revocation_policy == ssl_revocation_policy::required;
    if (config_->ocsp_stapling || require_stapled) {
        const stapled_ocsp_verification ocsp =
                verify_stapled_ocsp(config_->trust_store, peer_chain_, peer_ocsp_responses_, identity.view(),
                                    config_->verify_depth, require_stapled, require_revocation);
        if (!ocsp.ok) {
            return fail(ocsp.message.view(), ocsp.alert);
        }
    } else {
        const x509_verify_result verified = config_->trust_store.verify(
                peer_chain_, identity.view(), config_->verify_depth, x509_purpose::server_auth);
        if (!verified) {
            if (verified.error == x509_verify_error::revoked) {
                return fail("server certificate has been revoked",
                            static_cast<uint8_t>(tls_alert::certificate_revoked));
            }
            if (verified.message.find("revocation") != string::npos) {
                return fail("server certificate revocation verification failed",
                            static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
            }
            return fail("server certificate verification failed", static_cast<uint8_t>(tls_alert::bad_certificate));
        }
    }
    if (require_stapled) {
        const inner::revocation_result revocation = inner::evaluate_leaf_revocation(
                peer_chain_.front(), peer_chain_, config_->trust_store, config_->crls,
                config_->trust_store_ocsp_responses, peer_ocsp_responses_, false, true, system_clock::now());
        if (revocation.verdict == inner::revocation_verdict::revoked) {
            return fail(revocation.message.view(), static_cast<uint8_t>(tls_alert::certificate_revoked));
        }
        if (revocation.verdict != inner::revocation_verdict::good) {
            return fail(revocation.message.view(), static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
        }
    }
    return true;
}

bool ssl_context::tls_connection::validate_server_ocsp_responses() const {
    const vector<x509_cert>& chain = server_certificate_chain();
    const vector<byte_vector>& responses = server_ocsp_responses();
    if (chain.empty()) {
        return true;
    }
    if (inner::certificate_requires_ocsp_stapling(chain.front()) && (responses.empty() || responses[0].empty())) {
        return false;
    }
    for (size_t index = 0; index < responses.size(); ++index) {
        if (responses[index].empty()) {
            continue;
        }
        if (index >= chain.size()) {
            return false;
        }
        const optional<ocsp_response> response =
                ocsp_response::parse(const_byte_view(responses[index].data(), responses[index].size()));
        if (!response) {
            return false;
        }
        bool revoked = false;
        if (!inner::validate_ocsp_response_for_certificate(*response, chain[index], chain, config_->trust_store,
                                                           system_clock::now(), revoked)) {
            return false;
        }
    }
    return true;
}

void ssl_context::tls_connection::set_io_deadline(optional<steady_clock::time_point> deadline,
                                                  const atomic<bool>* running) {
    io_deadline_ = move(deadline);
    io_running_ = running;
}

void ssl_context::tls_connection::select_server_credentials() {
    if (sni_manager_ != nullptr) {
        const auto selected = sni_manager_->share_context(sni_hostname_);
        if (selected) {
            selected_credentials_ = selected->config_;
        }
    }
}

const ssl_context::tls_context_config& ssl_context::tls_connection::server_credentials() const noexcept {
    return selected_credentials_ ? *selected_credentials_ : *config_;
}

const vector<x509_cert>& ssl_context::tls_connection::server_certificate_chain() const noexcept {
    if (selected_server_credential_ != nullptr) {
        return selected_server_credential_->certificate_chain;
    }
    return server_credentials().certificate_chain;
}

const private_key& ssl_context::tls_connection::server_certificate_key() const noexcept {
    if (selected_server_credential_ != nullptr) {
        return selected_server_credential_->certificate_key;
    }
    return server_credentials().certificate_key;
}

const vector<byte_vector>& ssl_context::tls_connection::server_ocsp_responses() const noexcept {
    if (selected_server_credential_ != nullptr) {
        return selected_server_credential_->ocsp_responses;
    }
    return server_credentials().ocsp_responses;
}

bool ssl_context::tls_connection::parse_client_signature_algorithms(const vector<tls_extension>& extensions) {
    client_signature_algorithms_.clear();
    client_signature_algorithms_cert_.clear();
    client_signature_algorithms_present_ = false;
    client_signature_algorithms_cert_present_ = false;
    const_byte_view values{};
    if (tls_find_extension(extensions, extension_signature_algorithms, values)) {
        if (!parse_signature_algorithms_extension(values, client_signature_algorithms_)) {
            return fail("malformed signature_algorithms extension", static_cast<uint8_t>(tls_alert::decode_error));
        }
        client_signature_algorithms_present_ = true;
    }
    const_byte_view cert_values{};
    if (tls_find_extension(extensions, extension_signature_algorithms_cert, cert_values)) {
        if (!parse_signature_algorithms_extension(cert_values, client_signature_algorithms_cert_)) {
            return fail("malformed signature_algorithms_cert extension", static_cast<uint8_t>(tls_alert::decode_error));
        }
        client_signature_algorithms_cert_present_ = true;
    }
    return true;
}


bool ssl_context::tls_connection::validate_client_hello_extensions(const vector<tls_extension>& extensions) {
    const_byte_view padding{};
    if (tls_find_extension(extensions, extension_padding, padding) && !padding_extension_is_valid(padding)) {
        return fail("padding extension contains non-zero bytes", static_cast<uint8_t>(tls_alert::illegal_parameter));
    }
    const_byte_view point_formats{};
    if (tls_find_extension(extensions, extension_ec_point_formats, point_formats) &&
        !ec_point_formats_allow_uncompressed(point_formats)) {
        return fail("client ec_point_formats does not include uncompressed",
                    static_cast<uint8_t>(tls_alert::illegal_parameter));
    }
    return true;
}

bool ssl_context::tls_connection::select_server_certificate(const bool tls13) {
    selected_server_credential_ = nullptr;
    if (!client_signature_algorithms_present_ && !client_signature_algorithms_cert_present_) {
        return true;
    }
    const tls_context_config& base = server_credentials();
    const vector<uint16_t>& certificate_schemes = client_signature_algorithms_cert_present_
                                                          ? client_signature_algorithms_cert_
                                                          : client_signature_algorithms_;
    const auto compatible = [&](const vector<x509_cert>& chain, const private_key& key) {
        if (chain.empty() || !key.is_valid()) {
            return false;
        }
        if (client_signature_algorithms_present_) {
            bool key_compatible = false;
            for (const uint16_t scheme: client_signature_algorithms_) {
                if (signature_scheme_matches_key(key, scheme, tls13)) {
                    key_compatible = true;
                    break;
                }
            }
            if (!key_compatible) {
                return false;
            }
        }
        return certificate_chain_supports_signature_schemes(chain, certificate_schemes);
    };
    if (compatible(base.certificate_chain, base.certificate_key)) {
        return true;
    }
    for (const tls_context_config::credential& credential: base.additional_certificates) {
        if (compatible(credential.certificate_chain, credential.certificate_key)) {
            selected_server_credential_ = &credential;
            return true;
        }
    }
    return false;
}

bool ssl_context::tls_connection::select_server_signature_scheme(const bool tls13, uint16_t& scheme_code,
                                                                 signature_algorithm& algorithm) const {
    const private_key& key = server_certificate_key();
    if (!key.is_valid()) {
        return false;
    }
    uint16_t candidates[6]{};
    size_t count = 0;
    switch (key.type()) {
        case public_key::algorithm::rsa:
            if (tls13) {
                candidates[count++] = 0x0804;
                candidates[count++] = 0x0805;
                candidates[count++] = 0x0806;
            } else {
                candidates[count++] = 0x0401;
                candidates[count++] = 0x0501;
                candidates[count++] = 0x0601;
                candidates[count++] = 0x0804;
                candidates[count++] = 0x0805;
                candidates[count++] = 0x0806;
            }
            break;
        case public_key::algorithm::ec: {
            const optional<ec_public_key> ec = key.corresponding_public_key().as_ec();
            if (!ec) {
                return false;
            }
            switch (ec->curve()) {
                case ec_curve::secp256r1:
                    candidates[count++] = 0x0403;
                    break;
                case ec_curve::secp384r1:
                    candidates[count++] = 0x0503;
                    break;
                case ec_curve::secp521r1:
                    candidates[count++] = 0x0603;
                    break;
            }
            break;
        }
        case public_key::algorithm::ed25519:
            candidates[count++] = 0x0807;
            break;
    }
    if (count == 0) {
        return false;
    }
    uint16_t selected = 0;
    if (client_signature_algorithms_present_) {
        for (size_t index = 0; index < count; ++index) {
            if (contains_signature_scheme(client_signature_algorithms_, candidates[index])) {
                selected = candidates[index];
                break;
            }
        }
        if (selected == 0) {
            return false;
        }
    } else {
        selected = candidates[0];
    }
    const optional<signature_algorithm> parsed = signature_from_code(selected);
    if (!parsed) {
        return false;
    }
    scheme_code = selected;
    algorithm = *parsed;
    return true;
}

bool ssl_context::tls_connection::wait_io(const bool writing) {
    for (;;) {
        auto wait = milliseconds(30000);
        if (io_deadline_) {
            const auto now = steady_clock::now();
            if (now >= *io_deadline_) {
                return false;
            }
            wait = time_cast<milliseconds>(*io_deadline_ - now) + milliseconds(1);
        }
        if (io_running_ != nullptr && !io_running_->load()) {
            return false;
        }
        const auto cap = io_running_ != nullptr ? 100 : 30000;
        const auto ticks = wait.count() > cap ? cap : wait.count();
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::WSAPOLLFD item{};
        item.fd = static_cast<::SOCKET>(fd_);
        item.events = writing ? POLLWRNORM : POLLRDNORM;
        const auto ready = ::WSAPoll(&item, 1, static_cast<int>(ticks));
#else
        ::pollfd item{};
        item.fd = fd_;
        item.events = writing ? POLLOUT : POLLIN;
        const auto ready = ::poll(&item, 1, static_cast<int>(ticks));
#endif
        if (ready != 0 || io_running_ == nullptr) {
            return ready > 0;
        }
    }
}

bool ssl_context::tls_connection::read_exact(void* buffer, const size_t size) {
    size_t received = 0;
    while (received < size) {
        if ((io_running_ != nullptr && !io_running_->load()) ||
            (io_deadline_ && steady_clock::now() >= *io_deadline_)) {
            return fail("read timeout");
        }
        const auto result = ::recv(fd_, static_cast<char*>(buffer) + received, static_cast<int>(size - received), 0);
        if (result > 0) {
            received += static_cast<size_t>(result);
            continue;
        }
        if (result == 0) {
            return fail("connection closed");
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (socket_exception::is_would_block(::WSAGetLastError())) {
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
#endif
            if (!wait_io(false)) {
                return fail("read timeout");
            }
            continue;
        }
        return fail("recv failed");
    }
    return true;
}

bool ssl_context::tls_connection::write_all(const void* buffer, const size_t size) {
    size_t sent = 0;
    while (sent < size) {
        if ((io_running_ != nullptr && !io_running_->load()) ||
            (io_deadline_ && steady_clock::now() >= *io_deadline_)) {
            return fail("write timeout");
        }
#ifdef NEFORCE_PLATFORM_LINUX
        constexpr int send_flags = MSG_NOSIGNAL;
#else
        constexpr int send_flags = 0;
#endif
        const auto result = ::send(static_cast<native_socket_type>(fd_), static_cast<const char*>(buffer) + sent,
                                   static_cast<int>(size - sent), send_flags);
        if (result > 0) {
            sent += static_cast<size_t>(result);
            continue;
        }
        if (result == 0) {
            return fail("send failed");
        }
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (socket_exception::is_would_block(::WSAGetLastError())) {
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
#endif
            if (!wait_io(true)) {
                return fail("write timeout");
            }
            continue;
        }
        return fail("send failed");
    }
    return true;
}

bool ssl_context::tls_connection::read_record(tls_content_type& type, byte_vector& payload) {
    byte_t header[5]{};
    if (!read_exact(header, 5)) {
        return false;
    }
    if (!is_supported_record_version(header[1], header[2])) {
        return fail("unsupported TLS record version", static_cast<uint8_t>(tls_alert::protocol_version));
    }
    if (!is_supported_record_type(header[0])) {
        return fail("unexpected record type", static_cast<uint8_t>(tls_alert::unexpected_message));
    }
    const auto length = static_cast<uint16_t>((header[3] << 8) | header[4]);
    if (length > max_record_size) {
        return fail("record too large");
    }
    payload.resize(length);
    if (length > 0 && !read_exact(payload.data(), length)) {
        return false;
    }
    type = static_cast<tls_content_type>(header[0]);
    if (encrypted_read_ && version_ == tls_version::tls_1_3) {
        if (type != tls_content_type::application_data) {
            if (type == tls_content_type::change_cipher_spec && !established_) {
                return true;
            }
            return fail("unexpected plaintext record in TLS 1.3");
        }
        auto inner = tls_content_type::application_data;
        const optional<byte_vector> plaintext = read_layer_.open(type, inner, payload.view());
        if (!plaintext) {
            return fail("record authentication failed");
        }
        if (inner != tls_content_type::handshake && inner != tls_content_type::alert &&
            inner != tls_content_type::application_data) {
            return fail("invalid inner content type in TLS 1.3 record");
        }
        payload = *plaintext;
        type = inner;
    } else if (encrypted_read_ && type != tls_content_type::change_cipher_spec) {
        auto inner = tls_content_type::application_data;
        const optional<byte_vector> plaintext = read_layer_.open(type, inner, payload.view());
        if (!plaintext) {
            return fail("record authentication failed");
        }
        payload = *plaintext;
        type = inner;
    }
    return true;
}

bool ssl_context::tls_connection::write_record(const tls_content_type type, const const_byte_view payload) {
    byte_t header[5];
    header[0] = static_cast<byte_t>(type);
    header[1] = 0x03;
    header[2] = 0x03;
    header[3] = static_cast<byte_t>((payload.size() >> 8) & 0xFFU);
    header[4] = static_cast<byte_t>(payload.size() & 0xFFU);
    if (!write_all(header, 5)) {
        return false;
    }
    if (!payload.empty() && !write_all(payload.data(), payload.size())) {
        return false;
    }
    return true;
}

void ssl_context::tls_connection::append_transcript(const const_byte_view message) {
    transcript_.insert(transcript_.end(), message);
}

void ssl_context::tls_connection::append_transcript(const byte_vector& message) {
    transcript_.insert(transcript_.end(), message);
}

byte_vector ssl_context::tls_connection::transcript_hash() const {
    return tls_hash_digest(hash_for_suite(suite_), transcript_.view());
}

bool ssl_context::tls_connection::read_handshake_message(byte_t& type, byte_vector& body) {
    if (has_prefetched_) {
        type = prefetched_type_;
        body = move(prefetched_message_);
        has_prefetched_ = false;
        handshake_message_seen_ = true;
        return true;
    }
    while (true) {
        if (handshake_buffer_.size() >= 4) {
            const size_t length = (static_cast<size_t>(handshake_buffer_[1]) << 16) |
                                  (static_cast<size_t>(handshake_buffer_[2]) << 8) | handshake_buffer_[3];
            if (handshake_buffer_.size() >= 4 + length) {
                type = handshake_buffer_[0];
                body.assign(handshake_buffer_.begin() + 4,
                            handshake_buffer_.begin() + 4 + static_cast<ptrdiff_t>(length));
                handshake_buffer_.erase(handshake_buffer_.begin(),
                                        handshake_buffer_.begin() + 4 + static_cast<ptrdiff_t>(length));
                handshake_message_seen_ = true;
                return true;
            }
        }
        tls_content_type record_type{};
        byte_vector payload;
        if (!read_record(record_type, payload)) {
            return false;
        }
        if (record_type == tls_content_type::change_cipher_spec) {
            if (!handshake_message_seen_) {
                return fail("unexpected ChangeCipherSpec before handshake",
                            static_cast<uint8_t>(tls_alert::unexpected_message));
            }
            if (++ccs_count_ > 32) {
                return fail("too many ChangeCipherSpec records");
            }
            continue;
        }
        if (record_type == tls_content_type::handshake) {
            if (payload.empty()) {
                return fail("empty handshake record");
            }
            handshake_buffer_.insert(handshake_buffer_.end(), payload);
            if (handshake_buffer_.size() > max_handshake_buffer.bytes()) {
                return fail("handshake buffer limit exceeded");
            }
        } else if (record_type == tls_content_type::alert) {
            if (payload.size() == 2 && payload[1] == 0) {
                close_notify_received_ = true;
            }
            return fail("peer sent alert");
        } else {
            return fail("unexpected record type", static_cast<uint8_t>(tls_alert::unexpected_message));
        }
    }
}

bool ssl_context::tls_connection::send_handshake(const byte_t type, const const_byte_view body, const bool encrypted) {
    const byte_vector message = make_handshake(type, body);
    append_transcript(message);
    if (encrypted) {
        const byte_vector sealed = write_layer_.seal(tls_content_type::handshake, message.view());
        if (sealed.empty()) {
            return fail("failed to seal handshake record");
        }
        const tls_content_type outer =
                version_ == tls_version::tls_1_3 ? tls_content_type::application_data : tls_content_type::handshake;
        return write_record(outer, sealed.view());
    }
    return write_record(tls_content_type::handshake, message.view());
}

bool ssl_context::tls_connection::send_post_handshake(const byte_t type, const const_byte_view body) {
    const byte_vector message = make_handshake(type, body);
    const byte_vector sealed = write_layer_.seal(tls_content_type::handshake, message.view());
    if (sealed.empty()) {
        return fail("failed to seal post-handshake record");
    }
    const tls_content_type outer =
            version_ == tls_version::tls_1_3 ? tls_content_type::application_data : tls_content_type::handshake;
    return write_record(outer, sealed.view());
}

bool ssl_context::tls_connection::record_available() const {
    ::fd_set set;
    FD_ZERO(&set);
    FD_SET(fd_, &set);
    ::timeval timeout{0, 0};
    if (::select(fd_ + 1, &set, nullptr, nullptr, &timeout) <= 0) {
        return false;
    }
    byte_t header[5]{};
    const auto peeked = ::recv(static_cast<native_socket_type>(fd_), reinterpret_cast<char*>(header), 5, MSG_PEEK);
    if (peeked < 5) {
        return false;
    }
    const size_t length = (static_cast<size_t>(header[3]) << 8) | header[4];
    if (length > max_record_size) {
        return false;
    }
    byte_vector buffer(5 + length);
    const auto available = ::recv(static_cast<native_socket_type>(fd_), reinterpret_cast<char*>(buffer.data()),
                                  static_cast<int>(buffer.size()), MSG_PEEK);
    return compare_equal(available, buffer.size());
}

bool ssl_context::tls_connection::consume_post_handshake_messages() {
    while (handshake_buffer_.size() >= 4) {
        const size_t length = (static_cast<size_t>(handshake_buffer_[1]) << 16) |
                              (static_cast<size_t>(handshake_buffer_[2]) << 8) | handshake_buffer_[3];
        if (handshake_buffer_.size() < 4 + length) {
            break;
        }
        const byte_t type = handshake_buffer_[0];
        const byte_vector body(handshake_buffer_.begin() + 4,
                               handshake_buffer_.begin() + 4 + static_cast<ptrdiff_t>(length));
        handshake_buffer_.erase(handshake_buffer_.begin(),
                                handshake_buffer_.begin() + 4 + static_cast<ptrdiff_t>(length));
        if (type == handshake_new_session_ticket) {
            if (!handle_new_session_ticket(body.view())) {
                return false;
            }
        } else if (type == handshake_key_update) {
            if (!handle_key_update(body.view())) {
                return false;
            }
        } else {
            return fail("unexpected post-handshake message");
        }
    }
    return true;
}

bool ssl_context::tls_connection::collect_post_handshake() {
    if (version_ != tls_version::tls_1_3 || close_notify_received_) {
        return true;
    }
    while (record_available()) {
        tls_content_type type{};
        byte_vector payload;
        if (!read_record(type, payload)) {
            return false;
        }
        if (type == tls_content_type::handshake) {
            if (payload.empty()) {
                return fail("empty post-handshake record");
            }
            handshake_buffer_.insert(handshake_buffer_.end(), payload);
            if (handshake_buffer_.size() > max_handshake_buffer.bytes()) {
                return fail("handshake buffer limit exceeded");
            }
            if (!consume_post_handshake_messages()) {
                return false;
            }
        } else if (type == tls_content_type::application_data) {
            read_buffer_.insert(read_buffer_.end(), payload);
            break;
        } else if (type == tls_content_type::alert) {
            established_ = false;
            if (payload.size() == 2 && payload[0] == 1 && payload[1] == 0) {
                close_notify_received_ = true;
                break;
            }
            return fail("TLS peer sent an alert");
        }
    }
    return true;
}

bool ssl_context::tls_connection::handle_new_session_ticket(const const_byte_view body) {
    if (close_notify_received_ || !established_ || resumption_master_secret_.empty()) {
        return true;
    }
    byte_reader input(body);
    const optional<uint32_t> lifetime = input.read_be32();
    const optional<uint32_t> age_add = input.read_be32();
    const optional<uint8_t> nonce_length = input.read_u8();
    if (!lifetime || !age_add || !nonce_length) {
        return fail("malformed NewSessionTicket");
    }
    const optional<const_byte_view> nonce = input.read_bytes(*nonce_length);
    const optional<uint16_t> ticket_length = input.read_be16();
    if (!nonce || !ticket_length) {
        return fail("malformed NewSessionTicket");
    }
    const optional<const_byte_view> ticket = input.read_bytes(*ticket_length);
    const optional<uint16_t> extensions_length = input.read_be16();
    if (!ticket || !extensions_length) {
        return fail("malformed NewSessionTicket");
    }
    if (!input.skip(*extensions_length)) {
        return fail("malformed NewSessionTicket");
    }
    if (*lifetime == 0 || ticket->empty()) {
        return true;
    }
    if (!config_->session_reuse) {
        return true;
    }
    const tls_hash hash = hash_for_suite(suite_);
    const byte_vector psk =
            tls_hkdf_expand_label(hash, resumption_master_secret_.view(), "resumption", *nonce, tls_hash_size(hash));
    byte_vector client_fingerprint;
    if (client_certificate_sent_) {
        client_fingerprint = current_client_certificate_fingerprint();
    }
    const optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, suite_, const_byte_view(), psk.view(), *ticket,
                                system_clock::now(), seconds(*lifetime), false, *age_add, client_fingerprint.view());
    if (session) {
        const tls_session stored = attach_peer_certificates(*session, peer_chain_);
        if (stored.is_valid()) {
            session_ = make_shared<tls_session>(attach_session_metadata(stored));
        }
    }
    return true;
}

bool ssl_context::tls_connection::handle_key_update(const const_byte_view body) {
    if (body.size() != 1 || (body[0] != 0 && body[0] != 1)) {
        return fail("malformed KeyUpdate");
    }
    if (!update_application_keys(false)) {
        return false;
    }
    if (body[0] == 1) {
        constexpr byte_t response[1] = {0};
        if (!send_post_handshake(handshake_key_update, const_byte_view(response, 1))) {
            return false;
        }
        if (!update_application_keys(true)) {
            return false;
        }
    }
    return true;
}

bool ssl_context::tls_connection::update_application_keys(const bool write_side) {
    byte_vector& secret = write_side ? write_app_secret_ : read_app_secret_;
    if (secret.empty()) {
        return fail("application traffic secret is missing");
    }
    const tls_hash hash = hash_for_suite(suite_);
    secret = tls_hkdf_expand_label(hash, secret.view(), "traffic upd", const_byte_view(), tls_hash_size(hash));
    const tls_cipher_traits traits = cipher_traits(suite_);
    tls_traffic_keys keys{suite_,
                          tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), traits.key_length),
                          tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), traits.iv_length)};
    if (write_side) {
        write_layer_.init(tls_version::tls_1_3, keys, false);
    } else {
        read_layer_.init(tls_version::tls_1_3, keys, false);
    }
    return true;
}

byte_vector ssl_context::tls_connection::seal_ticket(const byte_vector& psk, const uint32_t age_add,
                                                     const const_byte_view client_certificate_fingerprint,
                                                     const vector<x509_cert>& client_chain) const {
    byte_writer plain;
    plain.write_be16(static_cast<uint16_t>(version_));
    plain.write_be16(static_cast<uint16_t>(suite_));
    plain.write_be64(system_clock::to_seconds(system_clock::now()).count());

    const auto configured = config_ ? config_->session_timeout : 300;
    const auto lifetime =
            configured.count() <= 0 ? 300U : (configured > max_ticket_lifetime ? max_ticket_lifetime : configured);

    plain.write_be32(static_cast<uint32_t>(lifetime.count()));
    plain.write_be16(static_cast<uint16_t>(psk.size()));
    plain.write_bytes(psk);
    plain.write_be16(static_cast<uint16_t>(sni_hostname_.size()));
    plain.write_bytes(reinterpret_cast<const byte_t*>(sni_hostname_.data()), sni_hostname_.size());
    plain.write_be16(static_cast<uint16_t>(alpn_.size()));
    plain.write_bytes(reinterpret_cast<const byte_t*>(alpn_.data()), alpn_.size());
    plain.write_be32(age_add);
    plain.write_be16(static_cast<uint16_t>(client_certificate_fingerprint.size()));
    plain.write_bytes(client_certificate_fingerprint);
    if (!client_chain.empty()) {
        plain.write_u8(static_cast<uint8_t>(client_chain.size()));
        for (const x509_cert& certificate: client_chain) {
            const byte_vector der = certificate.der();
            if (der.empty()) {
                return {};
            }
            plain.write_be32(static_cast<uint32_t>(der.size()));
            plain.write_bytes(der.view());
        }
    }

    byte_vector nonce;
    random_fill(nonce, 12);
    byte_t tag[16]{};
    aes_gcm cipher(aes_key_size::bits_256, config_->ticket_key.view());
    const byte_vector ciphertext = cipher.encrypt(plain.view(), nonce.view(), const_byte_view(), tag, 16);
    byte_vector ticket = nonce;
    ticket.insert(ticket.end(), ciphertext.view());
    ticket.insert(ticket.end(), tag, tag + 16);
    return ticket;
}

optional<tls_session> ssl_context::tls_connection::open_ticket(const const_byte_view ticket) const {
    if (config_ == nullptr || config_->ticket_key.size() != 32 || ticket.size() <= 12 + 16) {
        return none;
    }
    const const_byte_view nonce(ticket.data(), 12);
    const const_byte_view ciphertext(ticket.data() + 12, ticket.size() - 12 - 16);
    const const_byte_view tag(ticket.data() + ticket.size() - 16, 16);
    byte_vector plaintext;
    try {
        aes_gcm cipher(aes_key_size::bits_256, config_->ticket_key.view());
        plaintext = cipher.decrypt(ciphertext, nonce, const_byte_view(), tag);
    } catch (...) {
        return none;
    }
    byte_reader input(plaintext.view());
    const optional<uint16_t> version_raw = input.read_be16();
    const optional<uint16_t> suite = input.read_be16();
    const optional<uint64_t> created_raw = input.read_be64();
    const optional<uint32_t> lifetime_raw = input.read_be32();
    const optional<uint16_t> psk_length = input.read_be16();
    if (!version_raw || !suite || !created_raw || !lifetime_raw || !psk_length) {
        return none;
    }
    const optional<const_byte_view> psk = input.read_bytes(*psk_length);
    const optional<uint16_t> sni_length = input.read_be16();
    if (!psk || !sni_length) {
        return none;
    }
    const optional<const_byte_view> sni = input.read_bytes(*sni_length);
    const optional<uint16_t> alpn_length = input.read_be16();
    if (!sni || !alpn_length) {
        return none;
    }
    const optional<const_byte_view> alpn = input.read_bytes(*alpn_length);
    const optional<uint32_t> age_add = input.read_be32();
    const optional<uint16_t> fingerprint_length = input.read_be16();
    if (!alpn || !age_add || !fingerprint_length) {
        return none;
    }
    const optional<const_byte_view> fingerprint = input.read_bytes(*fingerprint_length);
    if (!fingerprint) {
        return none;
    }
    if (*fingerprint_length != 0 && *fingerprint_length != 32) {
        return none;
    }
    vector<byte_vector> client_chain;
    if (!input.exhausted()) {
        const optional<uint8_t> chain_count = input.read_u8();
        if (!chain_count || *chain_count > 32) {
            return none;
        }
        client_chain.reserve(*chain_count);
        for (uint8_t index = 0; index < *chain_count; ++index) {
            const optional<uint32_t> certificate_length = input.read_be32();
            if (!certificate_length || *certificate_length == 0) {
                return none;
            }
            const optional<const_byte_view> certificate = input.read_bytes(*certificate_length);
            if (!certificate) {
                return none;
            }
            client_chain.emplace_back(certificate->data(), certificate->data() + certificate->size());
        }
    }
    if (!input.exhausted()) {
        return none;
    }
    const const_byte_view expected_sni(reinterpret_cast<const byte_t*>(sni_hostname_.data()), sni_hostname_.size());
    const const_byte_view expected_alpn(reinterpret_cast<const byte_t*>(alpn_.data()), alpn_.size());
    if (!constant_time_equal(*sni, expected_sni) || !constant_time_equal(*alpn, expected_alpn)) {
        return none;
    }
    if (static_cast<tls_version>(*version_raw) != tls_version::tls_1_3 || *lifetime_raw == 0 ||
        *created_raw > 0x7FFFFFFFFFFFFFFFULL) {
        return none;
    }
    const auto suite_value = static_cast<tls_cipher_suite>(*suite);
    if (cipher_traits(suite_value).version != tls_version::tls_1_3) {
        return none;
    }
    const seconds created(static_cast<int64_t>(*created_raw));
    const seconds lifetime(static_cast<int64_t>(*lifetime_raw));
    if (created + lifetime <= system_clock::to_seconds(system_clock::now())) {
        return none;
    }
    optional<tls_session> session =
            tls_session::create(tls_version::tls_1_3, suite_value, const_byte_view(), *psk, const_byte_view(),
                                system_clock::from_seconds(created), lifetime, false, *age_add, *fingerprint);
    if (!session) {
        return none;
    }
    if (!client_chain.empty()) {
        const tls_session attached = session->with_peer_certificates(client_chain);
        if (!attached.is_valid()) {
            return none;
        }
        session = attached;
    }
    return session;
}

bool ssl_context::tls_connection::issue_session_ticket() {
    if (selected_credentials_) {
        return true;
    }
    if (config_ == nullptr || !config_->session_reuse || config_->ticket_key.size() != 32 || master_secret_.empty()) {
        return true;
    }
    const tls_hash hash = hash_for_suite(suite_);
    resumption_master_secret_ = tls13_derive_secret(hash, master_secret_.view(), "res master", transcript_.view());
    byte_vector nonce;
    random_fill(nonce, 8);
    const byte_vector psk = tls_hkdf_expand_label(hash, resumption_master_secret_.view(), "resumption", nonce.view(),
                                                  tls_hash_size(hash));
    const auto age_add = static_cast<uint32_t>(secret::next_uint64() & 0xFFFFFFFFULL);
    const_byte_view fingerprint{};
    if (!client_cert_fingerprint_.empty()) {
        fingerprint = client_cert_fingerprint_.view();
    }
    const byte_vector ticket = seal_ticket(psk, age_add, fingerprint, peer_chain_);
    if (ticket.empty()) {
        return true;
    }
    if (ticket.size() > 0xFFFFU) {
        return true;
    }
    const auto configured = config_->session_timeout;
    const auto lifetime =
            configured.count() <= 0 ? 300U : (configured > max_ticket_lifetime ? max_ticket_lifetime : configured);
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be32(static_cast<uint32_t>(lifetime.count()));
    body_writer.write_be32(age_add);
    body_writer.write_u8(static_cast<uint8_t>(nonce.size()));
    body_writer.write_bytes(nonce);
    body_writer.write_be16(static_cast<uint16_t>(ticket.size()));
    body_writer.write_bytes(ticket);
    body_writer.write_be16(0);
    return send_post_handshake(handshake_new_session_ticket, body.view());
}

void ssl_context::tls_connection::store_tls12_session(const const_byte_view id, const const_byte_view master_secret,
                                                      const bool extended_master_secret,
                                                      const const_byte_view client_certificate_fingerprint,
                                                      const vector<x509_cert>& peer_chain) {
    if (config_ == nullptr || id.empty() || id.size() > 32) {
        return;
    }
    const auto configured = config_->session_timeout;
    constexpr auto cap = tls12_short_connection_session_lifetime_cap;
    const auto requested = configured.count() <= 0 ? 300 : configured;
    const auto lifetime = config_->tls12_short_connection_acceleration && requested > cap ? cap : requested;
    const optional<tls_session> created =
            tls_session::create(tls_version::tls_1_2, suite_, id, master_secret, const_byte_view(), system_clock::now(),
                                seconds(lifetime), extended_master_secret, 0, client_certificate_fingerprint);
    if (!created) {
        return;
    }
    const tls_session session = attach_peer_certificates(*created, peer_chain);
    if (!session.is_valid()) {
        return;
    }
    string key(reinterpret_cast<const char*>(id.data()), id.size());
    key.push_back('\0');
    key += sni_hostname_;
    key.push_back('\0');
    key += alpn_;
    lock<mutex> guard(config_->session_mutex);
    for (auto it = config_->session_ids.begin(); it != config_->session_ids.end();) {
        if (!it->second || !it->second->resumable()) {
            it = config_->session_ids.erase(it);
        } else {
            ++it;
        }
    }
    config_->session_ids[key] = make_shared<tls_session>(session);
    const size_t limit = config_->session_cache_size > 0 ? config_->session_cache_size.bytes() : static_cast<size_t>(1);
    while (config_->session_ids.size() > limit && !config_->session_ids.empty()) {
        config_->session_ids.erase(config_->session_ids.begin());
    }
}

shared_ptr<tls_session> ssl_context::tls_connection::lookup_tls12_session(const const_byte_view id) {
    if (config_ == nullptr || id.empty()) {
        return shared_ptr<tls_session>();
    }
    string key(reinterpret_cast<const char*>(id.data()), id.size());
    key.push_back('\0');
    key += sni_hostname_;
    key.push_back('\0');
    key += alpn_;
    lock<mutex> guard(config_->session_mutex);
    const auto found = config_->session_ids.find(key);
    if (found == config_->session_ids.end()) {
        return shared_ptr<tls_session>();
    }
    shared_ptr<tls_session> session = found->second;
    if (!session || !session->resumable() || session->version() != tls_version::tls_1_2) {
        config_->session_ids.erase(found);
        return shared_ptr<tls_session>();
    }
    // TLS 1.2 resumption carries no client certificate,
    // so a certificate-bound session cannot be re-authenticated.
    // Refuse resumption whenever client authentication is configured
    // or the cached session was established with a client certificate.
    const bool expects_client_certificate = config_->require_client_certificate || config_->verify_peer;
    const bool bound_to_client_certificate = !session->client_certificate_fingerprint().empty();
    if (expects_client_certificate || bound_to_client_certificate) {
        config_->session_ids.erase(found);
        return shared_ptr<tls_session>();
    }
    return session;
}

bool ssl_context::tls_connection::verify_client_certificate(const vector<x509_cert>& chain) {
    if (chain.empty()) {
        client_cert_fingerprint_.clear();
        if (config_->require_client_certificate) {
            return fail("client certificate is required", static_cast<uint8_t>(tls_alert::certificate_required));
        }
        return true;
    }
    const x509_verify_result result =
            config_->trust_store.verify(chain, string_view(), config_->verify_depth, x509_purpose::client_auth);
    if (!result) {
        if (result.error == x509_verify_error::revoked) {
            return fail("client certificate has been revoked", static_cast<uint8_t>(tls_alert::certificate_revoked));
        }
        if (result.message.contains("revocation")) {
            return fail("client certificate revocation verification failed",
                        static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
        }
        return fail("client certificate verification failed", static_cast<uint8_t>(tls_alert::bad_certificate));
    }
    requested_chain_ = chain;
    const byte_vector der = chain.front().der();
    client_cert_fingerprint_ = SHA256::hash(der.view());
    return true;
}

int ssl_context::tls_connection::pending() const noexcept { return static_cast<int>(read_buffer_.size()); }

ssize_t ssl_context::tls_connection::read(void* buffer, const size_t size) {
    if (close_notify_received_) {
        return 0;
    }
    if (!established_ || size == 0) {
        return -1;
    }
    if (read_buffer_.empty()) {
        while (true) {
            if (version_ == tls_version::tls_1_3 && !collect_post_handshake()) {
                return -1;
            }
            if (close_notify_received_) {
                return 0;
            }
            if (!read_buffer_.empty()) {
                break;
            }
            tls_content_type type{};
            byte_vector payload;
            if (!read_record(type, payload)) {
                return -1;
            }
            if (type == tls_content_type::application_data) {
                if (payload.empty()) {
                    continue;
                }
                read_buffer_ = move(payload);
                break;
            }
            if (type == tls_content_type::handshake) {
                if (payload.empty()) {
                    (void) fail("empty handshake record");
                    return -1;
                }
                handshake_buffer_.insert(handshake_buffer_.end(), payload);
                if (handshake_buffer_.size() > max_handshake_buffer.bytes()) {
                    (void) fail("handshake buffer limit exceeded");
                    return -1;
                }
                if (!consume_post_handshake_messages()) {
                    return -1;
                }
                continue;
            }
            if (type == tls_content_type::alert) {
                established_ = false;
                if (payload.size() == 2 && payload[0] == 1 && payload[1] == 0) {
                    close_notify_received_ = true;
                    return 0;
                }
                (void) fail("TLS peer sent an alert");
                return -1;
            }
            if (type == tls_content_type::change_cipher_spec) {
                if (++ccs_count_ > 32) {
                    (void) fail("too many ChangeCipherSpec records");
                    return -1;
                }
                continue;
            }
            (void) fail("unexpected record type");
            return -1;
        }
    }

    const size_t count = read_buffer_.size() < size ? read_buffer_.size() : size;
    memory_copy(buffer, read_buffer_.data(), count);
    read_buffer_.erase(read_buffer_.begin(), read_buffer_.begin() + static_cast<ptrdiff_t>(count));
    return static_cast<ssize_t>(count);
}

ssize_t ssl_context::tls_connection::write(const void* buffer, const size_t size) {
    if (!established_ || size == 0) {
        return -1;
    }
    size_t offset = 0;
    while (offset < size) {
        const size_t chunk = (size - offset) > 16384 ? 16384 : (size - offset);
        const byte_vector sealed =
                write_layer_.seal(tls_content_type::application_data,
                                  const_byte_view(static_cast<const byte_t*>(buffer) + offset, chunk));
        if (sealed.empty()) {
            return -1;
        }
        if (!write_record(tls_content_type::application_data, sealed.view())) {
            return -1;
        }
        offset += chunk;
    }
    return static_cast<ssize_t>(size);
}

void ssl_context::tls_connection::shutdown() {
    if (!established_) {
        return;
    }
    constexpr byte_t alert[2] = {1, 0};
    close_notify_sent_ = true;
    const byte_vector sealed = write_layer_.seal(tls_content_type::alert, const_byte_view(alert, 2));
    if (!sealed.empty()) {
        const tls_content_type outer =
                version_ == tls_version::tls_1_3 ? tls_content_type::application_data : tls_content_type::alert;
        (void) write_record(outer, sealed.view());
    }
    established_ = false;
}

void ssl_context::tls_connection::close() noexcept {
    established_ = false;
    read_buffer_.clear();
    handshake_buffer_.clear();
}

x509_cert ssl_context::tls_connection::peer_certificate() const {
    return peer_chain_.empty() ? x509_cert() : peer_chain_.front();
}

vector<ocsp_response> ssl_context::tls_connection::peer_ocsp_responses() const { return peer_ocsp_responses_; }

bool ssl_context::tls_connection::verify_peer() const noexcept { return peer_verified_; }

string ssl_context::tls_connection::cipher_name() const { return cipher_suite_name(suite_); }

string ssl_context::tls_connection::version_name() const { return tls_version_name(version_); }

tls_version ssl_context::tls_connection::protocol_version() const noexcept { return version_; }

string ssl_context::tls_connection::alpn_negotiated() const { return alpn_; }

bool ssl_context::tls_connection::session_reused() const noexcept { return session_reused_; }

bool ssl_context::tls_connection::session_resumable() const noexcept { return session_ != nullptr; }

shared_ptr<tls_session> ssl_context::tls_connection::session() const { return session_; }

void ssl_context::tls_connection::set_session(shared_ptr<tls_session> session) { session_ = move(session); }

void ssl_context::tls_connection::poll_session_tickets() {
    if (established_ && version_ == tls_version::tls_1_3) {
        (void) collect_post_handshake();
    }
}

byte_vector ssl_context::tls_connection::export_keying_material(const string_view label, const const_byte_view context,
                                                                const size_t length) const {
    if (!established_ || (version_ != tls_version::tls_1_3 && version_ != tls_version::tls_1_2)) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("TLS handshake is not completed"));
    }
    if (label.size() > 65535) {
        NEFORCE_THROW_EXCEPTION(value_exception("Exporter label is too long"));
    }
    if (version_ == tls_version::tls_1_3 && label.size() > 249) {
        NEFORCE_THROW_EXCEPTION(value_exception("Exporter label is too long for TLS 1.3"));
    }
    if (version_ == tls_version::tls_1_2 && context.size() > 65535) {
        NEFORCE_THROW_EXCEPTION(value_exception("Exporter context is too long for TLS 1.2"));
    }
    const tls_hash hash = hash_for_suite(suite_);
    const size_t hash_length = tls_hash_size(hash);
    const size_t max_length = hash_length * 255;
    if (length > max_length) {
        NEFORCE_THROW_EXCEPTION(value_exception("Exporter length exceeds the expand limit"));
    }
    if (length == 0) {
        return byte_vector();
    }
    if (version_ == tls_version::tls_1_3) {
        if (exporter_master_secret_.size() != hash_length) {
            NEFORCE_THROW_EXCEPTION(ssl_exception("TLS 1.3 exporter secret is not available"));
        }
        const byte_vector derived = tls13_derive_secret(hash, exporter_master_secret_.view(), label, const_byte_view());
        const byte_vector context_hash = tls_hash_digest(hash, context);
        return tls_hkdf_expand_label(hash, derived.view(), "exporter", context_hash.view(), length);
    }
    if (master_secret_.size() != 48 || client_random_.size() != 32 || server_random_.size() != 32) {
        NEFORCE_THROW_EXCEPTION(ssl_exception("TLS 1.2 exporter state is not available"));
    }
    string full_label("EXPORTER-");
    full_label.append(label);
    byte_vector seed;
    seed.reserve(32 + 32 + 2 + context.size());
    seed.insert(seed.end(), client_random_);
    seed.insert(seed.end(), server_random_);
    const auto context_length = static_cast<uint16_t>(context.size());
    seed.push_back(static_cast<byte_t>((context_length >> 8) & 0xFFU));
    seed.push_back(static_cast<byte_t>(context_length & 0xFFU));
    if (!context.empty()) {
        seed.insert(seed.end(), context);
    }
    return tls12_prf(hash, master_secret_.view(), full_label.view(), seed.view(), length);
}

bool ssl_context::tls_connection::handshake13_client() {
    const x25519_private_key client_private = x25519::generate_private();
    const x25519_public_key client_public = x25519::public_from_private(client_private);
    byte_vector client_random;
    random_fill(client_random, 32);
    byte_vector legacy_session_id;
    random_fill(legacy_session_id, 32);

    const bool psk_offered = config_->session_reuse && session_ && cached_session_usable() &&
                             session_->version() == tls_version::tls_1_3 && !session_->ticket().empty();
    auto psk_hash = tls_hash::sha256;
    byte_vector psk_identity;
    byte_vector psk_prefix;
    byte_vector psk_suffix;
    if (psk_offered) {
        psk_hash = hash_for_suite(session_->cipher_suite());
        psk_identity.assign(session_->ticket());
        pre_shared_key_.assign(session_->secret());
        byte_vector identities;
        byte_writer identities_writer(identities);
        identities_writer.write_be16(static_cast<uint16_t>(psk_identity.size()));
        identities_writer.write_bytes(psk_identity);
        const auto elapsed = time_cast<milliseconds>(system_clock::now() - session_->created());
        identities_writer.write_be32(tls_obfuscated_ticket_age(session_->age_add(), elapsed).count());
        byte_writer psk_prefix_writer(psk_prefix);
        psk_prefix_writer.write_be16(static_cast<uint16_t>(identities.size()));
        psk_prefix_writer.write_bytes(identities);
        const size_t binder_size = tls_hash_size(psk_hash);
        byte_writer psk_suffix_writer(psk_suffix);
        psk_suffix_writer.write_be16(static_cast<uint16_t>(1 + binder_size));
        psk_suffix_writer.write_u8(static_cast<uint8_t>(binder_size));
        psk_suffix.insert(psk_suffix.end(), binder_size, 0);
    }

    vector<tls_cipher_suite> suites = config_->suites;
    if (suites.empty()) {
        suites.push_back(tls_cipher_suite::tls_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_aes_256_gcm_sha384);
        suites.push_back(tls_cipher_suite::tls_chacha20_poly1305_sha256);
    }
    if (config_->min_version == tls_version::tls_1_2) {
        suites.push_back(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256);
        suites.push_back(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384);
        suites.push_back(tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384);
    }
    const string& hostname = !sni_hostname_.empty() ? sni_hostname_ : config_->sni;
    offered_suites_ = suites;
    offered_tls13_ = true;

    const auto build_client_hello = [&](const const_byte_view cookie) -> byte_vector {
        byte_vector head;
        byte_writer head_writer(head);
        head_writer.write_be16(tls12_version);
        head_writer.write_bytes(client_random);
        head_writer.write_u8(static_cast<uint8_t>(legacy_session_id.size()));
        head_writer.write_bytes(legacy_session_id);
        head_writer.write_be16(static_cast<uint16_t>(suites.size() * 2));
        for (const tls_cipher_suite suite: suites) {
            head_writer.write_be16(static_cast<uint16_t>(suite));
        }
        head_writer.write_u8(1);
        head_writer.write_u8(0);

        byte_vector extensions;
        if (!hostname.empty()) {
            byte_vector name;
            byte_writer name_writer(name);
            name_writer.write_u8(0);
            name_writer.write_be16(static_cast<uint16_t>(hostname.size()));
            name_writer.write_string(hostname.view());
            byte_vector list;
            byte_writer list_writer(list);
            list_writer.write_be16(static_cast<uint16_t>(name.size()));
            list_writer.write_bytes(name);
            const byte_vector ext = make_extension(extension_server_name, list);
            extensions.insert(extensions.end(), ext);
        }
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(2);
            data_writer.write_be16(0x001d);
            const byte_vector ext = make_extension(extension_supported_groups, data);
            extensions.insert(extensions.end(), ext);
        }
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(10);
            for (const uint16_t code: {0x0804, 0x0403, 0x0807, 0x0401, 0x0503}) {
                data_writer.write_be16(code);
            }
            const byte_vector ext = make_extension(extension_signature_algorithms, data);
            extensions.insert(extensions.end(), ext);
        }
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_u8(2);
            data_writer.write_be16(tls13_version);
            const byte_vector ext = make_extension(extension_supported_versions, data);
            extensions.insert(extensions.end(), ext);
        }
        {
            byte_vector share;
            byte_writer share_writer(share);
            share_writer.write_be16(0x001d);
            share_writer.write_be16(32);
            share_writer.write_bytes(client_public);
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(share.size()));
            data_writer.write_bytes(share);
            const byte_vector ext = make_extension(extension_key_share, data);
            extensions.insert(extensions.end(), ext);
        }
        if (!cookie.empty()) {
            byte_vector data(cookie);
            const byte_vector ext = make_extension(extension_cookie, data);
            extensions.insert(extensions.end(), ext);
        }
        if (!config_->alpn.empty()) {
            byte_vector list;
            byte_writer list_writer(list);
            for (const string& protocol: config_->alpn) {
                list_writer.write_u8(static_cast<uint8_t>(protocol.size()));
                list_writer.write_string(protocol.view());
            }
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(list.size()));
            data_writer.write_bytes(list);
            const byte_vector ext = make_extension(extension_alpn, data);
            extensions.insert(extensions.end(), ext);
        }
        if (config_->ocsp_stapling) {
            const byte_vector ext = make_extension(extension_status_request, make_status_request_extension_data());
            extensions.insert(extensions.end(), ext);
        }
        byte_vector psk_extension;
        if (psk_offered) {
            byte_vector modes;
            byte_writer modes_writer(modes);
            modes_writer.write_u8(1);
            modes_writer.write_u8(1);
            const byte_vector modes_extension = make_extension(extension_psk_key_exchange_modes, modes);
            extensions.insert(extensions.end(), modes_extension);
            byte_writer psk_writer(psk_extension);
            psk_writer.write_be16(extension_pre_shared_key);
            psk_writer.write_be16(static_cast<uint16_t>(psk_prefix.size() + psk_suffix.size()));
            psk_writer.write_bytes(psk_prefix);
            psk_writer.write_bytes(psk_suffix);
        }

        byte_vector body;
        byte_writer body_writer(body);
        body_writer.write_be16(static_cast<uint16_t>(extensions.size() + psk_extension.size()));
        body_writer.write_bytes(extensions);
        body.insert(body.begin(), head.view());
        if (psk_offered) {
            size_t psk_prefix_end = 0;
            const size_t psk_data_position = body.size() + 4;
            psk_prefix_end = psk_data_position + psk_prefix.size();
            body.insert(body.end(), psk_extension);
            byte_vector prefix_data;
            prefix_data.insert(prefix_data.end(), transcript_);
            const byte_vector header = make_handshake_header(handshake_client_hello, body.size());
            prefix_data.insert(prefix_data.end(), header);
            prefix_data.insert(prefix_data.end(), body.begin(), body.begin() + static_cast<ptrdiff_t>(psk_prefix_end));
            const byte_vector zeros(tls_hash_size(psk_hash), 0);
            const byte_vector early_secret = tls_hkdf_extract(psk_hash, zeros.view(), pre_shared_key_.view());
            const byte_vector binder_key =
                    tls13_derive_secret(psk_hash, early_secret.view(), "res binder", const_byte_view());
            const byte_vector finished_key = tls_hkdf_expand_label(psk_hash, binder_key.view(), "finished",
                                                                   const_byte_view(), tls_hash_size(psk_hash));
            const byte_vector digest = tls_hash_digest(psk_hash, prefix_data.view());
            const byte_vector binder = tls_hmac(psk_hash, finished_key.view(), digest.view());
            if (binder.size() != tls_hash_size(psk_hash)) {
                body.clear();
                return body;
            }
            memory_copy(body.data() + body.size() - binder.size(), binder.data(), binder.size());
        }
        return body;
    };

    byte_vector body = build_client_hello(const_byte_view());
    if (body.empty()) {
        return fail("failed to compute pre-shared key binder");
    }
    if (!send_handshake(handshake_client_hello, body.view(), false)) {
        return false;
    }

    byte_t message_type = 0;
    byte_vector server_hello;
    do {
        if (!read_handshake_message(message_type, server_hello)) {
            return false;
        }
    } while (message_type == 0x14);
    if (message_type != handshake_server_hello) {
        return fail("expected ServerHello");
    }

    if (is_hello_retry_request(server_hello)) {
        byte_reader retry(server_hello.view());
        const optional<uint16_t> retry_version = retry.read_be16();
        const optional<const_byte_view> retry_random = retry.read_bytes(32);
        const optional<uint8_t> retry_session_length = retry.read_u8();
        if (!retry_version || !retry_random || !retry_session_length) {
            return fail("malformed HelloRetryRequest");
        }
        const optional<const_byte_view> retry_session = retry.read_bytes(*retry_session_length);
        const optional<uint16_t> retry_cipher = retry.read_be16();
        const optional<uint8_t> retry_compression = retry.read_u8();
        const optional<uint16_t> retry_extensions_length = retry.read_be16();
        if (!retry_session || !retry_cipher || !retry_compression || !retry_extensions_length) {
            return fail("malformed HelloRetryRequest");
        }
        const optional<const_byte_view> retry_extensions = retry.read_bytes(*retry_extensions_length);
        if (!retry_extensions) {
            return fail("malformed HelloRetryRequest");
        }
        if (*retry_version != tls12_version) {
            return fail("HelloRetryRequest selected an unsupported TLS legacy version",
                        static_cast<uint8_t>(tls_alert::protocol_version));
        }
        if (*retry_compression != 0 || retry_session->size() != legacy_session_id.size() ||
            !constant_time_equal(*retry_session, legacy_session_id.view())) {
            return fail("invalid HelloRetryRequest");
        }
        bool retry_suite_offered = false;
        for (const tls_cipher_suite candidate: suites) {
            if (static_cast<uint16_t>(candidate) == *retry_cipher) {
                retry_suite_offered = true;
                break;
            }
        }
        if (!retry_suite_offered) {
            return fail("HelloRetryRequest selected an unoffered cipher suite");
        }
        const auto retry_suite = static_cast<tls_cipher_suite>(*retry_cipher);
        if (cipher_traits(retry_suite).version != tls_version::tls_1_3) {
            return fail("HelloRetryRequest selected a non-TLS 1.3 cipher suite");
        }
        const optional<vector<tls_extension>> retry_parsed = tls_parse_extensions(*retry_extensions);
        if (!retry_parsed) {
            return fail("malformed HelloRetryRequest extensions");
        }
        constexpr uint16_t allowed_retry_extensions[] = {extension_supported_versions, extension_key_share,
                                                         extension_cookie};
        for (const tls_extension& extension: *retry_parsed) {
            bool allowed = false;
            for (const uint16_t candidate: allowed_retry_extensions) {
                if (candidate == extension.type) {
                    allowed = true;
                    break;
                }
            }
            if (!allowed) {
                return fail("HelloRetryRequest contains an unrequested extension");
            }
        }
        const_byte_view retry_versions{};
        if (!tls_find_extension(*retry_parsed, extension_supported_versions, retry_versions) ||
            retry_versions.size() != 2) {
            return fail("HelloRetryRequest did not select TLS 1.3");
        }
        if (static_cast<uint16_t>((retry_versions[0] << 8) | retry_versions[1]) != tls13_version) {
            return fail("HelloRetryRequest selected an unsupported TLS version",
                        static_cast<uint8_t>(tls_alert::protocol_version));
        }
        const_byte_view retry_group{};
        if (!tls_find_extension(*retry_parsed, extension_key_share, retry_group) || retry_group.size() != 2 ||
            static_cast<uint16_t>((retry_group[0] << 8) | retry_group[1]) != 0x001d) {
            return fail("HelloRetryRequest requested an unsupported key share group");
        }
        const_byte_view retry_cookie{};
        const bool has_cookie = tls_find_extension(*retry_parsed, extension_cookie, retry_cookie);
        if (has_cookie && (retry_cookie.empty() || retry_cookie.size() > 0xFFFF)) {
            return fail("malformed HelloRetryRequest cookie");
        }
        const byte_vector retry_hash = tls_hash_digest(hash_for_suite(retry_suite), transcript_.view());
        transcript_ = make_message_hash(retry_hash);
        transcript_.insert(transcript_.end(), server_hello);
        body = build_client_hello(has_cookie ? retry_cookie : const_byte_view());
        if (body.empty()) {
            return fail("failed to compute pre-shared key binder after HelloRetryRequest");
        }
        if (!send_handshake(handshake_client_hello, body.view(), false)) {
            return false;
        }
        do {
            if (!read_handshake_message(message_type, server_hello)) {
                return false;
            }
        } while (message_type == 0x14);
        if (message_type != handshake_server_hello) {
            return fail("expected ServerHello after HelloRetryRequest");
        }
        if (is_hello_retry_request(server_hello)) {
            return fail("received a second HelloRetryRequest");
        }
    }
    {
        byte_reader probe(server_hello.view());
        const optional<uint16_t> probe_version = probe.read_be16();
        const optional<const_byte_view> probe_random = probe.read_bytes(32);
        const optional<uint8_t> probe_session_length = probe.read_u8();
        const optional<const_byte_view> probe_session =
                probe_session_length ? probe.read_bytes(*probe_session_length) : optional<const_byte_view>();
        const optional<uint16_t> probe_cipher = probe.read_be16();
        const optional<uint8_t> probe_compression = probe.read_u8();
        const optional<uint16_t> probe_extensions_length = probe.read_be16();
        const optional<const_byte_view> probe_extensions =
                probe_extensions_length ? probe.read_bytes(*probe_extensions_length) : optional<const_byte_view>();
        if (probe_version && probe_random && probe_session_length && probe_session && probe_cipher &&
            probe_compression && probe_extensions_length && probe_extensions) {
            const_byte_view probe_versions{};
            if (*probe_version == tls12_version &&
                !find_extension(*probe_extensions, extension_supported_versions, probe_versions)) {
                if (config_->min_version == tls_version::tls_1_3) {
                    return fail("server selected TLS 1.2 while min_version is TLS 1.3",
                                static_cast<uint8_t>(tls_alert::protocol_version));
                }
                offered_session_id_.assign(legacy_session_id);
                prefetched_type_ = handshake_server_hello;
                prefetched_message_ = move(server_hello);
                has_prefetched_ = true;
                version_ = tls_version::tls_1_2;
                return handshake12_client_flight(client_private, client_public, client_random);
            }
        }
    }
    append_transcript(make_handshake(handshake_server_hello, server_hello.view()));

    byte_reader hello(server_hello.view());
    const optional<uint16_t> legacy_version = hello.read_be16();
    const optional<const_byte_view> server_random = hello.read_bytes(32);
    const optional<uint8_t> session_length = hello.read_u8();
    if (!legacy_version || !server_random || !session_length) {
        return fail("malformed ServerHello");
    }
    const optional<const_byte_view> session = hello.read_bytes(*session_length);
    const optional<uint16_t> cipher = hello.read_be16();
    const optional<uint8_t> compression = hello.read_u8();
    const optional<uint16_t> extensions_length = hello.read_be16();
    if (!session || !cipher || !compression || !extensions_length) {
        return fail("malformed ServerHello");
    }
    const optional<const_byte_view> server_extensions = hello.read_bytes(*extensions_length);
    if (!server_extensions) {
        return fail("malformed ServerHello");
    }
    if (*legacy_version != tls12_version) {
        return fail("server selected an unsupported TLS legacy version",
                    static_cast<uint8_t>(tls_alert::protocol_version));
    }
    if (*compression != 0) {
        return fail("server selected a non-null compression method");
    }
    suite_ = static_cast<tls_cipher_suite>(*cipher);
    if (cipher_traits(suite_).key_length == 0) {
        return fail("unsupported cipher suite");
    }
    {
        bool offered = false;
        for (const tls_cipher_suite candidate: suites) {
            if (candidate == suite_) {
                offered = true;
                break;
            }
        }
        if (!offered) {
            return fail("server selected a cipher suite we did not offer");
        }
    }
    if (session->size() != legacy_session_id.size() || !constant_time_equal(*session, legacy_session_id.view())) {
        return fail("server legacy_session_id echo mismatch");
    }
    vector<tls_extension> parsed_server_extensions;
    if (!parse_extensions_strict(*server_extensions, parsed_server_extensions)) {
        return fail("malformed ServerHello extensions");
    }
    constexpr uint16_t allowed_server_hello_extensions[] = {extension_supported_versions, extension_key_share,
                                                            extension_pre_shared_key};
    if (!extension_types_allowed(parsed_server_extensions, allowed_server_hello_extensions,
                                 sizeof(allowed_server_hello_extensions) /
                                         sizeof(allowed_server_hello_extensions[0]))) {
        return fail("ServerHello contains an unrequested extension");
    }
    const_byte_view version_extension{};
    if (!tls_find_extension(parsed_server_extensions, extension_supported_versions, version_extension) ||
        version_extension.size() != 2) {
        return fail("server did not select TLS 1.3");
    }
    if (static_cast<uint16_t>((version_extension[0] << 8) | version_extension[1]) != tls13_version) {
        return fail("server selected an unsupported TLS version", static_cast<uint8_t>(tls_alert::protocol_version));
    }
    const_byte_view key_share{};
    if (!tls_find_extension(parsed_server_extensions, extension_key_share, key_share)) {
        return fail("missing key_share");
    }
    byte_reader share(key_share.data(), key_share.size());
    const optional<uint16_t> group = share.read_be16();
    const optional<uint16_t> share_length = share.read_be16();
    if (!group || !share_length) {
        return fail("malformed key_share");
    }
    const optional<const_byte_view> peer_public = share.read_bytes(*share_length);
    if (!peer_public) {
        return fail("malformed key_share");
    }
    if (*group != 0x001d || peer_public->size() != 32) {
        return fail("unsupported key share group");
    }

    const_byte_view selected_identity{};
    if (tls_find_extension(parsed_server_extensions, extension_pre_shared_key, selected_identity)) {
        if (!psk_offered || selected_identity.size() != 2 || selected_identity[0] != 0 || selected_identity[1] != 0) {
            return fail("invalid pre_shared_key selection");
        }
        psk_accepted_ = true;
    } else {
        psk_accepted_ = false;
        pre_shared_key_.clear();
    }

    x25519_public_key peer_key{};
    for (size_t i = 0; i < 32; ++i) {
        peer_key[i] = (*peer_public)[i];
    }
    const x25519_public_key shared_array = x25519::exchange(client_private, peer_key);
    const byte_vector shared(shared_array.begin(), shared_array.end());

    const tls_hash hash = hash_for_suite(suite_);
    const byte_vector zeros(tls_hash_size(hash), 0);
    const byte_vector early_secret = tls_hkdf_extract(
            hash, zeros.view(), psk_accepted_ ? const_byte_view(pre_shared_key_.view()) : zeros.view());
    const byte_vector derived = tls13_derive_secret(hash, early_secret.view(), "derived", const_byte_view());
    const byte_vector handshake_secret = tls_hkdf_extract(hash, derived.view(), shared.view());
    const byte_vector client_hs =
            tls13_derive_secret(hash, handshake_secret.view(), "c hs traffic", transcript_.view());
    const byte_vector server_hs =
            tls13_derive_secret(hash, handshake_secret.view(), "s hs traffic", transcript_.view());
    const tls_cipher_traits traits = cipher_traits(suite_);
    tls_traffic_keys client_keys{suite_, tls_hkdf_expand_label(hash, client_hs.view(), "key", {}, traits.key_length),
                                 tls_hkdf_expand_label(hash, client_hs.view(), "iv", {}, traits.iv_length)};
    tls_traffic_keys server_keys{suite_, tls_hkdf_expand_label(hash, server_hs.view(), "key", {}, traits.key_length),
                                 tls_hkdf_expand_label(hash, server_hs.view(), "iv", {}, traits.iv_length)};
    write_layer_.init(tls_version::tls_1_3, client_keys, false);
    read_layer_.init(tls_version::tls_1_3, server_keys, false);
    encrypted_read_ = true;
    version_ = tls_version::tls_1_3;

    const byte_vector server_finished_key =
            tls_hkdf_expand_label(hash, server_hs.view(), "finished", {}, tls_hash_size(hash));
    bool certificate_seen = false;
    bool certificate_verify_seen = false;
    bool finished_seen = false;
    while (!finished_seen) {
        byte_t type = 0;
        byte_vector message;
        if (!read_handshake_message(type, message)) {
            return false;
        }
        if (type == handshake_encrypted_extensions) {
            const_byte_view alpn_extension{};
            if (!message.empty()) {
                byte_reader ee(message.view());
                const optional<uint16_t> ee_length = ee.read_be16();
                if (!ee_length) {
                    return fail("malformed EncryptedExtensions");
                }
                const optional<const_byte_view> ee_data = ee.read_bytes(*ee_length);
                if (!ee_data || !ee.exhausted()) {
                    return fail("malformed EncryptedExtensions");
                }
                vector<tls_extension> parsed_extensions;
                if (!parse_extensions_strict(*ee_data, parsed_extensions)) {
                    return fail("malformed EncryptedExtensions extensions");
                }
                constexpr uint16_t allowed_extensions[] = {extension_server_name, extension_supported_groups,
                                                           extension_alpn};
                if (!extension_types_allowed(parsed_extensions, allowed_extensions,
                                             sizeof(allowed_extensions) / sizeof(allowed_extensions[0]))) {
                    return fail("EncryptedExtensions contains an unrequested extension");
                }
                const_byte_view server_name_extension{};
                if (tls_find_extension(parsed_extensions, extension_server_name, server_name_extension)) {
                    if (hostname.empty()) {
                        return fail("EncryptedExtensions contains an unrequested extension");
                    }
                    if (!server_name_extension.empty()) {
                        return fail("malformed server_name extension");
                    }
                }
                const_byte_view alpn{};
                if (tls_find_extension(parsed_extensions, extension_alpn, alpn)) {
                    string selected;
                    if (!parse_alpn_selection(alpn, selected)) {
                        return fail("malformed ALPN extension");
                    }
                    if (!contains_string(config_->alpn, selected)) {
                        return fail("server selected an ALPN protocol we did not offer",
                                    static_cast<uint8_t>(tls_alert::no_application_protocol));
                    }
                    alpn_ = selected;
                }
            }
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate_request) {
            byte_reader request(message.view());
            const optional<uint8_t> context_length = request.read_u8();
            if (!context_length) {
                return fail("malformed CertificateRequest");
            }
            const optional<const_byte_view> context = request.read_bytes(*context_length);
            const optional<uint16_t> request_extensions_length = request.read_be16();
            if (!context || !request_extensions_length) {
                return fail("malformed CertificateRequest");
            }
            const optional<const_byte_view> request_extensions = request.read_bytes(*request_extensions_length);
            if (!request_extensions || !request.exhausted()) {
                return fail("malformed CertificateRequest");
            }
            vector<tls_extension> parsed_extensions;
            if (!parse_extensions_strict(*request_extensions, parsed_extensions)) {
                return fail("malformed CertificateRequest extensions");
            }
            constexpr uint16_t allowed_extensions[] = {extension_signature_algorithms,
                                                       extension_certificate_authorities, extension_oid_filters,
                                                       extension_compress_certificate};
            if (!extension_types_allowed(parsed_extensions, allowed_extensions,
                                         sizeof(allowed_extensions) / sizeof(allowed_extensions[0]))) {
                return fail("CertificateRequest contains an unrequested extension");
            }
            const_byte_view authorities{};
            if (tls_find_extension(parsed_extensions, extension_certificate_authorities, authorities) &&
                !validate_certificate_authorities(authorities)) {
                return fail("malformed certificate_authorities extension");
            }
            const_byte_view filters{};
            if (tls_find_extension(parsed_extensions, extension_oid_filters, filters) &&
                !validate_oid_filters(filters)) {
                return fail("malformed oid_filters extension");
            }
            const_byte_view compress{};
            if (tls_find_extension(parsed_extensions, extension_compress_certificate, compress) &&
                (compress.empty() || compress[0] == 0 || compress[0] != compress.size() - 1 ||
                 (compress[0] % 2) != 0)) {
                return fail("malformed compress_certificate extension");
            }
            const_byte_view algorithms{};
            if (!tls_find_extension(parsed_extensions, extension_signature_algorithms, algorithms)) {
                return fail("CertificateRequest is missing signature_algorithms");
            }
            byte_reader algorithm_list(algorithms);
            const optional<uint16_t> algorithm_length = algorithm_list.read_be16();
            if (!algorithm_length) {
                return fail("malformed signature_algorithms in CertificateRequest");
            }
            const optional<const_byte_view> algorithm_values = algorithm_list.read_bytes(*algorithm_length);
            if (!algorithm_values || !algorithm_list.exhausted() || algorithm_values->empty() ||
                (algorithm_values->size() % 2) != 0) {
                return fail("malformed signature_algorithms in CertificateRequest");
            }
            const const_byte_view& values = *algorithm_values;
            client_cert_signature_algorithms_.clear();
            for (size_t offset = 0; offset + 1 < values.size(); offset += 2) {
                client_cert_signature_algorithms_.push_back(
                        static_cast<uint16_t>((values[offset] << 8) | values[offset + 1]));
            }
            client_cert_context_.assign(*context);
            client_cert_requested_ = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate) {
            byte_reader cert(message.view());
            const optional<uint8_t> context_length = cert.read_u8();
            if (!context_length) {
                return fail("malformed Certificate");
            }
            const optional<const_byte_view> context = cert.read_bytes(*context_length);
            const optional<uint32_t> list_length = cert.read_be24();
            if (!context || !list_length) {
                return fail("malformed Certificate");
            }
            const optional<const_byte_view> list = cert.read_bytes(*list_length);
            if (!list || !cert.exhausted()) {
                return fail("malformed Certificate");
            }
            byte_reader chain(*list);
            peer_ocsp_responses_.clear();
            bool ocsp_response_seen = false;
            while (!chain.exhausted()) {
                const optional<uint32_t> cert_length = chain.read_be24();
                if (!cert_length) {
                    return fail("malformed certificate chain");
                }
                const optional<const_byte_view> der = chain.read_bytes(*cert_length);
                if (!der) {
                    return fail("malformed certificate chain");
                }
                const optional<x509_cert> parsed = x509_cert::parse(*der);
                if (!parsed) {
                    return fail("failed to parse peer certificate", static_cast<uint8_t>(tls_alert::bad_certificate));
                }
                peer_chain_.push_back(*parsed);
                const optional<uint16_t> certificate_extensions_length = chain.read_be16();
                if (!certificate_extensions_length) {
                    return fail("malformed certificate extensions");
                }
                const optional<const_byte_view> certificate_extensions =
                        chain.read_bytes(*certificate_extensions_length);
                if (!certificate_extensions) {
                    return fail("malformed certificate extensions");
                }
                if (*certificate_extensions_length != 0) {
                    if (!config_->ocsp_stapling) {
                        return fail("unexpected certificate entry extension",
                                    static_cast<uint8_t>(tls_alert::unsupported_extension));
                    }
                    vector<tls_extension> entry_extensions;
                    if (!parse_extensions_strict(*certificate_extensions, entry_extensions)) {
                        return fail("malformed certificate entry extensions",
                                    static_cast<uint8_t>(tls_alert::decode_error));
                    }
                    if (entry_extensions.size() != 1 || entry_extensions[0].type != extension_status_request) {
                        return fail("unexpected certificate entry extension",
                                    static_cast<uint8_t>(tls_alert::unsupported_extension));
                    }
                    const_byte_view response{};
                    if (!parse_certificate_status(entry_extensions[0].value, response)) {
                        return fail("malformed status_request extension",
                                    static_cast<uint8_t>(tls_alert::decode_error));
                    }
                    const optional<ocsp_response> parsed_status = ocsp_response::parse(response);
                    if (!parsed_status) {
                        return fail("malformed OCSP response in certificate entry",
                                    static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
                    }
                    while (peer_ocsp_responses_.size() < peer_chain_.size()) {
                        peer_ocsp_responses_.push_back(ocsp_response());
                    }
                    peer_ocsp_responses_[peer_chain_.size() - 1] = *parsed_status;
                    ocsp_response_seen = true;
                }
            }
            if (peer_chain_.empty()) {
                return fail("server certificate list is empty");
            }
            if (ocsp_response_seen) {
                while (peer_ocsp_responses_.size() < peer_chain_.size()) {
                    peer_ocsp_responses_.push_back(ocsp_response());
                }
            } else {
                peer_ocsp_responses_.clear();
            }
            certificate_seen = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate_verify) {
            if (!certificate_seen) {
                return fail("CertificateVerify before Certificate");
            }
            byte_reader cv(message.view());
            const optional<uint16_t> scheme_code = cv.read_be16();
            const optional<uint16_t> signature_length = cv.read_be16();
            if (!scheme_code || !signature_length) {
                return fail("malformed CertificateVerify");
            }
            const optional<const_byte_view> signature = cv.read_bytes(*signature_length);
            if (!signature) {
                return fail("malformed CertificateVerify");
            }
            const optional<signature_algorithm> algorithm = signature_from_code(*scheme_code);
            if (!algorithm) {
                return fail("unsupported CertificateVerify algorithm");
            }
            const byte_vector digest = transcript_hash();
            const byte_vector content = make_certificate_verify_content("server", digest.view());
            const public_key leaf_key = peer_chain_.front().subject_public_key();
            if (!leaf_key.is_valid() || !leaf_key.verify(*algorithm, content.view(), *signature)) {
                return fail("CertificateVerify signature verification failed");
            }
            certificate_verify_seen = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_finished) {
            const byte_vector digest = transcript_hash();
            const byte_vector expected = tls_hmac(hash, server_finished_key.view(), digest.view());
            if (!constant_time_equal(expected.view(), message.view())) {
                return fail("server Finished verification failed");
            }
            append_transcript(make_handshake(type, message.view()));
            finished_seen = true;
        } else if (type == 0x14) {
            continue;
        } else {
            return fail("unexpected handshake message");
        }
    }
    if (!psk_accepted_ && certificate_seen && !certificate_verify_seen) {
        return fail("server CertificateVerify is missing", static_cast<uint8_t>(tls_alert::decrypt_error));
    }

    if (psk_accepted_) {
        if (peer_chain_.empty() &&
            (session_ == nullptr || !parse_peer_chain_der(session_->peer_certificates(), peer_chain_))) {
            return fail("invalid cached peer certificate chain");
        }
        peer_verified_ = true;
    } else if (config_->verify_peer) {
        if (!certificate_seen) {
            return fail("server certificate missing", static_cast<uint8_t>(tls_alert::bad_certificate));
        }
        if (!verify_server_certificate()) {
            return false;
        }
        peer_verified_ = true;
    }

    const byte_vector derived_master = tls13_derive_secret(hash, handshake_secret.view(), "derived", const_byte_view());
    const byte_vector master = tls_hkdf_extract(hash, derived_master.view(), zeros.view());
    master_secret_ = master;
    exporter_master_secret_ = tls13_derive_secret(hash, master.view(), "exp master", transcript_.view());
    const byte_vector client_ap = tls13_derive_secret(hash, master.view(), "c ap traffic", transcript_.view());
    const byte_vector server_ap = tls13_derive_secret(hash, master.view(), "s ap traffic", transcript_.view());
    read_app_secret_ = server_ap;
    write_app_secret_ = client_ap;

    if (client_cert_requested_ && !send_client_certificate13()) {
        return false;
    }

    const byte_vector client_finished_key =
            tls_hkdf_expand_label(hash, client_hs.view(), "finished", {}, tls_hash_size(hash));
    const byte_vector digest = transcript_hash();
    const byte_vector verify_data = tls_hmac(hash, client_finished_key.view(), digest.view());
    if (!send_handshake(handshake_finished, verify_data.view(), true)) {
        return false;
    }
    resumption_master_secret_ = tls13_derive_secret(hash, master.view(), "res master", transcript_.view());

    tls_traffic_keys client_app_keys{suite_,
                                     tls_hkdf_expand_label(hash, client_ap.view(), "key", {}, traits.key_length),
                                     tls_hkdf_expand_label(hash, client_ap.view(), "iv", {}, traits.iv_length)};
    tls_traffic_keys server_app_keys{suite_,
                                     tls_hkdf_expand_label(hash, server_ap.view(), "key", {}, traits.key_length),
                                     tls_hkdf_expand_label(hash, server_ap.view(), "iv", {}, traits.iv_length)};
    write_layer_.init(tls_version::tls_1_3, client_app_keys, false);
    read_layer_.init(tls_version::tls_1_3, server_app_keys, false);
    session_reused_ = psk_accepted_;
    established_ = true;
    return true;
}

bool ssl_context::tls_connection::select_client_certificate_signature(uint16_t& scheme_code,
                                                                      signature_algorithm& algorithm) const {
    if (config_ == nullptr || !config_->certificate_key.is_valid()) {
        return false;
    }
    uint16_t candidates[4]{};
    size_t count = 0;
    switch (config_->certificate_key.type()) {
        case public_key::algorithm::rsa:
            candidates[count++] = 0x0804;
            candidates[count++] = 0x0401;
            candidates[count++] = 0x0501;
            candidates[count++] = 0x0601;
            break;
        case public_key::algorithm::ec:
            candidates[count++] = 0x0403;
            candidates[count++] = 0x0503;
            candidates[count++] = 0x0603;
            break;
        case public_key::algorithm::ed25519:
            candidates[count++] = 0x0807;
            break;
    }
    for (size_t index = 0; index < count; ++index) {
        bool acceptable = client_cert_signature_algorithms_.empty();
        for (const uint16_t offered: client_cert_signature_algorithms_) {
            if (offered == candidates[index]) {
                acceptable = true;
                break;
            }
        }
        if (!acceptable) {
            continue;
        }
        const optional<signature_algorithm> parsed = signature_from_code(candidates[index]);
        if (!parsed) {
            continue;
        }
        scheme_code = candidates[index];
        algorithm = *parsed;
        return true;
    }
    return false;
}

bool ssl_context::tls_connection::send_client_certificate13() {
    const bool has_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
    const byte_vector body = make_certificate13(client_cert_context_.view(),
                                                has_certificate ? config_->certificate_chain : vector<x509_cert>());
    if (!send_handshake(handshake_certificate, body.view(), true)) {
        return false;
    }
    if (!has_certificate) {
        return true;
    }
    uint16_t scheme_code = 0;
    auto algorithm = signature_algorithm::rsa_pkcs1_sha256;
    if (!select_client_certificate_signature(scheme_code, algorithm)) {
        return fail("no mutually supported client certificate signature algorithm");
    }
    const byte_vector digest = transcript_hash();
    const byte_vector content = make_certificate_verify_content("client", digest.view());
    const byte_vector signature = config_->certificate_key.sign(algorithm, content.view());
    byte_vector certificate_verify;
    byte_writer cv_writer(certificate_verify);
    cv_writer.write_be16(scheme_code);
    cv_writer.write_be16(static_cast<uint16_t>(signature.size()));
    cv_writer.write_bytes(signature);
    client_certificate_sent_ = true;
    return send_handshake(handshake_certificate_verify, certificate_verify.view(), true);
}

bool ssl_context::tls_connection::handshake13_server() {
    byte_t message_type = 0;
    byte_vector client_hello;
    if (!read_handshake_message(message_type, client_hello)) {
        return false;
    }
    if (message_type != handshake_client_hello) {
        return fail("expected ClientHello");
    }
    const byte_vector first_client_hello_message = make_handshake(handshake_client_hello, client_hello);
    client_hello_fields hello_fields;
    if (!parse_client_hello_fields(client_hello.view(), hello_fields)) {
        return fail("malformed ClientHello");
    }
    if (hello_fields.legacy_version != tls12_version) {
        return fail("unsupported TLS 1.3 ClientHello legacy version",
                    static_cast<uint8_t>(tls_alert::protocol_version));
    }
    if (hello_fields.session_id.size() > 32) {
        return fail("malformed TLS 1.3 ClientHello session id");
    }
    if (hello_fields.compression.size() != 1 || hello_fields.compression[0] != 0) {
        return fail("TLS 1.3 ClientHello must offer only null compression");
    }

    vector<tls_cipher_suite> configured = config_->suites;
    if (configured.empty()) {
        configured.push_back(tls_cipher_suite::tls_aes_128_gcm_sha256);
        configured.push_back(tls_cipher_suite::tls_aes_256_gcm_sha384);
        configured.push_back(tls_cipher_suite::tls_chacha20_poly1305_sha256);
    }
    suite_ = tls_cipher_suite::tls_aes_128_gcm_sha256;
    bool suite_selected = false;
    for (const tls_cipher_suite candidate: configured) {
        if (cipher_traits(candidate).version != tls_version::tls_1_3) {
            continue;
        }
        for (size_t offset = 0; offset + 1 < hello_fields.suites.size(); offset += 2) {
            const auto offered =
                    static_cast<uint16_t>((hello_fields.suites[offset] << 8) | hello_fields.suites[offset + 1]);
            if (offered == static_cast<uint16_t>(candidate)) {
                suite_ = candidate;
                suite_selected = true;
                break;
            }
        }
        if (suite_selected) {
            break;
        }
    }
    if (!suite_selected) {
        return fail("no common cipher suite");
    }

    vector<tls_extension> hello_extensions;
    if (!parse_extensions_strict(hello_fields.extensions.view(), hello_extensions)) {
        return fail("malformed ClientHello extensions");
    }
    if (!validate_client_hello_extensions(hello_extensions)) {
        return false;
    }
    const_byte_view early_data_extension{};
    if (tls_find_extension(hello_extensions, extension_early_data, early_data_extension)) {
        return fail("early_data is not supported");
    }
    byte_vector peer_public;
    byte_vector preceding_transcript;
    const_byte_view initial_share{};
    const key_share_status initial_status = read_x25519_key_share(hello_extensions, initial_share);
    if (initial_status == key_share_status::unsupported) {
        return fail("unsupported key share group");
    }
    if (initial_status == key_share_status::absent) {
        if (!supported_groups_include_x25519(hello_extensions)) {
            return fail("no usable key share group");
        }
        byte_vector cookie;
        random_fill(cookie, 32);
        const byte_vector retry_body = make_hello_retry_request(hello_fields.session_id.view(), suite_, cookie.view());
        const byte_vector retry_message = make_handshake(handshake_server_hello, retry_body);
        if (!write_record(tls_content_type::handshake, retry_message.view())) {
            return false;
        }
        const byte_vector first_hash = tls_hash_digest(hash_for_suite(suite_), first_client_hello_message.view());
        preceding_transcript = make_message_hash(first_hash);
        preceding_transcript.insert(preceding_transcript.end(), retry_message);
        byte_t second_type = 0;
        byte_vector second_client_hello;
        if (!read_handshake_message(second_type, second_client_hello)) {
            return false;
        }
        if (second_type != handshake_client_hello) {
            return fail("expected second ClientHello after HelloRetryRequest");
        }
        client_hello_fields second_fields;
        if (!parse_client_hello_fields(second_client_hello.view(), second_fields)) {
            return fail("malformed second ClientHello");
        }
        if (second_fields.session_id.size() != hello_fields.session_id.size() ||
            !constant_time_equal(second_fields.session_id.view(), hello_fields.session_id.view())) {
            return fail("legacy_session_id changed after HelloRetryRequest");
        }
        vector<tls_extension> second_extensions;
        if (!parse_extensions_strict(second_fields.extensions.view(), second_extensions)) {
            return fail("malformed second ClientHello extensions");
        }
        if (!validate_client_hello_extensions(second_extensions)) {
            return false;
        }
        if (!client_hello_consistent(hello_fields, second_fields, hello_extensions, second_extensions)) {
            return fail("ClientHello changed after HelloRetryRequest");
        }
        const_byte_view echoed_cookie{};
        if (!tls_find_extension(second_extensions, extension_cookie, echoed_cookie) ||
            !constant_time_equal(echoed_cookie, cookie.view())) {
            return fail("HelloRetryRequest cookie mismatch");
        }
        const_byte_view retried_early_data{};
        if (tls_find_extension(second_extensions, extension_early_data, retried_early_data)) {
            return fail("early_data is not allowed after HelloRetryRequest");
        }
        const_byte_view retried_share{};
        if (read_x25519_key_share(second_extensions, retried_share) != key_share_status::usable) {
            return fail("missing x25519 key share after HelloRetryRequest");
        }
        peer_public.assign(retried_share);
        client_hello = move(second_client_hello);
        hello_fields = move(second_fields);
        hello_extensions = move(second_extensions);
    } else {
        peer_public.assign(initial_share);
    }
    {
        ocsp_requested_ = false;
        const_byte_view status_request{};
        if (tls_find_extension(hello_extensions, extension_status_request, status_request)) {
            bool requested = false;
            if (!parse_status_request_client_extension(status_request, requested)) {
                return fail("malformed status_request extension", static_cast<uint8_t>(tls_alert::decode_error));
            }
            ocsp_requested_ = requested;
        }
    }
    const_byte_view session = hello_fields.session_id.view();
    append_transcript(make_handshake(handshake_client_hello, client_hello.view()));
    transcript_.insert(transcript_.begin(), preceding_transcript);

    const_byte_view server_name{};
    if (tls_find_extension(hello_extensions, extension_server_name, server_name)) {
        string hostname;
        bool host_name_present = false;
        if (!parse_sni_server_name_list(server_name, hostname, host_name_present)) {
            return fail("malformed SNI extension", static_cast<uint8_t>(tls_alert::unrecognized_name));
        }
        if (host_name_present) {
            sni_hostname_ = hostname;
        }
    }
    if (!parse_client_signature_algorithms(hello_extensions)) {
        return false;
    }
    if (!client_signature_algorithms_present_) {
        return fail("missing signature_algorithms extension", static_cast<uint8_t>(tls_alert::handshake_failure));
    }
    select_server_credentials();
    const bool server_credentials_compatible = select_server_certificate(true);
    const_byte_view alpn_extension{};
    const bool alpn_offered = tls_find_extension(hello_extensions, extension_alpn, alpn_extension);
    bool alpn_valid = false;
    if (alpn_offered && !config_->alpn.empty()) {
        byte_reader alpn(alpn_extension);
        const optional<uint16_t> list_length = alpn.read_be16();
        const optional<const_byte_view> list =
                list_length ? alpn.read_bytes(*list_length) : optional<const_byte_view>();
        if (list_length && list && alpn.exhausted() && *list_length > 0) {
            byte_reader protocols(list->data(), list->size());
            alpn_valid = true;
            while (!protocols.exhausted()) {
                const optional<uint8_t> length = protocols.read_u8();
                const optional<const_byte_view> protocol =
                        length ? protocols.read_bytes(*length) : optional<const_byte_view>();
                if (!length || !protocol || protocol->empty()) {
                    alpn_valid = false;
                    break;
                }
                const string candidate(reinterpret_cast<const char*>(protocol->data()), protocol->size());
                for (const string& config: config_->alpn) {
                    if (config == candidate) {
                        alpn_ = candidate;
                        break;
                    }
                }
                if (!alpn_.empty()) {
                    break;
                }
            }
        }
    }
    if (alpn_offered && !config_->alpn.empty() && alpn_valid && alpn_.empty()) {
        return fail("no application protocol", static_cast<uint8_t>(tls_alert::no_application_protocol));
    }

    const tls_hash hash = hash_for_suite(suite_);
    size_t psk_data_offset = 0;
    size_t psk_data_length = 0;
    const bool psk_offered = locate_extension(hello_fields.extensions.view(), extension_pre_shared_key, psk_data_offset,
                                              psk_data_length);
    bool psk_dhe_ke = false;
    {
        const_byte_view modes{};
        if (tls_find_extension(hello_extensions, extension_psk_key_exchange_modes, modes)) {
            if (modes.empty() || static_cast<size_t>(modes[0]) + 1 != modes.size()) {
                return fail("malformed psk_key_exchange_modes");
            }
            for (size_t index = 1; index < modes.size(); ++index) {
                if (modes[index] == 1) {
                    psk_dhe_ke = true;
                    break;
                }
            }
        }
    }
    if (!selected_credentials_ && psk_offered && psk_dhe_ke && config_->session_reuse &&
        config_->ticket_key.size() == 32) {
        byte_reader psk_input(hello_fields.extensions.data() + psk_data_offset, psk_data_length);
        const optional<uint16_t> identities_length = psk_input.read_be16();
        if (!identities_length) {
            return fail("malformed pre_shared_key identities");
        }
        const optional<const_byte_view> identities = psk_input.read_bytes(*identities_length);
        if (!identities) {
            return fail("malformed pre_shared_key identities");
        }
        byte_reader identity_reader(*identities);
        const optional<uint16_t> identity_length = identity_reader.read_be16();
        const optional<const_byte_view> identity =
                identity_length ? identity_reader.read_bytes(*identity_length) : optional<const_byte_view>();
        const optional<uint32_t> ticket_age = identity ? identity_reader.read_be32() : optional<uint32_t>();
        if (identity_length && identity && ticket_age) {
            const optional<uint16_t> binders_length = psk_input.read_be16();
            if (!binders_length) {
                return fail("malformed pre_shared_key binders");
            }
            const optional<const_byte_view> binders = psk_input.read_bytes(*binders_length);
            if (!binders) {
                return fail("malformed pre_shared_key binders");
            }
            const optional<tls_session> ticket = open_ticket(*identity);
            byte_reader binder_reader(*binders);
            const optional<uint8_t> binder_length = binder_reader.read_u8();
            const optional<const_byte_view> binder =
                    binder_length ? binder_reader.read_bytes(*binder_length) : optional<const_byte_view>();
            if (binder_length && binder && ticket && ticket->resumable() &&
                hash_for_suite(ticket->cipher_suite()) == hash && *binder_length == tls_hash_size(hash)) {
                const bool client_auth_expected = config_->require_client_certificate || config_->verify_peer;
                const bool bound_to_client_certificate = !ticket->client_certificate_fingerprint().empty();
                const auto expected_age = time_cast<milliseconds>(system_clock::now() - ticket->created());
                const bool age_valid =
                        tls_ticket_age_valid(*ticket_age, ticket->age_add(), expected_age, ticket_age_window);
                const bool cached_identity_usable =
                        !client_auth_expected ||
                        inner::cached_client_chain_usable(*ticket, config_->trust_store, config_->verify_depth,
                                                          x509_purpose::client_auth);
                const size_t extensions_offset = client_hello.size() - hello_fields.extensions.size();
                const size_t prefix_end = extensions_offset + psk_data_offset + 2 + *identities_length;
                if (age_valid && client_auth_expected == bound_to_client_certificate && cached_identity_usable &&
                    prefix_end <= client_hello.size()) {
                    byte_vector prefix_data;
                    prefix_data.insert(prefix_data.end(), preceding_transcript);
                    const byte_vector header = make_handshake_header(handshake_client_hello, client_hello.size());
                    prefix_data.insert(prefix_data.end(), header);
                    prefix_data.insert(prefix_data.end(), client_hello.begin(),
                                       client_hello.begin() + static_cast<ptrdiff_t>(prefix_end));
                    const byte_vector zeros(tls_hash_size(hash), 0);
                    const byte_vector early_secret = tls_hkdf_extract(hash, zeros.view(), ticket->secret());
                    const byte_vector binder_key =
                            tls13_derive_secret(hash, early_secret.view(), "res binder", const_byte_view());
                    const byte_vector finished_key = tls_hkdf_expand_label(hash, binder_key.view(), "finished",
                                                                           const_byte_view(), tls_hash_size(hash));
                    const byte_vector digest = tls_hash_digest(hash, prefix_data.view());
                    const byte_vector expected = tls_hmac(hash, finished_key.view(), digest.view());
                    if (constant_time_equal(expected.view(), *binder)) {
                        psk_accepted_ = true;
                        pre_shared_key_.assign(ticket->secret());
                        const const_byte_view resumed_fingerprint = ticket->client_certificate_fingerprint();
                        resumed_client_cert_fingerprint_.assign(resumed_fingerprint);
                    }
                }
            }
        }
    }

    x25519_public_key peer_key{};
    for (size_t i = 0; i < 32; ++i) {
        peer_key[i] = peer_public[i];
    }
    const x25519_private_key server_private = x25519::generate_private();
    const x25519_public_key server_public = x25519::public_from_private(server_private);
    const x25519_public_key shared_array = x25519::exchange(server_private, peer_key);
    const byte_vector shared(shared_array.begin(), shared_array.end());

    const vector<x509_cert>& server_chain = server_certificate_chain();
    const private_key& server_key = server_certificate_key();
    const vector<byte_vector>& server_ocsp = server_ocsp_responses();
    if (ocsp_requested_ && !validate_server_ocsp_responses()) {
        return fail("configured OCSP stapling response is not valid for the selected certificate",
                    static_cast<uint8_t>(tls_alert::internal_error));
    }
    if (server_chain.empty() || !server_key.is_valid()) {
        return fail("server certificate is not configured");
    }
    if (!psk_accepted_ && !server_credentials_compatible) {
        return fail("no compatible server certificate", static_cast<uint8_t>(tls_alert::handshake_failure));
    }

    byte_vector server_random;
    random_fill(server_random, 32);
    byte_vector extensions_out;
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(tls13_version);
        const byte_vector ext = make_extension(extension_supported_versions, data);
        extensions_out.insert(extensions_out.end(), ext);
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(0x001d);
        data_writer.write_be16(32);
        data_writer.write_bytes(server_public);
        const byte_vector ext = make_extension(extension_key_share, data);
        extensions_out.insert(extensions_out.end(), ext);
    }
    if (psk_accepted_) {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(0);
        const byte_vector ext = make_extension(extension_pre_shared_key, data);
        extensions_out.insert(extensions_out.end(), ext);
    }
    byte_vector server_hello;
    byte_writer hello_writer(server_hello);
    hello_writer.write_be16(tls12_version);
    hello_writer.write_bytes(server_random);
    hello_writer.write_u8(static_cast<uint8_t>(session.size()));
    hello_writer.write_bytes(session);
    hello_writer.write_be16(static_cast<uint16_t>(suite_));
    hello_writer.write_u8(0);
    hello_writer.write_be16(static_cast<uint16_t>(extensions_out.size()));
    hello_writer.write_bytes(extensions_out);
    if (!send_handshake(handshake_server_hello, server_hello.view(), false)) {
        return false;
    }

    const byte_vector zeros(tls_hash_size(hash), 0);
    const byte_vector early_secret = tls_hkdf_extract(
            hash, zeros.view(), psk_accepted_ ? const_byte_view(pre_shared_key_.view()) : zeros.view());
    const byte_vector derived = tls13_derive_secret(hash, early_secret.view(), "derived", const_byte_view());
    const byte_vector handshake_secret = tls_hkdf_extract(hash, derived.view(), shared.view());
    const byte_vector client_hs =
            tls13_derive_secret(hash, handshake_secret.view(), "c hs traffic", transcript_.view());
    const byte_vector server_hs =
            tls13_derive_secret(hash, handshake_secret.view(), "s hs traffic", transcript_.view());
    const tls_cipher_traits traits = cipher_traits(suite_);
    tls_traffic_keys client_keys{suite_, tls_hkdf_expand_label(hash, client_hs.view(), "key", {}, traits.key_length),
                                 tls_hkdf_expand_label(hash, client_hs.view(), "iv", {}, traits.iv_length)};
    tls_traffic_keys server_keys{suite_, tls_hkdf_expand_label(hash, server_hs.view(), "key", {}, traits.key_length),
                                 tls_hkdf_expand_label(hash, server_hs.view(), "iv", {}, traits.iv_length)};
    read_layer_.init(tls_version::tls_1_3, client_keys, false);
    write_layer_.init(tls_version::tls_1_3, server_keys, false);
    encrypted_read_ = true;
    version_ = tls_version::tls_1_3;

    byte_vector encrypted_extensions;
    {
        byte_vector ee_extensions;
        if (!alpn_.empty()) {
            byte_vector list;
            byte_writer list_writer(list);
            list_writer.write_u8(static_cast<uint8_t>(alpn_.size()));
            list_writer.write_string(alpn_.view());
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(list.size()));
            data_writer.write_bytes(list);
            const byte_vector ext = make_extension(extension_alpn, data);
            ee_extensions.insert(ee_extensions.end(), ext.begin(), ext.end());
        }
        byte_writer ee_writer(encrypted_extensions);
        ee_writer.write_be16(static_cast<uint16_t>(ee_extensions.size()));
        ee_writer.write_bytes(ee_extensions);
    }
    if (!send_handshake(handshake_encrypted_extensions, encrypted_extensions.view(), true)) {
        return false;
    }

    if (config_->require_client_certificate || config_->verify_peer) {
        client_cert_requested_ = true;
        byte_vector request_extensions;
        {
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(10);
            for (const uint16_t code: {0x0804, 0x0403, 0x0807, 0x0401, 0x0503}) {
                data_writer.write_be16(code);
            }
            const byte_vector ext = make_extension(extension_signature_algorithms, data);
            request_extensions.insert(request_extensions.end(), ext);
        }
        byte_vector certificate_request;
        byte_writer request_writer(certificate_request);
        request_writer.write_u8(static_cast<uint8_t>(client_cert_context_.size()));
        request_writer.write_bytes(client_cert_context_);
        request_writer.write_be16(static_cast<uint16_t>(request_extensions.size()));
        request_writer.write_bytes(request_extensions);
        if (!send_handshake(handshake_certificate_request, certificate_request.view(), true)) {
            return false;
        }
    }

    if (!psk_accepted_) {
        vector<byte_vector> certificate_entry_extensions;
        certificate_entry_extensions.reserve(server_chain.size());
        for (size_t index = 0; index < server_chain.size(); ++index) {
            if (ocsp_requested_ && index < server_ocsp.size() && !server_ocsp[index].empty()) {
                const byte_vector& response = server_ocsp[index];
                const byte_vector status_body =
                        make_certificate_status_body(const_byte_view(response.data(), response.size()));
                certificate_entry_extensions.push_back(make_extension(extension_status_request, status_body));
            } else {
                certificate_entry_extensions.push_back(byte_vector());
            }
        }
        if (!send_handshake(handshake_certificate,
                            make_certificate13(const_byte_view(), server_chain, certificate_entry_extensions).view(),
                            true)) {
            return false;
        }
        uint16_t scheme_code = 0;
        auto algorithm = signature_algorithm::rsa_pkcs1_sha256;
        if (!select_server_signature_scheme(true, scheme_code, algorithm)) {
            return fail("unsupported signing algorithm");
        }
        const byte_vector digest = transcript_hash();
        const byte_vector content = make_certificate_verify_content("server", digest.view());
        const byte_vector signature = server_key.sign(algorithm, content.view());
        byte_vector certificate_verify;
        byte_writer cv_writer(certificate_verify);
        cv_writer.write_be16(scheme_code);
        cv_writer.write_be16(static_cast<uint16_t>(signature.size()));
        cv_writer.write_bytes(signature);
        if (!send_handshake(handshake_certificate_verify, certificate_verify.view(), true)) {
            return false;
        }
    }

    const byte_vector server_finished_key =
            tls_hkdf_expand_label(hash, server_hs.view(), "finished", {}, tls_hash_size(hash));
    const byte_vector server_digest = transcript_hash();
    const byte_vector finished = tls_hmac(hash, server_finished_key.view(), server_digest.view());
    if (!send_handshake(handshake_finished, finished.view(), true)) {
        return false;
    }

    const byte_vector derived_master = tls13_derive_secret(hash, handshake_secret.view(), "derived", const_byte_view());
    const byte_vector master = tls_hkdf_extract(hash, derived_master.view(), zeros.view());
    master_secret_ = master;
    exporter_master_secret_ = tls13_derive_secret(hash, master.view(), "exp master", transcript_.view());
    resumption_master_secret_ = tls13_derive_secret(hash, master.view(), "res master", transcript_.view());
    const byte_vector client_ap = tls13_derive_secret(hash, master.view(), "c ap traffic", transcript_.view());
    const byte_vector server_ap = tls13_derive_secret(hash, master.view(), "s ap traffic", transcript_.view());
    read_app_secret_ = client_ap;
    write_app_secret_ = server_ap;

    vector<x509_cert> client_chain;
    bool client_certificate_seen = false;
    bool client_certificate_verify_seen = false;
    bool resumed_client_certificate_mismatch = false;
    while (true) {
        byte_t type = 0;
        byte_vector message;
        if (!read_handshake_message(type, message)) {
            return false;
        }
        if (type == handshake_certificate) {
            byte_reader cert(message.view());
            const optional<uint8_t> context_length = cert.read_u8();
            if (!context_length) {
                return fail("malformed client Certificate");
            }
            const optional<const_byte_view> context = cert.read_bytes(*context_length);
            const optional<uint32_t> list_length = cert.read_be24();
            if (!context || !list_length) {
                return fail("malformed client Certificate");
            }
            const optional<const_byte_view> list = cert.read_bytes(*list_length);
            if (!list || !cert.exhausted()) {
                return fail("malformed client Certificate");
            }
            if (client_cert_requested_ && (context->size() != client_cert_context_.size() ||
                                           !constant_time_equal(*context, client_cert_context_.view()))) {
                return fail("client certificate context mismatch");
            }
            byte_reader chain(*list);
            while (!chain.exhausted()) {
                const optional<uint32_t> cert_length = chain.read_be24();
                if (!cert_length) {
                    return fail("malformed client certificate chain");
                }
                const optional<const_byte_view> der = chain.read_bytes(*cert_length);
                if (!der) {
                    return fail("malformed client certificate chain");
                }
                const optional<x509_cert> parsed = x509_cert::parse(*der);
                if (!parsed) {
                    return fail("failed to parse client certificate", static_cast<uint8_t>(tls_alert::bad_certificate));
                }
                client_chain.push_back(*parsed);
                const optional<uint16_t> certificate_extensions_length = chain.read_be16();
                if (!certificate_extensions_length) {
                    return fail("malformed client certificate extensions");
                }
                const optional<const_byte_view> certificate_extensions =
                        chain.read_bytes(*certificate_extensions_length);
                if (!certificate_extensions) {
                    return fail("malformed client certificate extensions");
                }
                if (*certificate_extensions_length != 0) {
                    return fail("unexpected client certificate entry extension");
                }
            }
            if (!verify_client_certificate(client_chain)) {
                return false;
            }
            if (psk_accepted_ && !resumed_client_cert_fingerprint_.empty() &&
                !constant_time_equal(client_cert_fingerprint_.view(), resumed_client_cert_fingerprint_.view())) {
                resumed_client_certificate_mismatch = true;
            }
            peer_chain_ = client_chain;
            client_certificate_seen = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate_verify) {
            if (!client_certificate_seen || client_chain.empty()) {
                return fail("client CertificateVerify without certificate");
            }
            byte_reader cv(message.view());
            const optional<uint16_t> scheme_code = cv.read_be16();
            const optional<uint16_t> signature_length = cv.read_be16();
            if (!scheme_code || !signature_length) {
                return fail("malformed client CertificateVerify");
            }
            const optional<const_byte_view> signature = cv.read_bytes(*signature_length);
            if (!signature) {
                return fail("malformed client CertificateVerify");
            }
            const optional<signature_algorithm> algorithm = signature_from_code(*scheme_code);
            if (!algorithm) {
                return fail("unsupported client CertificateVerify algorithm");
            }
            const byte_vector digest = transcript_hash();
            const byte_vector content = make_certificate_verify_content("client", digest.view());
            const public_key leaf_key = client_chain.front().subject_public_key();
            if (!leaf_key.is_valid() || !leaf_key.verify(*algorithm, content.view(), *signature)) {
                return fail("client CertificateVerify signature verification failed");
            }
            client_certificate_verify_seen = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_finished) {
            const byte_vector client_finished_key =
                    tls_hkdf_expand_label(hash, client_hs.view(), "finished", {}, tls_hash_size(hash));
            const byte_vector digest = transcript_hash();
            const byte_vector expected = tls_hmac(hash, client_finished_key.view(), digest.view());
            if (!constant_time_equal(expected.view(), message.view())) {
                return fail("client Finished verification failed");
            }
            append_transcript(make_handshake(type, message.view()));
            break;
        } else {
            return fail("unexpected client handshake message");
        }
    }
    if (client_cert_requested_ && !client_certificate_seen) {
        return fail("client certificate is required", static_cast<uint8_t>(tls_alert::certificate_required));
    }
    if (!client_chain.empty() && !client_certificate_verify_seen) {
        return fail("client CertificateVerify is required", static_cast<uint8_t>(tls_alert::decrypt_error));
    }
    if (resumed_client_certificate_mismatch) {
        return fail("client certificate does not match the resumed session");
    }

    tls_traffic_keys client_app_keys{suite_,
                                     tls_hkdf_expand_label(hash, client_ap.view(), "key", {}, traits.key_length),
                                     tls_hkdf_expand_label(hash, client_ap.view(), "iv", {}, traits.iv_length)};
    tls_traffic_keys server_app_keys{suite_,
                                     tls_hkdf_expand_label(hash, server_ap.view(), "key", {}, traits.key_length),
                                     tls_hkdf_expand_label(hash, server_ap.view(), "iv", {}, traits.iv_length)};
    read_layer_.init(tls_version::tls_1_3, client_app_keys, false);
    write_layer_.init(tls_version::tls_1_3, server_app_keys, false);
    session_reused_ = psk_accepted_;
    established_ = true;
    peer_verified_ = true;
    return issue_session_ticket();
}

bool ssl_context::tls_connection::connect() {
    if (!is_valid()) {
        return fail("connection is not initialized");
    }
    is_server_ = false;
    if (config_->verify_peer && peer_identity_.empty() && sni_hostname_.empty() && config_->sni.empty()) {
        return fail("server certificate identity is required");
    }
    const bool resume12 = config_->min_version == tls_version::tls_1_2 &&
                          config_->tls12_short_connection_acceleration && session_ && session_->resumable() &&
                          session_->version() == tls_version::tls_1_2 && cached_session_usable();
    if (config_->max_version == tls_version::tls_1_2 || resume12) {
        if (!handshake12_client()) {
            send_alert(2, failure_alert_);
            return false;
        }
        return true;
    }
    if (!handshake13_client()) {
        send_alert(2, failure_alert_);
        return false;
    }
    if (config_->session_reuse && !io_deadline_) {
        ::fd_set set;
        FD_ZERO(&set);
        FD_SET(fd_, &set);
        ::timeval timeout{0, 50000};
        if (::select(fd_ + 1, &set, nullptr, nullptr, &timeout) > 0) {
            (void) collect_post_handshake();
        }
    }
    return true;
}

bool ssl_context::tls_connection::accept_impl() {
    is_server_ = true;
    if (config_->max_version == tls_version::tls_1_2) {
        return handshake12_server();
    }
    byte_t type = 0;
    byte_vector client_hello;
    if (!read_handshake_message(type, client_hello)) {
        return false;
    }
    if (type != handshake_client_hello) {
        return fail("expected ClientHello");
    }
    const bool offers13 = [&]() {
        byte_reader hello(client_hello.view());
        const optional<uint16_t> legacy = hello.read_be16();
        const optional<const_byte_view> random = hello.read_bytes(32);
        const optional<uint8_t> session_length = hello.read_u8();
        if (!legacy || !random || !session_length) {
            return false;
        }
        if (!hello.skip(*session_length)) {
            return false;
        }
        const optional<uint16_t> suites_length = hello.read_be16();
        if (!suites_length) {
            return false;
        }
        const optional<const_byte_view> suites = hello.read_bytes(*suites_length);
        const optional<uint8_t> compression_length = hello.read_u8();
        if (!suites || !compression_length) {
            return false;
        }
        if (!hello.skip(*compression_length)) {
            return false;
        }
        const optional<uint16_t> extensions_length = hello.read_be16();
        if (!extensions_length) {
            return false;
        }
        const optional<const_byte_view> extensions = hello.read_bytes(*extensions_length);
        if (!extensions) {
            return false;
        }
        const_byte_view versions{};
        if (!find_extension(*extensions, extension_supported_versions, versions) || versions.size() < 3) {
            return false;
        }
        const size_t count = versions[0];
        for (size_t index = 1; index + 1 < versions.size() && index <= count; index += 2) {
            if (static_cast<uint16_t>((versions[index] << 8) | versions[index + 1]) == tls13_version) {
                return true;
            }
        }
        return false;
    }();
    if (!offers13 && config_->min_version == tls_version::tls_1_3) {
        return fail("TLS 1.3 is required by the server");
    }
    prefetched_type_ = type;
    prefetched_message_ = move(client_hello);
    has_prefetched_ = true;
    return offers13 ? handshake13_server() : handshake12_server();
}

void ssl_context::tls_connection::accept() {
    if (!accept_impl()) {
        send_alert(2, failure_alert_);
    }
}

void ssl_context::tls_connection::send_alert(const uint8_t level, const uint8_t description) noexcept {
    try {
        const byte_t alert[2] = {level, description};
        if (encrypted_read_) {
            const byte_vector sealed = write_layer_.seal(tls_content_type::alert, const_byte_view(alert, 2));
            if (!sealed.empty()) {
                const tls_content_type outer =
                        version_ == tls_version::tls_1_3 ? tls_content_type::application_data : tls_content_type::alert;
                (void) write_record(outer, sealed.view());
            }
            return;
        }
        (void) write_record(tls_content_type::alert, const_byte_view(alert, 2));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }
}

bool ssl_context::tls_connection::handshake12_client() {
    const x25519_private_key client_private = x25519::generate_private();
    const x25519_public_key client_public = x25519::public_from_private(client_private);
    byte_vector client_random;
    random_fill(client_random, 32);
    offered_tls13_ = false;

    if (config_->tls12_short_connection_acceleration && session_ && session_->resumable() &&
        session_->version() == tls_version::tls_1_2 && !session_->id().empty() && session_->id().size() <= 32 &&
        cached_session_usable()) {
        offered_session_id_.assign(session_->id().begin(), session_->id().end());
        pre_shared_key_.assign(session_->secret());
    }

    const vector<tls_cipher_suite> suites = tls12_client_suites();
    offered_suites_ = suites;
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be16(tls12_version);
    body_writer.write_bytes(client_random);
    body_writer.write_u8(static_cast<uint8_t>(offered_session_id_.size()));
    body_writer.write_bytes(offered_session_id_);
    body_writer.write_be16(static_cast<uint16_t>(suites.size() * 2));
    for (const tls_cipher_suite suite: suites) {
        body_writer.write_be16(static_cast<uint16_t>(suite));
    }
    body_writer.write_u8(1);
    body_writer.write_u8(0);

    byte_vector extensions;
    const string& hostname = !sni_hostname_.empty() ? sni_hostname_ : config_->sni;
    if (!hostname.empty()) {
        byte_vector name;
        byte_writer name_writer(name);
        name_writer.write_u8(0);
        name_writer.write_be16(static_cast<uint16_t>(hostname.size()));
        name_writer.write_string(hostname.view());
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_be16(static_cast<uint16_t>(name.size()));
        list_writer.write_bytes(name);
        const byte_vector ext = make_extension(extension_server_name, list);
        extensions.insert(extensions.end(), ext);
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(2);
        data_writer.write_be16(0x001d);
        const byte_vector ext = make_extension(extension_supported_groups, data);
        extensions.insert(extensions.end(), ext);
    }
    {
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(8);
        data_writer.write_be16(0x0401);
        data_writer.write_be16(0x0403);
        data_writer.write_be16(0x0804);
        data_writer.write_be16(0x0807);
        const byte_vector ext = make_extension(extension_signature_algorithms, data);
        extensions.insert(extensions.end(), ext);
    }
    {
        constexpr byte_t formats[2] = {1, 0};
        const byte_vector ext = make_extension(0x000b, byte_vector(formats, formats + 2));
        extensions.insert(extensions.end(), ext);
    }
    {
        const byte_vector ext = make_extension(0x0017, byte_vector());
        extensions.insert(extensions.end(), ext);
    }
    if (!config_->alpn.empty()) {
        byte_vector list;
        byte_writer list_writer(list);
        for (const string& protocol: config_->alpn) {
            list_writer.write_u8(static_cast<uint8_t>(protocol.size()));
            list_writer.write_string(protocol.view());
        }
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(list.size()));
        data_writer.write_bytes(list);
        const byte_vector ext = make_extension(extension_alpn, data);
        extensions.insert(extensions.end(), ext);
    }
    if (config_->ocsp_stapling) {
        const byte_vector ext = make_extension(extension_status_request, make_status_request_extension_data());
        extensions.insert(extensions.end(), ext);
    }
    body_writer.write_be16(static_cast<uint16_t>(extensions.size()));
    body_writer.write_bytes(extensions);
    if (!send_handshake(handshake_client_hello, body.view(), false)) {
        return false;
    }
    return handshake12_client_flight(client_private, client_public, client_random);
}

bool ssl_context::tls_connection::handshake12_client_flight(const x25519_private_key& client_private,
                                                            const x25519_public_key& client_public,
                                                            const byte_vector& client_random) {
    client_random_.assign(client_random);
    server_random_.clear();
    const bool resume_offered = config_->tls12_short_connection_acceleration && session_ && session_->resumable() &&
                                session_->version() == tls_version::tls_1_2 && !offered_session_id_.empty();
    byte_vector server_random;
    byte_vector server_key_exchange;
    bool got_hello = false;
    bool got_certificate = false;
    bool got_certificate_status = false;
    bool got_key_exchange = false;
    bool resumed = false;
    while (true) {
        byte_t type = 0;
        byte_vector message;
        if (!read_handshake_message(type, message)) {
            return false;
        }
        if (type == handshake_server_hello) {
            byte_reader hello(message.view());
            const optional<uint16_t> legacy = hello.read_be16();
            const optional<const_byte_view> random = hello.read_bytes(32);
            const optional<uint8_t> session_length = hello.read_u8();
            if (!legacy || !random || !session_length) {
                return fail("malformed TLS 1.2 ServerHello");
            }
            const optional<const_byte_view> session = hello.read_bytes(*session_length);
            const optional<uint16_t> cipher = hello.read_be16();
            const optional<uint8_t> compression = hello.read_u8();
            if (!session || !cipher || !compression) {
                return fail("malformed TLS 1.2 ServerHello");
            }
            const optional<uint16_t> server_extensions_length = hello.read_be16();
            if (!server_extensions_length) {
                return fail("malformed TLS 1.2 ServerHello");
            }
            const optional<const_byte_view> server_extensions = hello.read_bytes(*server_extensions_length);
            if (!server_extensions) {
                return fail("malformed TLS 1.2 ServerHello");
            }
            if (*legacy != tls12_version) {
                return fail("server selected an unsupported TLS legacy version",
                            static_cast<uint8_t>(tls_alert::protocol_version));
            }
            if (*compression != 0) {
                return fail("server selected a non-null compression method");
            }
            if (offered_tls13_ && has_tls12_downgrade_sentinel(*random)) {
                return fail("server selected TLS 1.2 with downgrade sentinel",
                            static_cast<uint8_t>(tls_alert::illegal_parameter));
            }
            suite_ = static_cast<tls_cipher_suite>(*cipher);
            {
                bool offered = false;
                for (const tls_cipher_suite candidate: offered_suites_) {
                    if (candidate == suite_) {
                        offered = true;
                        break;
                    }
                }
                if (!offered) {
                    return fail("server selected a cipher suite we did not offer");
                }
            }
            version_ = tls_version::tls_1_2;
            server_random.assign(*random);
            server_random_.assign(*random);
            negotiated_session_id_.assign(*session);
            const_byte_view alpn{};
            if (find_extension(*server_extensions, extension_alpn, alpn)) {
                string selected;
                if (!parse_alpn_selection(alpn, selected)) {
                    return fail("malformed ALPN extension");
                }
                if (!contains_string(config_->alpn, selected)) {
                    return fail("server selected an ALPN protocol we did not offer",
                                static_cast<uint8_t>(tls_alert::no_application_protocol));
                }
                alpn_ = selected;
            }
            const_byte_view ems_extension{};
            extended_master_secret_ = find_extension(*server_extensions, 0x0017, ems_extension);
            const_byte_view encrypt_then_mac{};
            if (find_extension(*server_extensions, extension_encrypt_then_mac, encrypt_then_mac)) {
                return fail("server sent an unrequested encrypt_then_mac extension",
                            static_cast<uint8_t>(tls_alert::unsupported_extension));
            }
            const_byte_view point_formats{};
            if (find_extension(*server_extensions, extension_ec_point_formats, point_formats) &&
                !ec_point_formats_allow_uncompressed(point_formats)) {
                return fail("server ec_point_formats does not include uncompressed");
            }
            got_hello = true;
            append_transcript(make_handshake(type, message.view()));
            if (resume_offered && !offered_session_id_.empty() && session->size() == offered_session_id_.size() &&
                constant_time_equal(*session, offered_session_id_.view()) && suite_ == session_->cipher_suite()) {
                resumed = true;
                break;
            }
        } else if (type == handshake_certificate) {
            byte_reader cert(message.view());
            const optional<uint32_t> list_length = cert.read_be24();
            if (!list_length) {
                return fail("malformed TLS 1.2 Certificate");
            }
            const optional<const_byte_view> list = cert.read_bytes(*list_length);
            if (!list) {
                return fail("malformed TLS 1.2 Certificate");
            }
            byte_reader chain(*list);
            while (!chain.exhausted()) {
                const optional<uint32_t> length = chain.read_be24();
                if (!length) {
                    return fail("malformed TLS 1.2 certificate list");
                }
                const optional<const_byte_view> der = chain.read_bytes(*length);
                if (!der) {
                    return fail("malformed TLS 1.2 certificate list");
                }
                const optional<x509_cert> parsed = x509_cert::parse(*der);
                if (!parsed) {
                    return fail("failed to parse peer certificate", static_cast<uint8_t>(tls_alert::bad_certificate));
                }
                peer_chain_.push_back(*parsed);
            }
            if (peer_chain_.empty()) {
                return fail("server certificate list is empty");
            }
            got_certificate = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate_status) {
            if (!config_->ocsp_stapling) {
                return fail("unexpected TLS 1.2 CertificateStatus",
                            static_cast<uint8_t>(tls_alert::unexpected_message));
            }
            if (!got_certificate) {
                return fail("CertificateStatus before Certificate",
                            static_cast<uint8_t>(tls_alert::unexpected_message));
            }
            if (got_certificate_status) {
                return fail("duplicate CertificateStatus", static_cast<uint8_t>(tls_alert::unexpected_message));
            }
            const_byte_view response{};
            if (!parse_certificate_status(message.view(), response)) {
                return fail("malformed CertificateStatus", static_cast<uint8_t>(tls_alert::decode_error));
            }
            const optional<ocsp_response> parsed_status = ocsp_response::parse(response);
            if (!parsed_status) {
                return fail("malformed CertificateStatus OCSP response",
                            static_cast<uint8_t>(tls_alert::bad_certificate_status_response));
            }
            peer_ocsp_responses_.clear();
            peer_ocsp_responses_.push_back(*parsed_status);
            got_certificate_status = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_server_key_exchange) {
            server_key_exchange = message;
            got_key_exchange = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_certificate_request) {
            byte_reader request(message.view());
            const optional<uint8_t> types_length = request.read_u8();
            if (!types_length) {
                return fail("malformed TLS 1.2 CertificateRequest");
            }
            const optional<const_byte_view> types = request.read_bytes(*types_length);
            const optional<uint16_t> algorithms_length = request.read_be16();
            if (!types || !algorithms_length) {
                return fail("malformed TLS 1.2 CertificateRequest");
            }
            const optional<const_byte_view> algorithms = request.read_bytes(*algorithms_length);
            const optional<uint16_t> authorities_length = request.read_be16();
            if (!algorithms || !authorities_length) {
                return fail("malformed TLS 1.2 CertificateRequest");
            }
            if (!request.skip(*authorities_length) || !request.exhausted()) {
                return fail("malformed TLS 1.2 CertificateRequest");
            }
            client_cert_signature_algorithms_.clear();
            if (*algorithms_length != 0) {
                if ((algorithms->size() % 2) != 0) {
                    return fail("malformed signature_algorithms in CertificateRequest");
                }
                const const_byte_view& values = *algorithms;
                for (size_t offset = 0; offset + 1 < values.size(); offset += 2) {
                    client_cert_signature_algorithms_.push_back(
                            static_cast<uint16_t>((values[offset] << 8) | values[offset + 1]));
                }
            }
            client_cert_requested_ = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_server_hello_done) {
            append_transcript(make_handshake(type, message.view()));
            break;
        } else if (type == handshake_finished) {
            continue;
        } else {
            return fail("unexpected TLS 1.2 handshake message");
        }
    }
    if (!got_hello) {
        return fail("missing TLS 1.2 ServerHello");
    }
    if (cipher_traits(suite_).version != tls_version::tls_1_2 || cipher_traits(suite_).key_length == 0) {
        return fail("unsupported TLS 1.2 cipher suite");
    }

    const tls_hash hash = hash_for_suite(suite_);
    const tls_cipher_traits traits = cipher_traits(suite_);
    const bool chacha = suite_ == tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256 ||
                        suite_ == tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256;
    const size_t iv_length = chacha ? 12 : 4;

    if (resumed) {
        if (session_ == nullptr) {
            return fail("resumed session is missing");
        }
        if (pre_shared_key_.size() != 48) {
            return fail("invalid resumption master secret");
        }
        if (extended_master_secret_ != session_->extended_master_secret()) {
            return fail("extended master secret mismatch on resumption");
        }
        if (!parse_peer_chain_der(session_->peer_certificates(), peer_chain_)) {
            return fail("invalid cached peer certificate chain");
        }
        const byte_vector master = pre_shared_key_;
        byte_vector expansion_seed = server_random;
        expansion_seed.insert(expansion_seed.end(), client_random);
        const byte_vector key_block = tls12_prf(hash, master.view(), "key expansion", expansion_seed.view(),
                                                traits.key_length * 2 + iv_length * 2);
        size_t offset = 0;
        tls_traffic_keys client_keys{suite_, byte_vector(), byte_vector()};
        tls_traffic_keys server_keys{suite_, byte_vector(), byte_vector()};
        client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
        offset = traits.key_length;
        server_keys.key.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                               key_block.begin() + static_cast<ptrdiff_t>(offset + traits.key_length));
        offset += traits.key_length;
        client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                              key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));
        offset += iv_length;
        server_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                              key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));

        tls_content_type ccs_type{};
        byte_vector ccs_payload;
        if (!read_record(ccs_type, ccs_payload) || ccs_type != tls_content_type::change_cipher_spec) {
            return fail("expected ChangeCipherSpec");
        }
        read_layer_.init(tls_version::tls_1_2, server_keys, false);
        encrypted_read_ = true;
        byte_t finished_type = 0;
        byte_vector server_finished;
        if (!read_handshake_message(finished_type, server_finished) || finished_type != handshake_finished) {
            return fail("expected server Finished");
        }
        const byte_vector expected = tls12_prf(hash, master.view(), "server finished", transcript_hash().view(), 12);
        if (!constant_time_equal(expected.view(), server_finished.view())) {
            return fail("server Finished verification failed");
        }
        append_transcript(make_handshake(handshake_finished, server_finished.view()));

        constexpr byte_t ccs = 1;
        if (!write_record(tls_content_type::change_cipher_spec, const_byte_view(&ccs, 1))) {
            return false;
        }
        write_layer_.init(tls_version::tls_1_2, client_keys, false);
        const byte_vector client_finished =
                tls12_prf(hash, master.view(), "client finished", transcript_hash().view(), 12);
        if (!send_handshake(handshake_finished, client_finished.view(), true)) {
            return false;
        }
        established_ = true;
        peer_verified_ = true;
        session_reused_ = true;
        master_secret_ = master;
        return true;
    }

    if (!got_certificate || !got_key_exchange) {
        return fail("incomplete TLS 1.2 server flight");
    }

    byte_reader ske(server_key_exchange.view());
    const optional<uint8_t> curve_type = ske.read_u8();
    const optional<uint16_t> named_curve = ske.read_be16();
    const optional<uint8_t> public_length = ske.read_u8();
    if (!curve_type || !named_curve || !public_length) {
        return fail("malformed ServerKeyExchange");
    }
    const optional<const_byte_view> server_public = ske.read_bytes(*public_length);
    const optional<uint16_t> signature_scheme = ske.read_be16();
    const optional<uint16_t> signature_length = ske.read_be16();
    if (!server_public || !signature_scheme || !signature_length) {
        return fail("malformed ServerKeyExchange");
    }
    const optional<const_byte_view> signature = ske.read_bytes(*signature_length);
    if (!signature) {
        return fail("malformed ServerKeyExchange");
    }
    if (*curve_type != 3) {
        return fail("malformed ServerKeyExchange");
    }
    if (*named_curve != 0x001d || server_public->size() != 32) {
        return fail("unsupported ECDHE group");
    }
    const optional<signature_algorithm> scheme = signature_from_code(*signature_scheme);
    if (!scheme) {
        return fail("unsupported ServerKeyExchange signature algorithm");
    }
    byte_vector signed_params;
    byte_writer signed_params_writer(signed_params);
    signed_params_writer.write_u8(*curve_type);
    signed_params_writer.write_be16(*named_curve);
    signed_params_writer.write_u8(*public_length);
    signed_params_writer.write_bytes(*server_public);
    byte_vector signed_data = client_random;
    signed_data.insert(signed_data.end(), server_random);
    signed_data.insert(signed_data.end(), signed_params);
    const public_key leaf_key = peer_chain_.front().subject_public_key();
    if (!leaf_key.is_valid() || !leaf_key.verify(*scheme, signed_data.view(), *signature)) {
        return fail("ServerKeyExchange signature verification failed");
    }

    x25519_public_key peer_key{};
    for (size_t i = 0; i < 32; ++i) {
        peer_key[i] = (*server_public)[i];
    }
    const x25519_public_key shared_array = x25519::exchange(client_private, peer_key);
    const byte_vector pre_master(shared_array.begin(), shared_array.end());

    uint16_t client_certificate_scheme = 0;
    auto client_certificate_algorithm = signature_algorithm::rsa_pkcs1_sha256;
    if (client_cert_requested_) {
        const bool has_certificate = !config_->certificate_chain.empty() && config_->certificate_key.is_valid();
        if (has_certificate &&
            !select_client_certificate_signature(client_certificate_scheme, client_certificate_algorithm)) {
            return fail("no mutually supported client certificate signature algorithm");
        }
        const byte_vector certificate_body =
                make_certificate12(has_certificate ? config_->certificate_chain : vector<x509_cert>());
        if (!send_handshake(handshake_certificate, certificate_body.view(), false)) {
            return false;
        }
        client_certificate_sent_ = has_certificate;
    }

    byte_vector client_key_exchange;
    byte_writer client_key_exchange_writer(client_key_exchange);
    client_key_exchange_writer.write_u8(32);
    client_key_exchange_writer.write_bytes(client_public);
    if (!send_handshake(handshake_client_key_exchange, client_key_exchange.view(), false)) {
        return false;
    }
    const byte_vector ems_session_hash = transcript_hash();

    if (client_certificate_sent_) {
        const byte_vector signature_bytes =
                config_->certificate_key.sign(client_certificate_algorithm, transcript_.view());
        byte_vector certificate_verify;
        byte_writer certificate_verify_writer(certificate_verify);
        certificate_verify_writer.write_be16(client_certificate_scheme);
        certificate_verify_writer.write_be16(static_cast<uint16_t>(signature_bytes.size()));
        certificate_verify_writer.write_bytes(signature_bytes);
        if (!send_handshake(handshake_certificate_verify, certificate_verify.view(), false)) {
            return false;
        }
    }

    byte_vector master_seed = client_random;
    master_seed.insert(master_seed.end(), server_random);
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(hash, pre_master.view(), "extended master secret", ems_session_hash.view(), 48)
                    : tls12_prf(hash, pre_master.view(), "master secret", master_seed.view(), 48);
    master_secret_ = master;
    byte_vector expansion_seed = server_random;
    expansion_seed.insert(expansion_seed.end(), client_random);
    const byte_vector key_block = tls12_prf(hash, master.view(), "key expansion", expansion_seed.view(),
                                            traits.key_length * 2 + iv_length * 2);
    size_t offset = 0;
    tls_traffic_keys client_keys{suite_, byte_vector(), byte_vector()};
    tls_traffic_keys server_keys{suite_, byte_vector(), byte_vector()};
    client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
    offset = traits.key_length;
    server_keys.key.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                           key_block.begin() + static_cast<ptrdiff_t>(offset + traits.key_length));
    offset += traits.key_length;
    client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                          key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));
    offset += iv_length;
    server_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                          key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));

    const byte_t ccs = 1;
    if (!write_record(tls_content_type::change_cipher_spec, const_byte_view(&ccs, 1))) {
        return false;
    }
    write_layer_.init(tls_version::tls_1_2, client_keys, false);
    const byte_vector client_finished = tls12_prf(hash, master.view(), "client finished", transcript_hash().view(), 12);
    if (!send_handshake(handshake_finished, client_finished.view(), true)) {
        return false;
    }

    // NOLINTNEXTLINE(cppcoreguidelines-init-variables)
    tls_content_type ccs_type;
    byte_vector ccs_payload;
    if (!read_record(ccs_type, ccs_payload) || ccs_type != tls_content_type::change_cipher_spec) {
        return fail("expected ChangeCipherSpec");
    }
    read_layer_.init(tls_version::tls_1_2, server_keys, false);
    encrypted_read_ = true;
    byte_t server_type = 0;
    byte_vector server_finished;
    while (true) {
        if (!read_handshake_message(server_type, server_finished)) {
            return false;
        }
        if (server_type == handshake_finished) {
            break;
        }
    }
    const byte_vector expected = tls12_prf(hash, master.view(), "server finished", transcript_hash().view(), 12);
    if (!constant_time_equal(expected.view(), server_finished.view())) {
        return fail("server Finished verification failed");
    }
    append_transcript(make_handshake(handshake_finished, server_finished.view()));
    established_ = true;
    peer_verified_ = !config_->verify_peer;
    if (config_->verify_peer) {
        if (!verify_server_certificate()) {
            return false;
        }
        peer_verified_ = true;
    }
    if (config_->tls12_short_connection_acceleration && negotiated_session_id_.size() == 32) {
        const auto configured = config_->session_timeout;
        constexpr auto cap = tls12_short_connection_session_lifetime_cap;
        const auto lifetime = configured.count() <= 0 || configured > cap ? cap : configured;
        byte_vector client_fingerprint;
        if (client_certificate_sent_) {
            client_fingerprint = current_client_certificate_fingerprint();
        }
        const optional<tls_session> session = tls_session::create(
                tls_version::tls_1_2, suite_, negotiated_session_id_.view(), master.view(), const_byte_view(),
                system_clock::now(), lifetime, extended_master_secret_, milliseconds{0}, client_fingerprint.view());
        if (session) {
            const tls_session stored = attach_peer_certificates(*session, peer_chain_);
            if (stored.is_valid()) {
                session_ = make_shared<tls_session>(attach_session_metadata(stored));
            }
        }
    }
    return true;
}

bool ssl_context::tls_connection::handshake12_server() {
    byte_t message_type = 0;
    byte_vector client_hello;
    if (!read_handshake_message(message_type, client_hello)) {
        return false;
    }
    if (message_type != handshake_client_hello) {
        return fail("expected ClientHello");
    }
    append_transcript(make_handshake(handshake_client_hello, client_hello.view()));

    byte_reader hello(client_hello.view());
    const optional<uint16_t> legacy = hello.read_be16();
    const optional<const_byte_view> client_random = hello.read_bytes(32);
    const optional<uint8_t> session_length = hello.read_u8();
    if (!legacy || !client_random || !session_length) {
        return fail("malformed ClientHello");
    }
    client_random_.assign(*client_random);
    server_random_.clear();
    const optional<const_byte_view> session = hello.read_bytes(*session_length);
    const optional<uint16_t> suites_length = hello.read_be16();
    if (!session || !suites_length) {
        return fail("malformed ClientHello");
    }
    const optional<const_byte_view> suites_data = hello.read_bytes(*suites_length);
    const optional<uint8_t> compression_length = hello.read_u8();
    if (!suites_data || !compression_length) {
        return fail("malformed ClientHello");
    }
    const optional<const_byte_view> compression_methods = hello.read_bytes(*compression_length);
    const optional<uint16_t> extensions_length = hello.read_be16();
    if (!compression_methods || !extensions_length) {
        return fail("malformed ClientHello");
    }
    const optional<const_byte_view> extensions = hello.read_bytes(*extensions_length);
    if (!extensions) {
        return fail("malformed ClientHello");
    }
    vector<tls_extension> hello_extensions;
    if (!parse_extensions_strict(*extensions, hello_extensions)) {
        return fail("malformed ClientHello extensions", static_cast<uint8_t>(tls_alert::decode_error));
    }
    if (*legacy != tls12_version) {
        return fail("unsupported TLS 1.2 ClientHello legacy version",
                    static_cast<uint8_t>(tls_alert::protocol_version));
    }
    if (!validate_client_hello_extensions(hello_extensions)) {
        return false;
    }
    {
        const_byte_view ignored{};
        const bool has_ecc_extensions = tls_find_extension(hello_extensions, extension_ec_point_formats, ignored) ||
                                        supported_groups_include_ecc_group(hello_extensions);
        if (has_ecc_extensions && !client_offers_ecc_suite(*suites_data)) {
            return fail("client sent elliptic-curve extensions without an ECC cipher suite",
                        static_cast<uint8_t>(tls_alert::illegal_parameter));
        }
    }
    if (*session_length > 32) {
        return fail("client session id is too long");
    }
    {
        bool null_compression = false;
        for (size_t index = 0; index < compression_methods->size(); ++index) {
            if ((*compression_methods)[index] == 0) {
                null_compression = true;
                break;
            }
        }
        if (!null_compression) {
            return fail("client does not offer null compression");
        }
    }
    offered_session_id_.assign(*session);
    const_byte_view ems_extension{};
    const bool client_offers_ems = find_extension(*extensions, 0x0017, ems_extension);
    extended_master_secret_ = client_offers_ems;
    const_byte_view renegotiation_info{};
    const bool client_offers_renegotiation =
            find_extension(*extensions, extension_renegotiation_info, renegotiation_info);
    if (client_offers_renegotiation && (renegotiation_info.size() != 1 || renegotiation_info[0] != 0)) {
        return fail("malformed renegotiation_info extension");
    }
    {
        ocsp_requested_ = false;
        const_byte_view status_request{};
        if (find_extension(*extensions, extension_status_request, status_request)) {
            bool requested = false;
            if (!parse_status_request_client_extension(status_request, requested)) {
                return fail("malformed status_request extension", static_cast<uint8_t>(tls_alert::decode_error));
            }
            ocsp_requested_ = requested;
        }
    }

    const_byte_view server_name{};
    if (find_extension(*extensions, extension_server_name, server_name)) {
        string hostname;
        bool host_name_present = false;
        if (!parse_sni_server_name_list(server_name, hostname, host_name_present)) {
            return fail("malformed SNI extension", static_cast<uint8_t>(tls_alert::unrecognized_name));
        }
        if (host_name_present) {
            sni_hostname_ = hostname;
        }
    }
    if (!parse_client_signature_algorithms(hello_extensions)) {
        return false;
    }
    select_server_credentials();
    const bool server_credentials_compatible = select_server_certificate(false);
    const_byte_view alpn_extension{};
    const bool alpn_offered = find_extension(*extensions, extension_alpn, alpn_extension);
    bool alpn_valid = false;
    if (alpn_offered && !config_->alpn.empty()) {
        byte_reader alpn(alpn_extension);
        const optional<uint16_t> list_length = alpn.read_be16();
        const optional<const_byte_view> list =
                list_length ? alpn.read_bytes(*list_length) : optional<const_byte_view>();
        if (list_length && list && alpn.exhausted() && *list_length > 0) {
            byte_reader protocols(list->data(), list->size());
            alpn_valid = true;
            while (!protocols.exhausted()) {
                const optional<uint8_t> length = protocols.read_u8();
                const optional<const_byte_view> protocol =
                        length ? protocols.read_bytes(*length) : optional<const_byte_view>();
                if (!length || !protocol || protocol->empty()) {
                    alpn_valid = false;
                    break;
                }
                const string candidate(reinterpret_cast<const char*>(protocol->data()), protocol->size());
                for (const string& configured: config_->alpn) {
                    if (configured == candidate) {
                        alpn_ = candidate;
                        break;
                    }
                }
                if (!alpn_.empty()) {
                    break;
                }
            }
        }
    }
    if (alpn_offered && !config_->alpn.empty() && alpn_valid && alpn_.empty()) {
        return fail("no application protocol", static_cast<uint8_t>(tls_alert::no_application_protocol));
    }

    shared_ptr<tls_session> resumed_session;
    if (config_->tls12_short_connection_acceleration && !session->empty()) {
        if (!selected_credentials_) {
            resumed_session = lookup_tls12_session(*session);
        }
        if (resumed_session) {
            bool suite_offered = false;
            for (size_t i = 0; i + 1 < suites_data->size(); i += 2) {
                if (static_cast<uint16_t>(((*suites_data)[i] << 8) | (*suites_data)[i + 1]) ==
                    static_cast<uint16_t>(resumed_session->cipher_suite())) {
                    suite_offered = true;
                    break;
                }
            }
            if (!suite_offered || resumed_session->extended_master_secret() != client_offers_ems) {
                resumed_session.reset();
            }
        }
    }

    if (resumed_session) {
        suite_ = resumed_session->cipher_suite();
        version_ = tls_version::tls_1_2;
        if (!parse_peer_chain_der(resumed_session->peer_certificates(), peer_chain_)) {
            return fail("invalid cached peer certificate chain");
        }
        byte_vector server_random;
        random_fill(server_random, 32);
        if (config_->max_version == tls_version::tls_1_3) {
            apply_tls12_downgrade_sentinel(server_random);
        }
        server_random_.assign(server_random);
        byte_vector resumed_extensions;
        if (extended_master_secret_) {
            const byte_vector ext = make_extension(0x0017, byte_vector());
            resumed_extensions.insert(resumed_extensions.end(), ext);
        }
        if (client_offers_renegotiation) {
            const byte_vector ext = make_extension(extension_renegotiation_info, byte_vector(1, 0));
            resumed_extensions.insert(resumed_extensions.end(), ext);
        }
        if (!alpn_.empty()) {
            byte_vector list;
            byte_writer list_writer(list);
            list_writer.write_u8(static_cast<uint8_t>(alpn_.size()));
            list_writer.write_string(alpn_.view());
            byte_vector data;
            byte_writer data_writer(data);
            data_writer.write_be16(static_cast<uint16_t>(list.size()));
            data_writer.write_bytes(list);
            const byte_vector ext = make_extension(extension_alpn, data);
            resumed_extensions.insert(resumed_extensions.end(), ext);
        }
        byte_vector server_hello;
        byte_writer hello_writer(server_hello);
        hello_writer.write_be16(tls12_version);
        hello_writer.write_bytes(server_random);
        hello_writer.write_u8(static_cast<uint8_t>(session->size()));
        hello_writer.write_bytes(*session);
        hello_writer.write_be16(static_cast<uint16_t>(suite_));
        hello_writer.write_u8(0);
        hello_writer.write_be16(static_cast<uint16_t>(resumed_extensions.size()));
        hello_writer.write_bytes(resumed_extensions);
        if (!send_handshake(handshake_server_hello, server_hello.view(), false)) {
            return false;
        }

        const byte_vector master(resumed_session->secret());
        if (master.size() != 48) {
            return fail("invalid resumption master secret");
        }
        master_secret_ = master;
        const tls_hash hash = hash_for_suite(suite_);
        const tls_cipher_traits traits = cipher_traits(suite_);
        const bool chacha = suite_ == tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256 ||
                            suite_ == tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256;
        const size_t iv_length = chacha ? 12 : 4;
        byte_vector expansion_seed(server_random);
        expansion_seed.insert(expansion_seed.end(), client_random->begin(), client_random->end());
        const byte_vector key_block = tls12_prf(hash, master.view(), "key expansion", expansion_seed.view(),
                                                traits.key_length * 2 + iv_length * 2);
        tls_traffic_keys client_keys{suite_, byte_vector(), byte_vector()};
        tls_traffic_keys server_keys{suite_, byte_vector(), byte_vector()};
        size_t offset = 0;
        client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
        offset = traits.key_length;
        server_keys.key.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                               key_block.begin() + static_cast<ptrdiff_t>(offset + traits.key_length));
        offset += traits.key_length;
        client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                              key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));
        offset += iv_length;
        server_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                              key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));

        constexpr byte_t ccs = 1;
        if (!write_record(tls_content_type::change_cipher_spec, const_byte_view(&ccs, 1))) {
            return false;
        }
        write_layer_.init(tls_version::tls_1_2, server_keys, false);
        const byte_vector server_finished =
                tls12_prf(hash, master.view(), "server finished", transcript_hash().view(), 12);
        if (!send_handshake(handshake_finished, server_finished.view(), true)) {
            return false;
        }

        tls_content_type ccs_type{};
        byte_vector ccs_payload;
        if (!read_record(ccs_type, ccs_payload) || ccs_type != tls_content_type::change_cipher_spec) {
            return fail("expected ChangeCipherSpec");
        }
        read_layer_.init(tls_version::tls_1_2, client_keys, false);
        encrypted_read_ = true;
        byte_t finished_type = 0;
        byte_vector client_finished;
        if (!read_handshake_message(finished_type, client_finished) || finished_type != handshake_finished) {
            return fail("expected client Finished");
        }
        const byte_vector expected = tls12_prf(hash, master.view(), "client finished", transcript_hash().view(), 12);
        if (!constant_time_equal(expected.view(), client_finished.view())) {
            return fail("client Finished verification failed");
        }
        append_transcript(make_handshake(handshake_finished, client_finished.view()));
        established_ = true;
        peer_verified_ = true;
        session_reused_ = true;
        return true;
    }

    const vector<x509_cert>& server_chain = server_certificate_chain();
    const private_key& server_key = server_certificate_key();
    const vector<byte_vector>& server_ocsp = server_ocsp_responses();
    if (ocsp_requested_ && !validate_server_ocsp_responses()) {
        return fail("configured OCSP stapling response is not valid for the selected certificate",
                    static_cast<uint8_t>(tls_alert::internal_error));
    }
    const vector<tls_cipher_suite> candidates = tls12_server_suites(server_key);
    bool selected = false;
    for (const tls_cipher_suite candidate: candidates) {
        for (size_t i = 0; i + 1 < suites_data->size(); i += 2) {
            if (static_cast<uint16_t>(((*suites_data)[i] << 8) | (*suites_data)[i + 1]) ==
                static_cast<uint16_t>(candidate)) {
                suite_ = candidate;
                selected = true;
                break;
            }
        }
        if (selected) {
            break;
        }
    }
    if (!selected) {
        return fail("no common TLS 1.2 cipher suite");
    }
    version_ = tls_version::tls_1_2;

    if (server_chain.empty() || !server_key.is_valid()) {
        return fail("server certificate is not configured");
    }
    if (!server_credentials_compatible) {
        return fail("no compatible server certificate", static_cast<uint8_t>(tls_alert::handshake_failure));
    }

    const x25519_private_key server_private = x25519::generate_private();
    const x25519_public_key server_public = x25519::public_from_private(server_private);
    byte_vector server_random;
    random_fill(server_random, 32);
    if (config_->max_version == tls_version::tls_1_3) {
        apply_tls12_downgrade_sentinel(server_random);
    }
    server_random_.assign(server_random);

    if (config_->tls12_short_connection_acceleration && !selected_credentials_) {
        random_fill(negotiated_session_id_, 32);
    }

    const bool staple_ocsp = ocsp_requested_ && !server_ocsp.empty() && !server_ocsp[0].empty();
    byte_vector sh_extensions;
    if (staple_ocsp) {
        const byte_vector ext = make_extension(extension_status_request, byte_vector());
        sh_extensions.insert(sh_extensions.end(), ext);
    }
    if (client_offers_ems) {
        const byte_vector ext = make_extension(0x0017, byte_vector());
        sh_extensions.insert(sh_extensions.end(), ext);
    }
    if (client_offers_renegotiation) {
        const byte_vector ext = make_extension(extension_renegotiation_info, byte_vector(1, 0));
        sh_extensions.insert(sh_extensions.end(), ext);
    }
    if (!alpn_.empty()) {
        byte_vector list;
        byte_writer list_writer(list);
        list_writer.write_u8(static_cast<uint8_t>(alpn_.size()));
        list_writer.write_string(alpn_.view());
        byte_vector data;
        byte_writer data_writer(data);
        data_writer.write_be16(static_cast<uint16_t>(list.size()));
        data_writer.write_bytes(list);
        const byte_vector ext = make_extension(extension_alpn, data);
        sh_extensions.insert(sh_extensions.end(), ext);
    }
    byte_vector server_hello;
    byte_writer hello_writer(server_hello);
    hello_writer.write_be16(tls12_version);
    hello_writer.write_bytes(server_random);
    hello_writer.write_u8(static_cast<uint8_t>(negotiated_session_id_.size()));
    hello_writer.write_bytes(negotiated_session_id_);
    hello_writer.write_be16(static_cast<uint16_t>(suite_));
    hello_writer.write_u8(0);
    hello_writer.write_be16(static_cast<uint16_t>(sh_extensions.size()));
    hello_writer.write_bytes(sh_extensions);
    if (!send_handshake(handshake_server_hello, server_hello.view(), false)) {
        return false;
    }

    if (!send_handshake(handshake_certificate, make_certificate12(server_chain).view(), false)) {
        return false;
    }
    if (staple_ocsp) {
        const byte_vector& response = server_ocsp[0];
        const byte_vector status_body = make_certificate_status_body(const_byte_view(response.data(), response.size()));
        if (!send_handshake(handshake_certificate_status, status_body.view(), false)) {
            return false;
        }
    }

    byte_vector params;
    byte_writer params_writer(params);
    params_writer.write_u8(3);
    params_writer.write_be16(0x001d);
    params_writer.write_u8(32);
    params_writer.write_bytes(server_public);
    byte_vector signed_data;
    signed_data.assign(*client_random);
    signed_data.insert(signed_data.end(), server_random);
    signed_data.insert(signed_data.end(), params);
    uint16_t scheme_code = 0;
    auto scheme = signature_algorithm::rsa_pkcs1_sha256;
    if (!select_server_signature_scheme(false, scheme_code, scheme)) {
        return fail("unsupported server signature algorithm");
    }
    const byte_vector signature = server_key.sign(scheme, signed_data.view());
    byte_vector server_key_exchange = params;
    byte_writer ske_writer(server_key_exchange);
    ske_writer.write_be16(scheme_code);
    ske_writer.write_be16(static_cast<uint16_t>(signature.size()));
    ske_writer.write_bytes(signature);
    if (!send_handshake(handshake_server_key_exchange, server_key_exchange.view(), false)) {
        return false;
    }

    const bool request_client_certificate = config_->require_client_certificate || config_->verify_peer;
    if (request_client_certificate) {
        client_cert_requested_ = true;
        byte_vector certificate_request;
        byte_writer cr_writer(certificate_request);
        byte_vector types;
        byte_writer types_writer(types);
        types_writer.write_u8(2);
        types_writer.write_u8(1);
        types_writer.write_u8(64);
        cr_writer.write_u8(static_cast<uint8_t>(types.size()));
        cr_writer.write_bytes(types);
        byte_vector algorithms;
        byte_writer alg_writer(algorithms);
        alg_writer.write_be16(12);
        alg_writer.write_be16(0x0401);
        alg_writer.write_be16(0x0403);
        alg_writer.write_be16(0x0501);
        alg_writer.write_be16(0x0503);
        alg_writer.write_be16(0x0804);
        alg_writer.write_be16(0x0807);
        cr_writer.write_be16(static_cast<uint16_t>(algorithms.size()));
        cr_writer.write_bytes(algorithms);
        cr_writer.write_be16(0);
        if (!send_handshake(handshake_certificate_request, certificate_request.view(), false)) {
            return false;
        }
    }

    if (!send_handshake(handshake_server_hello_done, const_byte_view(), false)) {
        return false;
    }

    vector<x509_cert> client_chain;
    bool client_certificate_seen = false;
    bool got_client_key_exchange = false;
    byte_vector client_key_exchange;
    while (!got_client_key_exchange) {
        byte_t type = 0;
        byte_vector message;
        if (!read_handshake_message(type, message)) {
            return false;
        }
        if (type == handshake_certificate) {
            if (!request_client_certificate) {
                return fail("unexpected client Certificate");
            }
            byte_reader cert(message.view());
            const optional<uint32_t> list_length = cert.read_be24();
            if (!list_length) {
                return fail("malformed client Certificate");
            }
            const optional<const_byte_view> list = cert.read_bytes(*list_length);
            if (!list) {
                return fail("malformed client Certificate");
            }
            byte_reader chain(*list);
            while (!chain.exhausted()) {
                const optional<uint32_t> length = chain.read_be24();
                if (!length) {
                    return fail("malformed client certificate list");
                }
                const optional<const_byte_view> der = chain.read_bytes(*length);
                if (!der) {
                    return fail("malformed client certificate list");
                }
                const optional<x509_cert> parsed = x509_cert::parse(*der);
                if (!parsed) {
                    return fail("failed to parse client certificate", static_cast<uint8_t>(tls_alert::bad_certificate));
                }
                client_chain.push_back(*parsed);
            }
            if (!verify_client_certificate(client_chain)) {
                return false;
            }
            peer_chain_ = client_chain;
            client_certificate_seen = true;
            append_transcript(make_handshake(type, message.view()));
        } else if (type == handshake_client_key_exchange) {
            client_key_exchange = message;
            got_client_key_exchange = true;
            append_transcript(make_handshake(type, message.view()));
        } else {
            return fail("unexpected client handshake message");
        }
    }
    if (request_client_certificate && !client_certificate_seen) {
        return fail("client certificate is required");
    }
    const byte_vector ems_session_hash = extended_master_secret_ ? transcript_hash() : byte_vector();

    byte_reader cke(client_key_exchange.view());
    const optional<uint8_t> public_length = cke.read_u8();
    if (!public_length) {
        return fail("malformed ClientKeyExchange");
    }
    const optional<const_byte_view> client_public_view = cke.read_bytes(*public_length);
    if (!client_public_view) {
        return fail("malformed ClientKeyExchange");
    }

    if (!client_chain.empty()) {
        byte_t type = 0;
        byte_vector message;
        if (!read_handshake_message(type, message) || type != handshake_certificate_verify) {
            return fail("expected client CertificateVerify");
        }
        byte_reader cv(message.view());
        const optional<uint16_t> client_scheme_code = cv.read_be16();
        const optional<uint16_t> client_signature_length = cv.read_be16();
        if (!client_scheme_code || !client_signature_length) {
            return fail("malformed client CertificateVerify");
        }
        const optional<const_byte_view> client_signature = cv.read_bytes(*client_signature_length);
        if (!client_signature) {
            return fail("malformed client CertificateVerify");
        }
        const optional<signature_algorithm> client_algorithm = signature_from_code(*client_scheme_code);
        if (!client_algorithm) {
            return fail("unsupported client CertificateVerify algorithm");
        }
        const public_key leaf_key = client_chain.front().subject_public_key();
        if (!leaf_key.is_valid() || !leaf_key.verify(*client_algorithm, transcript_.view(), *client_signature)) {
            return fail("client CertificateVerify signature verification failed");
        }
        append_transcript(make_handshake(type, message.view()));
    }

    x25519_public_key client_public_key{};
    for (size_t i = 0; i < 32 && i < client_public_view->size(); ++i) {
        client_public_key[i] = (*client_public_view)[i];
    }
    const x25519_public_key shared_array = x25519::exchange(server_private, client_public_key);
    const byte_vector pre_master(shared_array.begin(), shared_array.end());

    const tls_hash hash = hash_for_suite(suite_);
    byte_vector master_seed(*client_random);
    master_seed.insert(master_seed.end(), server_random);
    const byte_vector master =
            extended_master_secret_
                    ? tls12_prf(hash, pre_master.view(), "extended master secret", ems_session_hash.view(), 48)
                    : tls12_prf(hash, pre_master.view(), "master secret", master_seed.view(), 48);
    master_secret_ = master;
    const tls_cipher_traits traits = cipher_traits(suite_);
    const bool chacha = suite_ == tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256 ||
                        suite_ == tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256;
    const size_t iv_length = chacha ? 12 : 4;
    byte_vector expansion_seed(server_random);
    expansion_seed.insert(expansion_seed.end(), *client_random);
    const byte_vector key_block = tls12_prf(hash, master.view(), "key expansion", expansion_seed.view(),
                                            traits.key_length * 2 + iv_length * 2);
    size_t offset = 0;
    tls_traffic_keys client_keys{suite_, byte_vector(), byte_vector()};
    tls_traffic_keys server_keys{suite_, byte_vector(), byte_vector()};
    client_keys.key.assign(key_block.begin(), key_block.begin() + static_cast<ptrdiff_t>(traits.key_length));
    offset = traits.key_length;
    server_keys.key.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                           key_block.begin() + static_cast<ptrdiff_t>(offset + traits.key_length));
    offset += traits.key_length;
    client_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                          key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));
    offset += iv_length;
    server_keys.iv.assign(key_block.begin() + static_cast<ptrdiff_t>(offset),
                          key_block.begin() + static_cast<ptrdiff_t>(offset + iv_length));

    tls_content_type ccs_type{};
    byte_vector ccs_payload;
    if (!read_record(ccs_type, ccs_payload) || ccs_type != tls_content_type::change_cipher_spec) {
        return fail("expected ChangeCipherSpec");
    }
    read_layer_.init(tls_version::tls_1_2, client_keys, false);
    encrypted_read_ = true;
    byte_t finished_type = 0;
    byte_vector client_finished;
    if (!read_handshake_message(finished_type, client_finished) || finished_type != handshake_finished) {
        return fail("expected client Finished");
    }
    const byte_vector expected = tls12_prf(hash, master.view(), "client finished", transcript_hash().view(), 12);
    if (!constant_time_equal(expected.view(), client_finished.view())) {
        return fail("client Finished verification failed");
    }
    append_transcript(make_handshake(handshake_finished, client_finished.view()));

    const byte_t ccs = 1;
    if (!write_record(tls_content_type::change_cipher_spec, const_byte_view(&ccs, 1))) {
        return false;
    }
    write_layer_.init(tls_version::tls_1_2, server_keys, false);
    const byte_vector server_finished = tls12_prf(hash, master.view(), "server finished", transcript_hash().view(), 12);
    if (!send_handshake(handshake_finished, server_finished.view(), true)) {
        return false;
    }
    established_ = true;
    peer_verified_ = true;
    if (config_->tls12_short_connection_acceleration && negotiated_session_id_.size() == 32) {
        store_tls12_session(negotiated_session_id_.view(), master.view(), extended_master_secret_,
                            client_cert_fingerprint_.view(), peer_chain_);
    }
    return true;
}

NEFORCE_END_NAMESPACE__
