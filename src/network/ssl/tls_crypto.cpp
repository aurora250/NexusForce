#include <NeForce/core/encrypt/chacha20_poly1305.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include "tls_crypto.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr uint64_t max_records_per_key = 1ULL << 24;

    byte_vector hash_digest(const tls_hash hash, const const_byte_view data) {
        return hash == tls_hash::sha384 ? SHA384::hash(data) : SHA256::hash(data);
    }

    bool is_chacha(const tls_cipher_suite suite) noexcept {
        return suite == tls_cipher_suite::tls_chacha20_poly1305_sha256 ||
               suite == tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256 ||
               suite == tls_cipher_suite::tls_ecdhe_ecdsa_chacha20_poly1305_sha256;
    }

    byte_vector xor_nonce(const const_byte_view iv, const uint64_t sequence, const size_t length) {
        byte_vector nonce(iv.begin(), iv.end());
        if (nonce.size() < length) {
            nonce.resize(length, 0);
        }
        for (size_t i = 0; i < 8; ++i) {
            nonce[length - 8 + i] = static_cast<byte_t>(nonce[length - 8 + i] ^ ((sequence >> (56 - 8 * i)) & 0xFFU));
        }
        return nonce;
    }

    optional<byte_vector> aead_encrypt(const tls_cipher_suite suite, const const_byte_view key,
                                       const const_byte_view nonce, const const_byte_view aad,
                                       const const_byte_view plaintext) {
        const tls_cipher_traits traits = cipher_traits(suite);
        if (traits.key_length == 0) {
            return none;
        }
        if (is_chacha(suite)) {
            byte_vector tag(16);
            byte_vector ciphertext = chacha20_poly1305::encrypt(plaintext, key, nonce, aad, tag.data());
            ciphertext.insert(ciphertext.end(), tag.begin(), tag.end());
            return ciphertext;
        }
        const aes_key_size key_size = traits.key_length == 16   ? aes_key_size::bits_128
                                      : traits.key_length == 24 ? aes_key_size::bits_192
                                                                : aes_key_size::bits_256;
        aes_gcm cipher(key_size, key);
        if (!cipher.is_valid()) {
            return none;
        }
        byte_vector tag(16);
        byte_vector ciphertext = cipher.encrypt(plaintext, nonce, aad, tag.data(), tag.size());
        ciphertext.insert(ciphertext.end(), tag.begin(), tag.end());
        return ciphertext;
    }

    optional<byte_vector> aead_decrypt(const tls_cipher_suite suite, const const_byte_view key,
                                       const const_byte_view nonce, const const_byte_view aad,
                                       const const_byte_view ciphertext_with_tag) {
        const tls_cipher_traits traits = cipher_traits(suite);
        if (traits.key_length == 0 || ciphertext_with_tag.size() < traits.tag_length) {
            return none;
        }
        const size_t body_size = ciphertext_with_tag.size() - traits.tag_length;
        const const_byte_view body(ciphertext_with_tag.data(), body_size);
        const const_byte_view tag(ciphertext_with_tag.data() + body_size, traits.tag_length);
        try {
            if (is_chacha(suite)) {
                return chacha20_poly1305::decrypt(body, key, nonce, aad, tag);
            }
            const aes_key_size key_size = traits.key_length == 16   ? aes_key_size::bits_128
                                          : traits.key_length == 24 ? aes_key_size::bits_192
                                                                    : aes_key_size::bits_256;
            aes_gcm cipher(key_size, key);
            if (!cipher.is_valid()) {
                return none;
            }
            return cipher.decrypt(body, nonce, aad, tag);
        } catch (...) {
            return none;
        }
    }
} // namespace


size_t tls_hash_size(const tls_hash hash) noexcept { return hash == tls_hash::sha384 ? 48 : 32; }

byte_vector tls_hash_digest(const tls_hash hash, const const_byte_view data) { return hash_digest(hash, data); }

byte_vector tls_hmac(const tls_hash hash, const const_byte_view key, const const_byte_view data) {
    const size_t block_size = hash == tls_hash::sha384 ? 128 : 64;
    byte_vector normalized(key.begin(), key.end());
    if (normalized.size() > block_size) {
        normalized = hash_digest(hash, const_byte_view(normalized.data(), normalized.size()));
    }
    normalized.resize(block_size, 0);
    byte_vector inner(block_size);
    byte_vector outer(block_size);
    for (size_t i = 0; i < block_size; ++i) {
        inner[i] = static_cast<byte_t>(normalized[i] ^ 0x36U);
        outer[i] = static_cast<byte_t>(normalized[i] ^ 0x5CU);
    }
    inner.insert(inner.end(), data.begin(), data.end());
    const byte_vector inner_hash = hash_digest(hash, const_byte_view(inner.data(), inner.size()));
    outer.insert(outer.end(), inner_hash.begin(), inner_hash.end());
    return hash_digest(hash, const_byte_view(outer.data(), outer.size()));
}

