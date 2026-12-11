#include <NeForce/network/http/http3/quic_crypto.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/utility/optional.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr size_t sha256_size = 32;
    constexpr size_t sha256_block_size = 64;

    byte_vector hmac_sha256(const const_byte_view key, const const_byte_view data) {
        byte_t normalized[sha256_block_size] = {};
        if (key.size() > sha256_block_size) {
            const byte_vector hashed = SHA256::hash(key);
            memory_copy(normalized, hashed.data(), hashed.size());
        } else if (!key.empty()) {
            memory_copy(normalized, key.data(), key.size());
        }

        byte_vector inner_input(sha256_block_size, 0);
        byte_vector outer_input(sha256_block_size, 0);
        for (size_t i = 0; i < sha256_block_size; ++i) {
            inner_input[i] = static_cast<byte_t>(normalized[i] ^ 0x36);
            outer_input[i] = static_cast<byte_t>(normalized[i] ^ 0x5c);
        }
        inner_input.insert(inner_input.end(), data.begin(), data.end());
        const byte_vector inner_digest = SHA256::hash(inner_input.view());
        outer_input.insert(outer_input.end(), inner_digest.begin(), inner_digest.end());
        return SHA256::hash(outer_input.view());
    }

    byte_vector expand_label_with_context(const const_byte_view secret, const string_view label,
                                          const const_byte_view context, const size_t length) {
        byte_vector info;
        info.reserve(2 + 1 + 6 + label.size() + 1 + context.size());
        info.push_back(static_cast<byte_t>((length >> 8) & 0xFF));
        info.push_back(static_cast<byte_t>(length & 0xFF));
        info.push_back(static_cast<byte_t>(6 + label.size()));
        constexpr string_view prefix = "tls13 ";
        info.insert(info.end(), prefix.data(), prefix.data() + 6);
        info.insert(info.end(), label.data(), label.data() + label.size());
        info.push_back(static_cast<byte_t>(context.size()));
        info.insert(info.end(), context.begin(), context.end());
        return HKDF::expand(secret, info.view(), length);
    }

    optional<signature_algorithm> signature_algorithm_for_key(const private_key& key) {
        switch (key.type()) {
            case public_key::algorithm::rsa:
                return signature_algorithm::rsa_pss_rsae_sha256;
            case public_key::algorithm::ec: {
                const public_key public_part = key.corresponding_public_key();
                if (!public_part.is_valid()) {
                    return none;
                }
                const optional<ec_public_key> ec = public_part.as_ec();
                if (!ec.has_value()) {
                    return none;
                }
                switch (ec->curve()) {
                    case ec_curve::secp256r1:
                        return signature_algorithm::ecdsa_secp256r1_sha256;
                    case ec_curve::secp384r1:
                        return signature_algorithm::ecdsa_secp384r1_sha384;
                    case ec_curve::secp521r1:
                        return signature_algorithm::ecdsa_secp521r1_sha512;
                }
                return none;
            }
            default:
                return none;
        }
    }

    constexpr byte_t quic_initial_salt[] = {0x38, 0x76, 0x2c, 0xf7, 0xf5, 0x59, 0x34, 0xb3, 0x4d, 0x17,
                                            0x9a, 0xe6, 0xa4, 0xc8, 0x0c, 0xad, 0xcc, 0xbb, 0x7f, 0x0a};
} // namespace


byte_vector quic_hkdf_expand_label(const byte_vector& secret, const string_view label, const byte_vector& context,
                                   const size_t length) {
    return expand_label_with_context(secret.view(), label, context.view(), length);
}

quic_packet_keys quic_derive_packet_keys(const byte_vector& secret) {
    const byte_vector key = quic_hkdf_expand_label(secret, "quic key", {}, 16);
    const byte_vector iv = quic_hkdf_expand_label(secret, "quic iv", {}, 12);
    const byte_vector hp = quic_hkdf_expand_label(secret, "quic hp", {}, 16);
    quic_packet_keys keys;
    memory_copy(keys.key, key.data(), 16);
    memory_copy(keys.iv, iv.data(), 12);
    memory_copy(keys.hp, hp.data(), 16);
    keys.valid = true;
    return keys;
}

