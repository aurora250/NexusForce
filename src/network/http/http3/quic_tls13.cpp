#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include "quic_tls13.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr byte_t handshake_client_hello = 1;
    constexpr byte_t handshake_server_hello = 2;
    constexpr byte_t handshake_encrypted_extensions = 8;
    constexpr byte_t handshake_certificate = 11;
    constexpr byte_t handshake_certificate_request = 13;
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
        size_t offset = 0;
        while (offset < length) {
            const uint64_t value = secret::next_uint64();
            const size_t chunk = min<size_t>(sizeof(value), length - offset);
            memory_copy(output.data() + offset, &value, chunk);
            offset += chunk;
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

    bool parse_extensions(const byte_t* data, const size_t size, const uint16_t wanted, byte_vector& value) {
        bool found = false;
        size_t offset = 0;
        vector<uint16_t> seen;
        while (offset < size) {
            if (offset + 4 > size) {
                return false;
            }
            const uint16_t type = read_u16(data + offset);
            const uint16_t length = read_u16(data + offset + 2);
            offset += 4;
            if (offset + length > size) {
                return false;
            }
            for (const uint16_t existing: seen) {
                if (existing == type) {
                    return false;
                }
            }
            seen.push_back(type);
            if (type == wanted) {
                value.assign(data + offset, data + offset + length);
                found = true;
            }
            offset += length;
        }
        return found;
    }

    bool extension_allowed(const uint16_t type, const uint16_t* allowed, const size_t count) noexcept {
        for (size_t index = 0; index < count; ++index) {
            if (allowed[index] == type) {
                return true;
            }
        }
        return false;
    }

    bool extensions_allowed(const byte_t* data, const size_t size, const uint16_t* allowed, const size_t count) {
        size_t offset = 0;
        vector<uint16_t> seen;
        while (offset < size) {
            if (offset + 4 > size) {
                return false;
            }
            const uint16_t type = read_u16(data + offset);
            const uint16_t length = read_u16(data + offset + 2);
            offset += 4;
            if (offset + length > size) {
                return false;
            }
            for (const uint16_t existing: seen) {
                if (existing == type) {
                    return false;
                }
            }
            seen.push_back(type);
            if (allowed != nullptr && !extension_allowed(type, allowed, count)) {
                return false;
            }
            offset += length;
        }
        return true;
    }

    bool parse_alpn_offer(const byte_t* data, const size_t size, vector<string>& protocols) {
        protocols.clear();
        if (size < 2) {
            return false;
        }
        const uint16_t list_length = read_u16(data);
        if (static_cast<size_t>(list_length) + 2 != size) {
            return false;
        }
        size_t offset = 2;
        while (offset < size) {
            if (offset + 1 > size) {
                return false;
            }
            const uint8_t length = data[offset++];
            if (length == 0 || offset + length > size) {
                return false;
            }
            protocols.emplace_back(reinterpret_cast<const char*>(data + offset), length);
            offset += length;
        }
        return !protocols.empty();
    }

    bool parse_signature_algorithms(const byte_t* data, const size_t size, vector<uint16_t>& algorithms) {
        algorithms.clear();
        if (size < 2) {
            return false;
        }
        const uint16_t list_length = read_u16(data);
        if (list_length == 0 || (list_length % 2) != 0 || static_cast<size_t>(list_length) + 2 != size) {
            return false;
        }
        for (size_t offset = 2; offset + 1 < size; offset += 2) {
            algorithms.push_back(read_u16(data + offset));
        }
        return !algorithms.empty();
    }

    bool contains_algorithm(const vector<uint16_t>& algorithms, const uint16_t scheme) noexcept {
        for (const uint16_t algorithm: algorithms) {
            if (algorithm == scheme) {
                return true;
            }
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

    bool parse_server_hello(const string_view message, byte_vector& peer_key, byte_vector* session_id = nullptr) {
        constexpr size_t fixed_prefix = 4 + 2 + 32;
        if (message.size() < fixed_prefix + 1) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        if (data[0] != handshake_server_hello || read_u24(data + 1) + 4 != message.size()) {
            return false;
        }
        size_t offset = fixed_prefix;
        const uint8_t session_length = data[offset++];
        if (offset + session_length > message.size()) {
            return false;
        }
        if (session_id != nullptr) {
            session_id->assign(data + offset, data + offset + session_length);
        }
        offset += session_length;
        if (offset + 3 > message.size()) {
            return false;
        }
        offset += 2; // cipher suite
        ++offset;    // compression method
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t extensions_length = read_u16(data + offset);
        offset += 2;
        if (offset + extensions_length != message.size()) {
            return false;
        }
        constexpr uint16_t allowed_extensions[] = {extension_supported_versions, extension_key_share};
        if (!extensions_allowed(data + offset, extensions_length, allowed_extensions,
                                sizeof(allowed_extensions) / sizeof(allowed_extensions[0]))) {
            return false;
        }
        byte_vector versions;
        if (!parse_extensions(data + offset, extensions_length, extension_supported_versions, versions) ||
            versions.size() != 2 || read_u16(versions.data()) != 0x0304) {
            return false;
        }
        byte_vector key_share;
        if (!parse_extensions(data + offset, extensions_length, extension_key_share, key_share)) {
            return false;
        }
        if (key_share.size() < 4) {
            return false;
        }
        const uint16_t group = read_u16(key_share.data());
        const uint16_t key_length = read_u16(key_share.data() + 2);
        if (group != group_x25519 || key_length != 32 || key_share.size() != static_cast<size_t>(4 + key_length)) {
            return false;
        }
        peer_key.assign(key_share.begin() + 4, key_share.begin() + 4 + key_length);
        return true;
    }

    bool parse_client_hello(const string_view message, byte_vector& peer_key, byte_vector& transport_parameters,
                            byte_vector& session_id, vector<string>& alpn_protocols,
                            vector<uint16_t>& signature_algorithms) {
        constexpr size_t fixed_prefix = 4 + 2 + 32;
        if (message.size() < fixed_prefix + 1) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        if (data[0] != handshake_client_hello || read_u24(data + 1) + 4 != message.size()) {
            return false;
        }
        if (data[4] != 0x03 || data[5] != 0x03) {
            return false;
        }
        size_t offset = fixed_prefix;
        const uint8_t session_length = data[offset++];
        if (offset + session_length > message.size()) {
            return false;
        }
        session_id.assign(data + offset, data + offset + session_length);
        offset += session_length;
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t cipher_length = read_u16(data + offset);
        offset += 2;
        if (cipher_length == 0 || (cipher_length % 2) != 0 || offset + cipher_length > message.size()) {
            return false;
        }
        bool offers_aes_128_gcm = false;
        for (size_t index = 0; index < cipher_length; index += 2) {
            offers_aes_128_gcm |= read_u16(data + offset + index) == 0x1301;
        }
        if (!offers_aes_128_gcm) {
            return false;
        }
        offset += cipher_length;
        if (offset + 1 > message.size()) {
            return false;
        }
        const uint8_t compression_length = data[offset++];
        if (compression_length != 1 || offset + compression_length > message.size() || data[offset] != 0) {
            return false;
        }
        offset += compression_length;
        if (offset + 2 > message.size()) {
            return false;
        }
        const uint16_t extensions_length = read_u16(data + offset);
        offset += 2;
        if (offset + extensions_length != message.size()) {
            return false;
        }
        const byte_t* extensions = data + offset;
        // Unused ClientHello offers do not constrain the negotiated extensions.
        if (!extensions_allowed(extensions, extensions_length, nullptr, 0)) {
            return false;
        }
        byte_vector versions;
        if (!parse_extensions(extensions, extensions_length, extension_supported_versions, versions) ||
            versions.size() < 3 || (versions[0] % 2) != 0 || static_cast<size_t>(versions[0]) + 1 != versions.size()) {
            return false;
        }
        bool offers_tls13 = false;
        for (size_t index = 1; index + 1 < versions.size(); index += 2) {
            if (read_u16(versions.data() + index) == 0x0304) {
                offers_tls13 = true;
                break;
            }
        }
        if (!offers_tls13) {
            return false;
        }
        byte_vector signature_list;
        if (!parse_extensions(extensions, extensions_length, extension_signature_algorithms, signature_list) ||
            !parse_signature_algorithms(signature_list.data(), signature_list.size(), signature_algorithms)) {
            return false;
        }
        alpn_protocols.clear();
        byte_vector alpn;
        if (parse_extensions(extensions, extensions_length, extension_alpn, alpn) &&
            !parse_alpn_offer(alpn.data(), alpn.size(), alpn_protocols)) {
            return false;
        }
        byte_vector key_share;
        if (!parse_extensions(extensions, extensions_length, extension_key_share, key_share)) {
            return false;
        }
        if (key_share.size() < 2) {
            return false;
        }
        const uint16_t shares_length = read_u16(key_share.data());
        if (static_cast<size_t>(shares_length) + 2 != key_share.size()) {
            return false;
        }
        size_t share_offset = 2;
        bool key_found = false;
        while (share_offset < key_share.size()) {
            if (share_offset + 4 > key_share.size()) {
                return false;
            }
            const uint16_t group = read_u16(key_share.data() + share_offset);
            const uint16_t key_length = read_u16(key_share.data() + share_offset + 2);
            share_offset += 4;
            if (share_offset + key_length > key_share.size()) {
                return false;
            }
            if (group == group_x25519 && key_length == 32) {
                peer_key.assign(key_share.begin() + share_offset, key_share.begin() + share_offset + key_length);
                key_found = true;
            }
            share_offset += key_length;
        }
        if (!key_found) {
            return false;
        }
        parse_extensions(extensions, extensions_length, extension_quic_transport_parameters, transport_parameters);
        return true;
    }

    bool parse_encrypted_extensions(const string_view message, string& alpn) {
        if (message.size() < 6) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        if (data[0] != handshake_encrypted_extensions || read_u24(data + 1) + 4 != message.size()) {
            return false;
        }
        const uint16_t extensions_length = read_u16(data + 4);
        if (static_cast<size_t>(extensions_length) + 6 != message.size()) {
            return false;
        }
        constexpr uint16_t allowed_extensions[] = {extension_server_name, extension_supported_groups, extension_alpn,
                                                   extension_quic_transport_parameters};
        if (!extensions_allowed(data + 6, extensions_length, allowed_extensions,
                                sizeof(allowed_extensions) / sizeof(allowed_extensions[0]))) {
            return false;
        }
        byte_vector protocol_list;
        if (!parse_extensions(data + 6, extensions_length, extension_alpn, protocol_list)) {
            alpn.clear();
            return true;
        }
        if (protocol_list.size() < 3) {
            return false;
        }
        const uint16_t list_length = read_u16(protocol_list.data());
        if (static_cast<size_t>(list_length) + 2 != protocol_list.size()) {
            return false;
        }
        const uint8_t name_length = protocol_list[2];
        if (name_length == 0 || static_cast<size_t>(name_length) + 3 != protocol_list.size()) {
            return false;
        }
        alpn.assign(reinterpret_cast<const char*>(protocol_list.data()) + 3, name_length);
        return true;
    }

    bool parse_certificate_message(const string_view message, vector<byte_vector>& chain) {
        chain.clear();
        if (message.size() < 4 + 1 + 3) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        if (data[0] != handshake_certificate || read_u24(data + 1) + 4 != message.size()) {
            return false;
        }
        size_t offset = 4;
        const uint8_t context_length = data[offset++];
        if (context_length != 0 || offset + context_length > message.size()) {
            return false;
        }
        offset += context_length;
        if (offset + 3 > message.size()) {
            return false;
        }
        const uint32_t list_length = read_u24(data + offset);
        offset += 3;
        if (offset + list_length != message.size()) {
            return false;
        }
        const size_t end = offset + list_length;
        while (offset < end) {
            if (offset + 3 > end) {
                return false;
            }
            const uint32_t certificate_length = read_u24(data + offset);
            offset += 3;
            if (certificate_length == 0 || offset + certificate_length > end) {
                return false;
            }
            chain.emplace_back(data + offset, data + offset + certificate_length);
            offset += certificate_length;
            if (offset + 2 > end) {
                return false;
            }
            const uint16_t extensions_length = read_u16(data + offset);
            offset += 2;
            if (offset + extensions_length > end) {
                return false;
            }
            if (extensions_length != 0) {
                return false;
            }
            offset += extensions_length;
        }
        return true;
    }

    bool parse_certificate_verify_message(const string_view message, uint16_t& scheme, byte_vector& signature) {
        if (message.size() < 8) {
            return false;
        }
        const auto* data = reinterpret_cast<const byte_t*>(message.data());
        if (data[0] != handshake_certificate_verify || read_u24(data + 1) + 4 != message.size()) {
            return false;
        }
        scheme = read_u16(data + 4);
        const uint16_t signature_length = read_u16(data + 6);
        if (signature_length == 0 || message.size() != static_cast<size_t>(8 + signature_length)) {
            return false;
        }
        signature.assign(data + 8, data + 8 + signature_length);
        return true;
    }

    byte_vector certificate_verify_content(const byte_vector& transcript_hash, const bool client = false) {
        byte_vector content(64, 0x20);
        const string_view context = client ? "TLS 1.3, client CertificateVerify" : "TLS 1.3, server CertificateVerify";
        content.insert(content.end(), context.data(), context.data() + context.size());
        content.push_back(0);
        content.insert(content.end(), transcript_hash.begin(), transcript_hash.end());
        return content;
    }

    byte_vector finished_message(const byte_vector& verify_data) {
        const byte_vector& body = verify_data;
        return handshake_message(handshake_finished, body);
    }

    constexpr uint16_t client_signature_schemes[] = {0x0804, 0x0403, 0x0503, 0x0603, 0x0807};

    string_view handshake_view(const byte_vector& message) {
        return {reinterpret_cast<const char*>(message.data()), message.size()};
    }

    byte_vector make_certificate_request() {
        byte_vector algorithms;
        byte_writer algorithm_writer(algorithms);
        algorithm_writer.write_be16(sizeof(client_signature_schemes));
        for (const auto scheme: client_signature_schemes) {
            algorithm_writer.write_be16(scheme);
        }
        byte_vector extensions;
        extension(extensions, extension_signature_algorithms, algorithms);
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be16(static_cast<uint16_t>(extensions.size()));
        writer.write_bytes(extensions);
        return handshake_message(handshake_certificate_request, body);
    }

    bool parse_certificate_request(const byte_vector& message, vector<uint16_t>& schemes) {
        if (message.size() < 7 || message[4] != 0 || read_u16(message.data() + 5) != message.size() - 7) {
            return false;
        }
        byte_vector algorithms;
        return parse_extensions(message.data() + 7, message.size() - 7, extension_signature_algorithms, algorithms) &&
               parse_signature_algorithms(algorithms.data(), algorithms.size(), schemes);
    }

    bool make_certificate(const string_view pem, byte_vector& message) {
        vector<byte_vector> chain;
        if (!pem.empty() && !quic_certificate_chain_to_der(pem, chain)) {
            return false;
        }
        byte_vector entries;
        byte_writer entries_writer(entries);
        for (const auto& der: chain) {
            if (der.size() > 0xfffffb || entries.size() + der.size() + 5 > 0xfffffb) {
                return false;
            }
            entries_writer.write_be24(static_cast<uint32_t>(der.size()));
            entries_writer.write_bytes(der);
            entries_writer.write_be16(0);
        }
        byte_vector body;
        byte_writer writer(body);
        writer.write_u8(0);
        writer.write_be24(static_cast<uint32_t>(entries.size()));
        writer.write_bytes(entries);
        message = handshake_message(handshake_certificate, body);
        return true;
    }

    void append_message(byte_vector& flight, const byte_vector& message) {
        flight.insert(flight.end(), message.begin(), message.end());
    }

    bool verify_finished(const byte_vector& message, const byte_vector& secret, const byte_vector& transcript) {
        if (message.size() != 36 || message.front() != handshake_finished) {
            return false;
        }
        const auto expected = quic_tls13_finished_verify_data(secret, SHA256::hash(transcript.view()));
        byte_t difference = 0;
        for (size_t i = 0; i < expected.size(); ++i) {
            difference |= message[i + 4] ^ expected[i];
        }
        return difference == 0;
    }
} // namespace


quic_tls13_client::quic_tls13_client(quic_tls13_config config) :
config_(move(config)) {}

void quic_tls13_client::reset() noexcept {
    transcript_.clear();
    private_key_.clear();
    public_key_.clear();
    client_hello_.clear();
    schedule_ = quic_tls13_key_schedule{};
    server_hello_.clear();
    server_flight_.clear();
    hello_complete_ = false;
    complete_ = false;
}

byte_vector quic_tls13_client::make_client_hello() {
    reset();
    byte_vector body;
    byte_writer body_writer(body);
    body_writer.write_be16(0x0303);
    byte_vector random;
    random_bytes(random, 32);
    body_writer.write_bytes(random);

    // QUIC does not use the TLS compatibility-mode session ID.
    body_writer.write_u8(0);

    body_writer.write_be16(2);
    body_writer.write_be16(0x1301);
    body_writer.write_u8(1);
    body_writer.write_u8(0);

    const string host = config_.server_name.empty() ? string("localhost") : config_.server_name;
    byte_vector extensions;
    byte_vector server_name;
    byte_writer server_name_writer(server_name);
    server_name_writer.write_be16(static_cast<uint16_t>(1 + 2 + host.size()));
    server_name_writer.write_u8(0);
    server_name_writer.write_be16(static_cast<uint16_t>(host.size()));
    server_name_writer.write_string(host.view());
    extension(extensions, extension_server_name, server_name);

    byte_vector groups;
    byte_writer groups_writer(groups);
    groups_writer.write_be16(2);
    groups_writer.write_be16(group_x25519);
    extension(extensions, extension_supported_groups, groups);

    byte_vector signature_algorithms;
    byte_writer signature_algorithms_writer(signature_algorithms);
    signature_algorithms_writer.write_be16(10);
    signature_algorithms_writer.write_be16(0x0807);
    signature_algorithms_writer.write_be16(0x0804);
    signature_algorithms_writer.write_be16(0x0503);
    signature_algorithms_writer.write_be16(0x0603);
    signature_algorithms_writer.write_be16(0x0403);
    extension(extensions, extension_signature_algorithms, signature_algorithms);

    if (!config_.alpn.empty()) {
        extension(extensions, extension_alpn, make_alpn(config_.alpn));
    }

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
    const byte_vector hello_hash = SHA256::hash(transcript_.view());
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
    if (!hello_complete_ || complete_) {
        return false;
    }
    vector<byte_vector> messages;
    if (!split_handshake(server_flight, messages) || (messages.size() != 4 && messages.size() != 5)) {
        return false;
    }
    const bool client_certificate_requested = messages.size() == 5;
    const size_t certificate_index = client_certificate_requested ? 2 : 1;
    if (messages[0][0] != handshake_encrypted_extensions ||
        (client_certificate_requested && messages[1][0] != handshake_certificate_request)) {
        return false;
    }

    // Process the whole flight against a transcript copy so that partial flights
    // can be retried without corrupting the running transcript.
    byte_vector transcript = transcript_;

    string alpn;
    if (!parse_encrypted_extensions(string_view(reinterpret_cast<const char*>(messages[0].data()), messages[0].size()),
                                    alpn)) {
        return false;
    }
    if (config_.alpn.empty() ? !alpn.empty() : alpn != config_.alpn) {
        return false;
    }
    transcript.insert(transcript.end(), messages[0].begin(), messages[0].end());

    vector<uint16_t> client_schemes;
    if (client_certificate_requested) {
        if (!parse_certificate_request(messages[1], client_schemes)) {
            return false;
        }
        append_message(transcript, messages[1]);
    }

    vector<byte_vector> certificate_chain;
    if (!parse_certificate_message(handshake_view(messages[certificate_index]), certificate_chain) ||
        certificate_chain.empty()) {
        return false;
    }
    append_message(transcript, messages[certificate_index]);

    uint16_t scheme = 0;
    byte_vector signature;
    if (!parse_certificate_verify_message(handshake_view(messages[certificate_index + 1]), scheme, signature)) {
        return false;
    }
    const byte_vector content = certificate_verify_content(SHA256::hash(transcript.view()));
    const bool signature_valid =
            config_.verify_peer ? quic_tls13_verify_peer(certificate_chain, config_.trust_store,
                                                         config_.server_name.view(), scheme, content, signature)
                                : quic_tls13_verify(certificate_chain.front(), scheme, content, signature);
    if (!signature_valid) {
        return false;
    }
    append_message(transcript, messages[certificate_index + 1]);
    if (!verify_finished(messages.back(), schedule_.server_hs_secret, transcript)) {
        return false;
    }
    append_message(transcript, messages.back());

    const byte_vector finished_hash = SHA256::hash(transcript.view());
    const byte_vector client_ap_secret =
            quic_hkdf_expand_label(schedule_.master_secret, "c ap traffic", finished_hash, 32);
    const byte_vector server_ap_secret =
            quic_hkdf_expand_label(schedule_.master_secret, "s ap traffic", finished_hash, 32);
    const byte_vector exporter_secret =
            quic_hkdf_expand_label(schedule_.master_secret, "exp master", finished_hash, 32);

    byte_vector client_flight;
    if (client_certificate_requested) {
        byte_vector certificate;
        if (!make_certificate(config_.certificate_pem.view(), certificate)) {
            return false;
        }
        append_message(client_flight, certificate);
        append_message(transcript, certificate);
        if (!config_.certificate_pem.empty()) {
            byte_vector proof;
            uint16_t proof_scheme = 0;
            const auto cert_content = certificate_verify_content(SHA256::hash(transcript.view()), true);
            if (!quic_tls13_sign(config_.private_key_pem.view(), cert_content, proof, proof_scheme) ||
                !contains_algorithm(client_schemes, proof_scheme) || proof.size() > 0xffff) {
                return false;
            }
            byte_vector body;
            byte_writer writer(body);
            writer.write_be16(proof_scheme);
            writer.write_be16(static_cast<uint16_t>(proof.size()));
            writer.write_bytes(proof);
            const auto certificate_verify = handshake_message(handshake_certificate_verify, body);
            append_message(client_flight, certificate_verify);
            append_message(transcript, certificate_verify);
        }
    }
    const auto verify = quic_tls13_finished_verify_data(schedule_.client_hs_secret, SHA256::hash(transcript.view()));
    const auto finished = finished_message(verify);
    append_message(client_flight, finished);
    append_message(transcript, finished);
    client_finished = move(client_flight);
    transcript_ = move(transcript);
    schedule_.client_ap_secret = client_ap_secret;
    schedule_.server_ap_secret = server_ap_secret;
    schedule_.exporter_secret = exporter_secret;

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

void quic_tls13_server::reset() noexcept {
    transcript_.clear();
    private_key_.clear();
    public_key_.clear();
    schedule_ = quic_tls13_key_schedule{};
    client_hello_.clear();
    server_finished_transcript_.clear();
    complete_ = false;
}

bool quic_tls13_server::accept_client_hello(const string_view client_hello, byte_vector& server_hello,
                                            byte_vector& server_flight) {
    reset();
    if (client_hello.empty() || client_hello[0] != handshake_client_hello) {
        return false;
    }
    byte_vector peer_key;
    byte_vector peer_parameters;
    byte_vector session_id;
    vector<string> alpn_protocols;
    vector<uint16_t> signature_algorithms;
    if (!parse_client_hello(client_hello, peer_key, peer_parameters, session_id, alpn_protocols,
                            signature_algorithms)) {
        return false;
    }
    string selected_alpn;
    if (!config_.alpn.empty()) {
        for (const string& offered: alpn_protocols) {
            if (offered == config_.alpn) {
                selected_alpn = offered;
                break;
            }
        }
        if (selected_alpn.empty()) {
            return false;
        }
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
    hello_body_writer.write_u8(static_cast<uint8_t>(session_id.size()));
    hello_body_writer.write_bytes(session_id);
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
    const byte_vector hello_hash = SHA256::hash(transcript_.view());
    byte_vector shared_secret;
    if (!quic_x25519_shared_secret(private_key_, peer_key, shared_secret)) {
        return false;
    }
    schedule_ = quic_tls13_derive_secrets(shared_secret, hello_hash, hello_hash);

    // EncryptedExtensions
    byte_vector ee_extensions;
    if (!selected_alpn.empty()) {
        extension(ee_extensions, extension_alpn, make_alpn(selected_alpn));
    }
    if (!config_.transport_parameters.empty()) {
        extension(ee_extensions, extension_quic_transport_parameters, config_.transport_parameters);
    }
    byte_vector ee_body;
    byte_writer ee_body_writer(ee_body);
    ee_body_writer.write_be16(static_cast<uint16_t>(ee_extensions.size()));
    ee_body_writer.write_bytes(ee_extensions);
    const byte_vector ee = handshake_message(handshake_encrypted_extensions, ee_body);
    transcript_.insert(transcript_.end(), ee.begin(), ee.end());
    const auto certificate_request = config_.require_client_certificate ? make_certificate_request() : byte_vector{};
    append_message(transcript_, certificate_request);

    // Certificate
    vector<byte_vector> certificate_chain;
    if (!quic_certificate_chain_to_der(config_.certificate_pem.view(), certificate_chain)) {
        return false;
    }
    size_t certificate_list_length = 0;
    for (const byte_vector& der: certificate_chain) {
        certificate_list_length += 3 + der.size() + 2;
    }
    if (certificate_list_length > 0xFFFFFF) {
        return false;
    }
    byte_vector certificate_body;
    byte_writer certificate_body_writer(certificate_body);
    certificate_body_writer.write_u8(0);
    certificate_body_writer.write_be24(static_cast<uint32_t>(certificate_list_length));
    for (const byte_vector& der: certificate_chain) {
        certificate_body_writer.write_be24(static_cast<uint32_t>(der.size()));
        certificate_body_writer.write_bytes(der);
        certificate_body_writer.write_be16(0);
    }
    const byte_vector certificate = handshake_message(handshake_certificate, certificate_body);
    transcript_.insert(transcript_.end(), certificate.begin(), certificate.end());

    // CertificateVerify
    const byte_vector cert_hash = SHA256::hash(transcript_.view());
    byte_vector signature;
    uint16_t scheme = 0;
    if (!quic_tls13_sign(config_.private_key_pem.view(), certificate_verify_content(cert_hash), signature, scheme)) {
        return false;
    }
    if (!contains_algorithm(signature_algorithms, scheme)) {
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
            quic_tls13_finished_verify_data(schedule_.server_hs_secret, SHA256::hash(transcript_.view()));
    const byte_vector finished = finished_message(finished_verify);
    transcript_.insert(transcript_.end(), finished.begin(), finished.end());
    server_finished_transcript_ = transcript_;

    const byte_vector finished_hash = SHA256::hash(transcript_.view());
    schedule_.client_ap_secret = quic_hkdf_expand_label(schedule_.master_secret, "c ap traffic", finished_hash, 32);
    schedule_.server_ap_secret = quic_hkdf_expand_label(schedule_.master_secret, "s ap traffic", finished_hash, 32);
    schedule_.exporter_secret = quic_hkdf_expand_label(schedule_.master_secret, "exp master", finished_hash, 32);
    server_flight = ee;
    byte_writer server_flight_writer(server_flight);
    server_flight_writer.write_bytes(certificate_request);
    server_flight_writer.write_bytes(certificate);
    server_flight_writer.write_bytes(certificate_verify);
    server_flight_writer.write_bytes(finished);
    return true;
}

bool quic_tls13_server::accept_client_finished(const string_view client_finished) {
    if (complete_ || server_finished_transcript_.empty()) {
        return false;
    }
    vector<byte_vector> messages;
    if (!split_handshake(client_finished, messages) ||
        messages.size() != (config_.require_client_certificate ? 3 : 1)) {
        return false;
    }
    auto transcript = server_finished_transcript_;
    if (config_.require_client_certificate) {
        vector<byte_vector> chain;
        if (!parse_certificate_message(handshake_view(messages[0]), chain) || chain.empty()) {
            return false;
        }
        append_message(transcript, messages[0]);
        uint16_t scheme = 0;
        byte_vector signature;
        if (!parse_certificate_verify_message(handshake_view(messages[1]), scheme, signature)) {
            return false;
        }
        bool offered = false;
        for (const auto candidate: client_signature_schemes) {
            offered |= candidate == scheme;
        }
        const auto content = certificate_verify_content(SHA256::hash(transcript.view()), true);
        if (!offered || !quic_tls13_verify_chain(chain, config_.trust_store, {}, x509_purpose::client_auth) ||
            !quic_tls13_verify(chain.front(), scheme, content, signature)) {
            return false;
        }
        append_message(transcript, messages[1]);
    }
    if (!verify_finished(messages.back(), schedule_.client_hs_secret, transcript)) {
        return false;
    }
    append_message(transcript, messages.back());
    transcript_ = move(transcript);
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