byte_vector tls_hkdf_extract(const tls_hash hash, const const_byte_view salt, const const_byte_view ikm) {
    return hash == tls_hash::sha384 ? HKDF_SHA384::extract(salt, ikm) : HKDF::extract(salt, ikm);
}

byte_vector tls_hkdf_expand(const tls_hash hash, const const_byte_view prk, const const_byte_view info,
                            const size_t length) {
    return hash == tls_hash::sha384 ? HKDF_SHA384::expand(prk, info, length) : HKDF::expand(prk, info, length);
}

byte_vector tls_hkdf_expand_label(const tls_hash hash, const const_byte_view secret, const string_view label,
                                  const const_byte_view context, const size_t length) {
    static constexpr string_view prefix = "tls13 ";
    byte_writer writer;
    writer.write_be16(static_cast<uint16_t>(length));
    writer.write_u8(static_cast<uint8_t>(6 + label.size()));
    writer.write_bytes(reinterpret_cast<const byte_t*>(prefix.data()), prefix.size());
    writer.write_bytes(reinterpret_cast<const byte_t*>(label.data()), label.size());
    writer.write_u8(static_cast<uint8_t>(context.size()));
    writer.write_bytes(context);
    return tls_hkdf_expand(hash, secret, writer.view(), length);
}

byte_vector tls13_derive_secret(const tls_hash hash, const const_byte_view secret, const string_view label,
                                const const_byte_view transcript) {
    const byte_vector transcript_hash = hash_digest(hash, transcript);
    return tls_hkdf_expand_label(hash, secret, label, const_byte_view(transcript_hash.data(), transcript_hash.size()),
                                 tls_hash_size(hash));
}

byte_vector tls12_prf(const tls_hash hash, const const_byte_view secret, const string_view label,
                      const const_byte_view seed, const size_t length) {
    byte_vector label_seed;
    label_seed.insert(label_seed.end(), label.begin(), label.end());
    label_seed.insert(label_seed.end(), seed);
    const byte_vector full_seed = tls_hmac(hash, secret, label_seed.view());
    byte_vector a = full_seed;
    byte_vector output;
    while (output.size() < length) {
        byte_vector input = a;
        input.insert(input.end(), label_seed.view());
        const byte_vector block = tls_hmac(hash, secret, input.view());
        output.insert(output.end(), block.view());
        a = tls_hmac(hash, secret, a.view());
    }
    output.resize(length);
    return output;
}

optional<vector<tls_extension>> tls_parse_extensions(const const_byte_view extensions) {
    vector<tls_extension> parsed;
    size_t offset = 0;
    while (offset < extensions.size()) {
        if (offset + 4 > extensions.size()) {
            return none;
        }
        const auto type = static_cast<uint16_t>((extensions[offset] << 8) | extensions[offset + 1]);
        const auto length = static_cast<uint16_t>((extensions[offset + 2] << 8) | extensions[offset + 3]);
        offset += 4;
        if (offset + length > extensions.size()) {
            return none;
        }
        for (const tls_extension& existing: parsed) {
            if (existing.type == type) {
                return none;
            }
        }
        parsed.push_back(tls_extension{type, const_byte_view(extensions.data() + offset, length)});
        offset += length;
    }
    return parsed;
}

bool tls_find_extension(const vector<tls_extension>& extensions, const uint16_t type, const_byte_view& value) noexcept {
    for (const tls_extension& extension: extensions) {
        if (extension.type == type) {
            value = extension.value;
            return true;
        }
    }
    return false;
}

uint32_t tls_obfuscated_ticket_age(const uint32_t age_add, const milliseconds elapsed) noexcept {
    const uint64_t elapsed_clamp =
            elapsed.count() > 0 ? static_cast<uint64_t>(elapsed.count()) : static_cast<uint64_t>(0);
    return static_cast<uint32_t>(static_cast<uint64_t>(age_add) + elapsed_clamp);
}

bool tls_ticket_age_valid(const uint32_t obfuscated_age, const uint32_t age_add, const milliseconds expected,
                          const milliseconds window) noexcept {
    if (expected.count() < 0 || window.count() < 0) {
        return false;
    }
    constexpr milliseconds modulus = 0x100000000LL;
    const milliseconds reported(obfuscated_age - age_add);
    milliseconds difference = reported - expected;
    if (difference > modulus / 2) {
        difference -= modulus;
    } else if (difference < -(modulus / 2)) {
        difference += modulus;
    }
    return difference >= -window && difference <= window;
}

