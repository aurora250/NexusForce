#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/network/http/http3/quic_tls13.hpp>
#include <openssl/rand.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr byte_t handshake_client_hello = 1;
    constexpr byte_t handshake_server_hello = 2;
    constexpr byte_t handshake_encrypted_extensions = 8;
    constexpr byte_t handshake_certificate = 11;
    constexpr byte_t handshake_certificate_verify = 15;
    constexpr byte_t handshake_finished = 20;

    constexpr uint16_t extension_server_name = 0x0000;
    constexpr uint16_t extension_supported_groups = 0x000a;
    constexpr uint16_t extension_signature_algorithms = 0x000d;
    constexpr uint16_t extension_alpn = 0x0010;
    constexpr uint16_t extension_supported_versions = 0x002b;
    constexpr uint16_t extension_key_share = 0x0033;
    constexpr uint16_t extension_quic_transport_parameters = 0x0039;
    constexpr uint16_t group_x25519 = 0x001d;

    uint16_t read_u16(const byte_t* data) { return static_cast<uint16_t>((data[0] << 8) | data[1]); }

    uint32_t read_u24(const byte_t* data) {
        return (static_cast<uint32_t>(data[0]) << 16) | (static_cast<uint32_t>(data[1]) << 8) | data[2];
    }

    void random_bytes(byte_vector& output, const size_t length) {
        output.resize(length);
        if (length > 0) {
            RAND_bytes(output.data(), static_cast<int>(length));
        }
    }

    byte_vector handshake_message(const byte_t type, const byte_vector& body) {
        byte_vector output;
        byte_writer writer(output);
        writer.write_u8(type);
        writer.write_be24(static_cast<uint32_t>(body.size()));
        writer.write_bytes(body);
        return output;
    }

    void extension(byte_vector& extensions, const uint16_t type, const byte_vector& data) {
        byte_writer writer(extensions);
        writer.write_be16(type);
        writer.write_be16(static_cast<uint16_t>(data.size()));
        writer.write_bytes(data);
    }

    byte_vector make_alpn(const string& protocol) {
        byte_vector data;
        byte_writer writer(data);
        writer.write_be16(static_cast<uint16_t>(protocol.size() + 1));
        writer.write_u8(static_cast<uint8_t>(protocol.size()));
        writer.write_string(protocol.view());
        return data;
    }

    bool parse_extensions(const byte_t* data, size_t size, const uint16_t wanted, byte_vector& value) {
        size_t offset = 0;
        while (offset + 4 <= size) {
            const uint16_t type = read_u16(data + offset);
            const uint16_t length = read_u16(data + offset + 2);
            offset += 4;
            if (offset + length > size) {
                return false;
            }
            if (type == wanted) {
                value.assign(data + offset, data + offset + length);
                return true;
            }
            offset += length;
        }
        return false;
    }

    bool split_handshake(string_view flight, vector<byte_vector>& messages) {
        size_t offset = 0;
        while (offset < flight.size()) {
            if (offset + 4 > flight.size()) {
                return false;
            }
            const auto* data = reinterpret_cast<const byte_t*>(flight.data()) + offset;
            const uint32_t length = read_u24(data + 1);
            if (offset + 4 + length > flight.size()) {
                return false;
            }
            messages.emplace_back(data, data + 4 + length);
            offset += 4 + length;
        }
        return true;
    }

    bool parse_server_hello(string_view message, byte_vector& peer_key) {
        if (message.size() < 4 + 2 + 32) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        size_t offset = 4 + 2 + 32;
        const uint8_t session_length = data[offset++];
        offset += session_length;
        if (offset + 3 > message.size()) {
            return false;
        }
        offset += 2; // cipher suite
        offset += 1; // compression
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t extensions_length = read_u16(data + offset);
        offset += 2;
        byte_vector key_share;
        if (!parse_extensions(data + offset, std::min<size_t>(extensions_length, message.size() - offset),
                              extension_key_share, key_share)) {
            return false;
        }
        if (key_share.size() < 4) {
            return false;
        }
        const uint16_t key_length = read_u16(key_share.data() + 2);
        if (key_length != 32 || key_share.size() < static_cast<size_t>(4 + key_length)) {
            return false;
        }
        peer_key.assign(key_share.begin() + 4, key_share.begin() + 4 + key_length);
        return true;
    }

    bool parse_client_hello(string_view message, byte_vector& peer_key, byte_vector& transport_parameters) {
        if (message.size() < 4 + 2 + 32) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        size_t offset = 4 + 2 + 32;
        const uint8_t session_length = data[offset++];
        offset += session_length;
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t cipher_length = read_u16(data + offset);
        offset += 2 + cipher_length;
        if (offset + 1 > message.size()) {
            return false;
        }
        const uint8_t compression_length = data[offset++];
        offset += compression_length;
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t extensions_length = read_u16(data + offset);
        offset += 2;
        const byte_t* extensions = data + offset;
        const size_t available = std::min<size_t>(extensions_length, message.size() - offset);

        byte_vector key_share;
        if (!parse_extensions(extensions, available, extension_key_share, key_share) || key_share.size() < 4) {
            return false;
        }
        const uint16_t key_length = read_u16(key_share.data() + 4);
        if (key_length != 32 || key_share.size() < static_cast<size_t>(6 + key_length)) {
            return false;
        }
        peer_key.assign(key_share.begin() + 6, key_share.begin() + 6 + key_length);
        parse_extensions(extensions, available, extension_quic_transport_parameters, transport_parameters);
        return true;
    }

    byte_vector certificate_from_flight(string_view message) {
        if (message.size() < 4 + 2) {
            return {};
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        size_t offset = 4;
        const uint16_t context_length = read_u16(data + offset);
        offset += 2 + context_length;
        if (offset + 3 > message.size()) {
            return {};
        }
        offset += 3; // certificate_list length
        if (offset + 3 > message.size()) {
            return {};
        }
        const uint32_t cert_length = read_u24(data + offset);
        offset += 3;
        if (offset + cert_length > message.size()) {
            return {};
        }
        return byte_vector(data + offset, data + offset + cert_length);
    }

    byte_vector certificate_verify_content(const byte_vector& transcript_hash) {
        byte_vector content(64, 0x20);
        constexpr string_view context = "TLS 1.3, server CertificateVerify";
        content.insert(content.end(), context.data(), context.data() + content.size());
        content.push_back(0);
        content.insert(content.end(), transcript_hash.begin(), transcript_hash.end());
        return content;
    }

    byte_vector finished_message(const byte_vector& verify_data) {
        const byte_vector& body = verify_data;
        return handshake_message(handshake_finished, body);
    }
} // namespace