void quic_derive_initial_keys(const byte_vector& destination_connection_id, quic_packet_keys& client,
                              quic_packet_keys& server) {
    const byte_vector salt(quic_initial_salt, quic_initial_salt + sizeof(quic_initial_salt));
    const byte_vector initial_secret = HKDF::extract(salt.view(), destination_connection_id.view());
    const byte_vector client_secret = quic_hkdf_expand_label(initial_secret, "client in", {}, 32);
    const byte_vector server_secret = quic_hkdf_expand_label(initial_secret, "server in", {}, 32);
    client = quic_derive_packet_keys(client_secret);
    server = quic_derive_packet_keys(server_secret);
}

bool quic_aead_encrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                       const byte_vector& plaintext, byte_vector& ciphertext, byte_t tag[16]) {
    try {
        const aes_gcm cipher(aes_key_size::bits_128, const_byte_view(key, 16));
        ciphertext = cipher.encrypt(const_byte_view(plaintext.data(), plaintext.size()), const_byte_view(nonce, 12),
                                    aad.view(), tag, 16);
        return true;
    } catch (const value_exception&) {
        return false;
    }
}

bool quic_aead_decrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                       const byte_vector& ciphertext, const byte_t tag[16], byte_vector& plaintext) {
    try {
        const aes_gcm cipher(aes_key_size::bits_128, const_byte_view(key, 16));
        plaintext = cipher.decrypt(const_byte_view(ciphertext.data(), ciphertext.size()), const_byte_view(nonce, 12),
                                   aad.view(), const_byte_view(tag, 16));
        return true;
    } catch (const value_exception&) {
        return false;
    }
}

bool quic_header_protection_mask(const byte_t hp_key[16], const byte_t sample[16], byte_t mask[5]) {
    try {
        const byte_vector encrypted = AES128::encrypt_ecb(const_byte_view(sample, 16), const_byte_view(hp_key, 16));
        if (encrypted.size() != 16) {
            return false;
        }
        memory_copy(mask, encrypted.data(), 5);
        return true;
    } catch (const value_exception&) {
        return false;
    }
}

void quic_make_nonce(const byte_t iv[12], const uint64_t packet_number, byte_t nonce[12]) {
    memory_copy(nonce, iv, 12);
    for (int i = 0; i < 8; ++i) {
        nonce[11 - i] ^= static_cast<byte_t>((packet_number >> (i * 8)) & 0xFF);
    }
}

quic_tls13_key_schedule quic_tls13_derive_secrets(const byte_vector& shared_secret, const byte_vector& hello_hash,
                                                  const byte_vector& server_finished_hash) {
    quic_tls13_key_schedule schedule;
    const byte_vector zeros(sha256_size, 0);
    const byte_vector empty_hash = SHA256::hash({});
    schedule.early_secret = HKDF::extract({}, zeros.view());
    const byte_vector derived_early = quic_hkdf_expand_label(schedule.early_secret, "derived", empty_hash, 32);
    schedule.handshake_secret = HKDF::extract(derived_early.view(), shared_secret.view());
    schedule.client_hs_secret = quic_hkdf_expand_label(schedule.handshake_secret, "c hs traffic", hello_hash, 32);
    schedule.server_hs_secret = quic_hkdf_expand_label(schedule.handshake_secret, "s hs traffic", hello_hash, 32);
    const byte_vector derived_handshake = quic_hkdf_expand_label(schedule.handshake_secret, "derived", empty_hash, 32);
    schedule.master_secret = HKDF::extract(derived_handshake.view(), zeros.view());
    schedule.client_ap_secret =
            quic_hkdf_expand_label(schedule.master_secret, "c ap traffic", server_finished_hash, 32);
    schedule.server_ap_secret =
            quic_hkdf_expand_label(schedule.master_secret, "s ap traffic", server_finished_hash, 32);
    schedule.exporter_secret = quic_hkdf_expand_label(schedule.master_secret, "exp master", server_finished_hash, 32);
    return schedule;
}

byte_vector quic_tls13_finished_verify_data(const byte_vector& base_secret, const byte_vector& transcript_hash) {
    const byte_vector finished_key = quic_hkdf_expand_label(base_secret, "finished", {}, 32);
    return hmac_sha256(finished_key.view(), transcript_hash.view());
}