void tls_record_layer::init(const tls_version version, const tls_traffic_keys& keys, const bool is_server) {
    version_ = version;
    keys_ = keys;
    is_server_ = is_server;
    sequence_ = 0;
}

byte_vector tls_record_layer::nonce() const {
    if (version_ == tls_version::tls_1_3) {
        return xor_nonce(keys_.iv.view(), sequence_, 12);
    }
    if (is_chacha(keys_.suite)) {
        return xor_nonce(keys_.iv.view(), sequence_, 12);
    }
    byte_writer writer;
    writer.write_be64(sequence_);
    return move(writer.buffer());
}

byte_vector tls_record_layer::seal(const tls_content_type type, const const_byte_view plaintext) {
    if (sequence_ >= max_records_per_key) {
        return {};
    }
    const tls_cipher_traits traits = cipher_traits(keys_.suite);
    if (version_ == tls_version::tls_1_3 && plaintext.size() > 16384) {
        return {};
    }
    byte_vector inner(plaintext);
    byte_writer aad;
    byte_vector prefix;
    byte_vector nonce_value;
    if (version_ == tls_version::tls_1_3) {
        inner.push_back(static_cast<byte_t>(type));
        aad.write_u8(0x17U);
        aad.write_u8(0x03U);
        aad.write_u8(0x03U);
        aad.write_be16(static_cast<uint16_t>(inner.size() + traits.tag_length));
        nonce_value = nonce();
    } else {
        const auto length = static_cast<size_t>(plaintext.size());
        aad.write_be64(sequence_);
        aad.write_u8(static_cast<byte_t>(type));
        aad.write_u8(0x03U);
        aad.write_u8(0x03U);
        aad.write_be16(static_cast<uint16_t>(length));
        if (is_chacha(keys_.suite)) {
            nonce_value = nonce();
        } else {
            prefix = nonce();
            nonce_value = keys_.iv;
            nonce_value.insert(nonce_value.end(), prefix.view());
        }
    }
    optional<byte_vector> ciphertext;
    try {
        ciphertext = aead_encrypt(keys_.suite, keys_.key.view(), nonce_value.view(), aad.view(), inner.view());
    } catch (...) {
        return {};
    }
    ++sequence_;
    if (!ciphertext) {
        return {};
    }
    prefix.insert(prefix.end(), ciphertext->view());
    return prefix;
}

optional<byte_vector> tls_record_layer::open(const tls_content_type record, tls_content_type& type,
                                             const const_byte_view payload) {
    if (sequence_ >= max_records_per_key) {
        return none;
    }
    const tls_cipher_traits traits = cipher_traits(keys_.suite);
    if (payload.size() < traits.tag_length) {
        return none;
    }
    if (version_ == tls_version::tls_1_3 && payload.size() > 16640) {
        return none;
    }
    byte_writer aad;
    byte_vector nonce_value;
    const_byte_view body = payload;
    if (version_ == tls_version::tls_1_3) {
        aad.write_u8(0x17U);
        aad.write_u8(0x03U);
        aad.write_u8(0x03U);
        aad.write_be16(static_cast<uint16_t>(payload.size()));
        nonce_value = nonce();
    } else {
        aad.write_be64(sequence_);
        aad.write_u8(static_cast<byte_t>(record));
        aad.write_u8(0x03U);
        aad.write_u8(0x03U);
        const size_t explicit_overhead = is_chacha(keys_.suite) ? 0 : 8;
        if (payload.size() < explicit_overhead + traits.tag_length) {
            return none;
        }
        aad.write_be16(static_cast<uint16_t>(payload.size() - traits.tag_length - explicit_overhead));
        if (is_chacha(keys_.suite)) {
            nonce_value = nonce();
        } else {
            if (payload.size() < 8 + traits.tag_length) {
                return none;
            }
            body = const_byte_view(payload.data() + 8, payload.size() - 8);
            nonce_value = keys_.iv;
            nonce_value.insert(nonce_value.end(), payload.data(), payload.data() + 8);
        }
    }
    optional<byte_vector> plaintext = aead_decrypt(keys_.suite, keys_.key.view(), nonce_value.view(), aad.view(), body);
    ++sequence_;
    if (!plaintext) {
        return none;
    }
    if (version_ == tls_version::tls_1_3) {
        size_t end = plaintext->size();
        while (end > 0 && (*plaintext)[end - 1] == 0) {
            --end;
        }
        if (end == 0) {
            return none;
        }
        type = static_cast<tls_content_type>((*plaintext)[end - 1]);
        return byte_vector(plaintext->begin(), plaintext->begin() + static_cast<ptrdiff_t>(end - 1));
    }
    type = record;
    return plaintext;
}

NEFORCE_END_NAMESPACE__