quic_tls13_client::quic_tls13_client(quic_tls13_config config) :
config_(move(config)) {}

byte_vector quic_tls13_client::make_client_hello() {
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be16(0x0303);
    byte_vector random;
    random_bytes(random, 32);
    body_writer.write_bytes(random);

    byte_vector session_id;
    random_bytes(session_id, 32);
    body_writer.write_u8(static_cast<uint8_t>(session_id.size()));
    body_writer.write_bytes(session_id);

    body_writer.write_be16(2);
    body_writer.write_be16(0x1301);
    body_writer.write_u8(1);
    body_writer.write_u8(0);

    byte_vector extensions;
    byte_vector server_name;
    byte_writer server_name_writer(server_name);
    server_name_writer.write_be16(1 + 2 + 9);
    server_name_writer.write_u8(0);
    server_name_writer.write_be16(9);
    constexpr string_view host = "localhost";
    server_name_writer.write_string(host);
    extension(extensions, extension_server_name, server_name);

    byte_vector groups;
    byte_writer groups_writer(groups);
    groups_writer.write_be16(2);
    groups_writer.write_be16(group_x25519);
    extension(extensions, extension_supported_groups, groups);

    byte_vector signature_algorithms;
    byte_writer signature_algorithms_writer(signature_algorithms);
    signature_algorithms_writer.write_be16(4);
    signature_algorithms_writer.write_be16(0x0804);
    signature_algorithms_writer.write_be16(0x0403);
    extension(extensions, extension_signature_algorithms, signature_algorithms);

    extension(extensions, extension_alpn, make_alpn(config_.alpn));

    byte_vector versions;
    byte_writer versions_writer(versions);
    versions_writer.write_u8(2);
    versions_writer.write_be16(0x0304);
    extension(extensions, extension_supported_versions, versions);

    if (!quic_x25519_keypair(private_key_, public_key_)) {
        NEFORCE_THROW_EXCEPTION(quic_tls13_exception("X25519 key generation failed"));
    }
    byte_vector key_share;
    byte_writer key_share_writer(key_share);
    key_share_writer.write_be16(36);
    key_share_writer.write_be16(group_x25519);
    key_share_writer.write_be16(32);
    key_share_writer.write_bytes(public_key_);
    extension(extensions, extension_key_share, key_share);

    if (!config_.transport_parameters.empty()) {
        extension(extensions, extension_quic_transport_parameters, config_.transport_parameters);
    }

    body_writer.write_be16(static_cast<uint16_t>(extensions.size()));
    body_writer.write_bytes(extensions);
    client_hello_ = handshake_message(handshake_client_hello, body);
    transcript_ = client_hello_;
    return client_hello_;
}