bool quic_x25519_keypair(byte_vector& private_key, byte_vector& public_key) {
    const x25519_private_key secret = x25519::generate_private();
    const x25519_public_key peer = x25519::public_from_private(secret);
    private_key = byte_vector(secret.begin(), secret.end());
    public_key = byte_vector(peer.begin(), peer.end());
    return private_key.size() == 32 && public_key.size() == 32;
}

bool quic_x25519_shared_secret(const byte_vector& private_key, const byte_vector& peer_public_key,
                               byte_vector& shared_secret) {
    if (private_key.size() != 32 || peer_public_key.size() != 32) {
        return false;
    }
    x25519_private_key secret{};
    x25519_public_key peer{};
    memory_copy(secret.data(), private_key.data(), 32);
    memory_copy(peer.data(), peer_public_key.data(), 32);
    try {
        const x25519_public_key shared = x25519::exchange(secret, peer);
        shared_secret = byte_vector(shared.begin(), shared.end());
        return true;
    } catch (const value_exception&) {
        return false;
    }
}

bool quic_tls13_sign(const string_view private_key_pem, const byte_vector& content, byte_vector& signature,
                     uint16_t& scheme) {
    const optional<private_key> key = private_key::parse_pem(private_key_pem);
    if (!key.has_value() || !key->is_valid()) {
        return false;
    }
    const optional<signature_algorithm> algorithm = signature_algorithm_for_key(*key);
    if (!algorithm.has_value()) {
        return false;
    }
    try {
        signature = key->sign(*algorithm, content.view());
    } catch (const value_exception&) {
        return false;
    }
    scheme = static_cast<uint16_t>(*algorithm);
    return !signature.empty();
}

bool quic_tls13_verify(const byte_vector& certificate_der, const uint16_t scheme, const byte_vector& content,
                       const byte_vector& signature) {
    const optional<x509_cert> certificate = x509_cert::parse(certificate_der.view());
    if (!certificate.has_value() || !certificate->is_valid()) {
        return false;
    }
    const public_key key = certificate->subject_public_key();
    if (!key.is_valid()) {
        return false;
    }
    try {
        return key.verify(static_cast<signature_algorithm>(scheme), content.view(), signature.view());
    } catch (const value_exception&) {
        return false;
    }
}

bool quic_tls13_verify_chain(const vector<byte_vector>& certificate_chain, const x509_store& store,
                             const string_view hostname) {
    if (certificate_chain.empty()) {
        return false;
    }
    vector<x509_cert> chain;
    chain.reserve(certificate_chain.size());
    for (const byte_vector& der: certificate_chain) {
        const optional<x509_cert> certificate = x509_cert::parse(der.view());
        if (!certificate.has_value() || !certificate->is_valid()) {
            return false;
        }
        chain.push_back(*certificate);
    }
    return static_cast<bool>(store.verify(chain, hostname, 8, x509_purpose::server_auth));
}

bool quic_tls13_verify_peer(const vector<byte_vector>& certificate_chain, const x509_store& store,
                            const string_view hostname, const uint16_t scheme, const byte_vector& content,
                            const byte_vector& signature) {
    if (!quic_tls13_verify_chain(certificate_chain, store, hostname)) {
        return false;
    }
    return quic_tls13_verify(certificate_chain.front(), scheme, content, signature);
}

bool quic_certificate_chain_to_der(const string_view certificate_pem, vector<byte_vector>& certificate_chain) {
    certificate_chain.clear();
    string_view cursor = certificate_pem;
    while (true) {
        const optional<pem_block> block = pem_decode_next(cursor);
        if (!block.has_value()) {
            break;
        }
        if (block->label != "CERTIFICATE") {
            continue;
        }
        if (block->der.empty()) {
            certificate_chain.clear();
            return false;
        }
        const optional<x509_cert> certificate = x509_cert::parse(block->der.view());
        if (!certificate.has_value() || !certificate->is_valid()) {
            certificate_chain.clear();
            return false;
        }
        const byte_vector der = certificate->der();
        if (der.empty()) {
            certificate_chain.clear();
            return false;
        }
        certificate_chain.push_back(der);
    }
    return !certificate_chain.empty();
}

bool quic_certificate_to_der(const string_view certificate_pem, byte_vector& certificate_der) {
    vector<byte_vector> chain;
    if (!quic_certificate_chain_to_der(certificate_pem, chain) || chain.empty()) {
        certificate_der.clear();
        return false;
    }
    certificate_der = move(chain.front());
    return !certificate_der.empty();
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