bool quic_tls13_client::accept_server_hello(const string_view server_hello) {
    byte_vector peer_key;
    if (!parse_server_hello(server_hello, peer_key)) {
        return false;
    }
    transcript_.insert(transcript_.end(), server_hello.begin(), server_hello.end());
    const byte_vector hello_hash = quic_sha256(transcript_);
    byte_vector shared_secret;
    if (!quic_x25519_shared_secret(private_key_, peer_key, shared_secret)) {
        return false;
    }
    schedule_ = quic_tls13_derive_secrets(shared_secret, hello_hash, hello_hash);
    server_hello_.assign(server_hello.begin(), server_hello.end());
    hello_complete_ = true;
    return true;
}

bool quic_tls13_client::accept_server_flight(const string_view server_flight, byte_vector& client_finished) {
    if (!hello_complete_) {
        return false;
    }
    vector<byte_vector> messages;
    if (!split_handshake(server_flight, messages)) {
        return false;
    }

    byte_vector certificate_der;
    for (const auto& message: messages) {
        if (message.empty()) {
            continue;
        }
        const byte_t type = message[0];
        if (type == handshake_certificate) {
            certificate_der =
                    certificate_from_flight(string_view(reinterpret_cast<const char*>(message.data()), message.size()));
        }
        if (type == handshake_certificate_verify) {
            if (message.size() < 8) {
                return false;
            }
            const byte_t* data = message.data();
            const uint16_t scheme = read_u16(data + 4);
            const uint16_t signature_length = read_u16(data + 6);
            if (message.size() < static_cast<size_t>(8 + signature_length)) {
                return false;
            }
            if (config_.verify_peer && !certificate_der.empty()) {
                const byte_vector signature(data + 8, data + 8 + signature_length);
                const byte_vector hash = quic_sha256(transcript_);
                if (!quic_tls13_verify(certificate_der, scheme, certificate_verify_content(hash), signature)) {
                    return false;
                }
            }
        }
        if (type == handshake_finished) {
            if (message.size() != 36) {
                return false;
            }
            const byte_vector expected =
                    quic_tls13_finished_verify_data(schedule_.server_hs_secret, quic_sha256(transcript_));
            if (byte_vector(message.begin() + 4, message.end()) != expected) {
                return false;
            }
            transcript_.insert(transcript_.end(), message.begin(), message.end());
            const byte_vector finished_hash = quic_sha256(transcript_);
            byte_vector shared_secret;
            // The shared secret is not retained separately;
            // re-derive app secrets from the existing schedule and transcript is not possible here,
            // so the receiver derives them in accept_server_hello via a second pass.
            schedule_.client_ap_secret =
                    quic_hkdf_expand_label(schedule_.master_secret, "c ap traffic", finished_hash, 32);
            schedule_.server_ap_secret =
                    quic_hkdf_expand_label(schedule_.master_secret, "s ap traffic", finished_hash, 32);
            schedule_.exporter_secret =
                    quic_hkdf_expand_label(schedule_.master_secret, "exp master", finished_hash, 32);
            break;
        }
        transcript_.insert(transcript_.end(), message.begin(), message.end());
    }

    const byte_vector verify = quic_tls13_finished_verify_data(schedule_.client_hs_secret, quic_sha256(transcript_));
    client_finished = finished_message(verify);
    transcript_.insert(transcript_.end(), client_finished.begin(), client_finished.end());
    complete_ = true;
    return true;
}

quic_packet_keys quic_tls13_client::client_handshake_keys() const {
    return quic_derive_packet_keys(schedule_.client_hs_secret);
}

quic_packet_keys quic_tls13_client::server_handshake_keys() const {
    return quic_derive_packet_keys(schedule_.server_hs_secret);
}

quic_packet_keys quic_tls13_client::client_application_keys() const {
    return quic_derive_packet_keys(schedule_.client_ap_secret);
}

quic_packet_keys quic_tls13_client::server_application_keys() const {
    return quic_derive_packet_keys(schedule_.server_ap_secret);
}

quic_tls13_server::quic_tls13_server(quic_tls13_config config) :
config_(move(config)) {}

bool quic_tls13_server::accept_client_hello(const string_view client_hello, byte_vector& server_hello,
                                            byte_vector& server_flight) {
    if (client_hello.empty() || client_hello[0] != handshake_client_hello) {
        return false;
    }
    byte_vector peer_key;
    byte_vector peer_parameters;
    if (!parse_client_hello(client_hello, peer_key, peer_parameters)) {
        return false;
    }
    client_hello_.assign(client_hello.begin(), client_hello.end());
    transcript_ = client_hello_;

    if (!quic_x25519_keypair(private_key_, public_key_)) {
        return false;
    }

    // ServerHello
    byte_vector hello_body;
    byte_writer hello_body_writer(hello_body);
    hello_body_writer.write_be16(0x0303);
    byte_vector random;
    random_bytes(random, 32);
    hello_body_writer.write_bytes(random);
    const auto session_length = static_cast<uint8_t>(client_hello[38]);
    hello_body_writer.write_u8(session_length);
    hello_body_writer.write_bytes(reinterpret_cast<const byte_t*>(client_hello.data()) + 39, session_length);
    hello_body_writer.write_be16(0x1301);
    hello_body_writer.write_u8(0);

    byte_vector hello_extensions;
    byte_vector versions;
    byte_writer versions_writer(versions);
    versions_writer.write_be16(0x0304);
    extension(hello_extensions, extension_supported_versions, versions);
    byte_vector key_share;
    byte_writer key_share_writer(key_share);
    key_share_writer.write_be16(group_x25519);
    key_share_writer.write_be16(32);
    key_share_writer.write_bytes(public_key_);
    extension(hello_extensions, extension_key_share, key_share);
    hello_body_writer.write_be16(static_cast<uint16_t>(hello_extensions.size()));
    hello_body_writer.write_bytes(hello_extensions);
    server_hello = handshake_message(handshake_server_hello, hello_body);
    transcript_.insert(transcript_.end(), server_hello.begin(), server_hello.end());
    const byte_vector hello_hash = quic_sha256(transcript_);
    byte_vector shared_secret;
    if (!quic_x25519_shared_secret(private_key_, peer_key, shared_secret)) {
        return false;
    }
    schedule_ = quic_tls13_derive_secrets(shared_secret, hello_hash, hello_hash);

    // EncryptedExtensions
    byte_vector ee_extensions;
    extension(ee_extensions, extension_alpn, make_alpn(config_.alpn));
    if (!config_.transport_parameters.empty()) {
        extension(ee_extensions, extension_quic_transport_parameters, config_.transport_parameters);
    }
    byte_vector ee_body;
    byte_writer ee_body_writer(ee_body);
    ee_body_writer.write_be16(static_cast<uint16_t>(ee_extensions.size()));
    ee_body_writer.write_bytes(ee_extensions);
    const byte_vector ee = handshake_message(handshake_encrypted_extensions, ee_body);
    transcript_.insert(transcript_.end(), ee.begin(), ee.end());

    // Certificate
    byte_vector certificate_der;
    if (!quic_certificate_to_der(config_.certificate_pem.view(), certificate_der)) {
        return false;
    }
    byte_vector certificate_body;
    byte_writer certificate_body_writer(certificate_body);
    certificate_body_writer.write_be16(0);
    certificate_body_writer.write_be24(static_cast<uint32_t>(certificate_der.size() + 3));
    certificate_body_writer.write_be24(static_cast<uint32_t>(certificate_der.size()));
    certificate_body_writer.write_bytes(certificate_der);
    const byte_vector certificate = handshake_message(handshake_certificate, certificate_body);
    transcript_.insert(transcript_.end(), certificate.begin(), certificate.end());

    // CertificateVerify
    const byte_vector cert_hash = quic_sha256(transcript_);
    byte_vector signature;
    uint16_t scheme = 0;
    if (!quic_tls13_sign(config_.private_key_pem.view(), certificate_verify_content(cert_hash), signature, scheme)) {
        return false;
    }
    byte_vector cv_body;
    byte_writer cv_body_writer(cv_body);
    cv_body_writer.write_be16(scheme);
    cv_body_writer.write_be16(static_cast<uint16_t>(signature.size()));
    cv_body_writer.write_bytes(signature);
    const byte_vector certificate_verify = handshake_message(handshake_certificate_verify, cv_body);
    transcript_.insert(transcript_.end(), certificate_verify.begin(), certificate_verify.end());

    // Finished
    const byte_vector finished_verify =
            quic_tls13_finished_verify_data(schedule_.server_hs_secret, quic_sha256(transcript_));
    const byte_vector finished = finished_message(finished_verify);
    transcript_.insert(transcript_.end(), finished.begin(), finished.end());
    server_finished_transcript_ = transcript_;

    const byte_vector finished_hash = quic_sha256(transcript_);
    schedule_.client_ap_secret = quic_hkdf_expand_label(schedule_.master_secret, "c ap traffic", finished_hash, 32);
    schedule_.server_ap_secret = quic_hkdf_expand_label(schedule_.master_secret, "s ap traffic", finished_hash, 32);
    schedule_.exporter_secret = quic_hkdf_expand_label(schedule_.master_secret, "exp master", finished_hash, 32);
    server_flight = ee;
    byte_writer server_flight_writer(server_flight);
    server_flight_writer.write_bytes(certificate);
    server_flight_writer.write_bytes(certificate_verify);
    server_flight_writer.write_bytes(finished);
    return true;
}

bool quic_tls13_server::accept_client_finished(const string_view client_finished) {
    if (client_finished.size() != 36 || client_finished[0] != handshake_finished) {
        return false;
    }
    const byte_vector expected =
            quic_tls13_finished_verify_data(schedule_.client_hs_secret, quic_sha256(server_finished_transcript_));
    if (byte_vector(client_finished.begin() + 4, client_finished.end()) != expected) {
        return false;
    }
    transcript_.insert(transcript_.end(), client_finished.begin(), client_finished.end());
    complete_ = true;
    return true;
}

quic_packet_keys quic_tls13_server::client_handshake_keys() const {
    return quic_derive_packet_keys(schedule_.client_hs_secret);
}

quic_packet_keys quic_tls13_server::server_handshake_keys() const {
    return quic_derive_packet_keys(schedule_.server_hs_secret);
}

quic_packet_keys quic_tls13_server::client_application_keys() const {
    return quic_derive_packet_keys(schedule_.client_ap_secret);
}

quic_packet_keys quic_tls13_server::server_application_keys() const {
    return quic_derive_packet_keys(schedule_.server_ap_secret);
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
