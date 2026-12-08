#include <NeForce/network/http/http3/quic_crypto.hpp>
#include <NeForce/core/algorithm/type_erase.hpp>
#include <NeForce/core/string/string.hpp>
#include <openssl/bio.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    byte_vector sha256(const byte_vector& data) {
        byte_vector digest(32);
        unsigned int length = 0;
        EVP_Digest(data.data(), data.size(), digest.data(), &length, EVP_sha256(), nullptr);
        digest.resize(length);
        return digest;
    }

    byte_vector hmac_sha256(const byte_vector& key, const byte_vector& data) {
        byte_vector output(32);
        unsigned int length = 0;
        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), data.data(), data.size(), output.data(), &length);
        output.resize(length);
        return output;
    }

    byte_vector expand_label_with_context(const byte_vector& secret, const char* label, const byte_vector& context,
                                          const size_t length) {
        const size_t label_length = string_length(label);
        byte_vector info;
        info.reserve(2 + 1 + 6 + label_length + 1 + context.size());
        info.push_back(static_cast<byte_t>((length >> 8) & 0xFF));
        info.push_back(static_cast<byte_t>(length & 0xFF));
        info.push_back(static_cast<byte_t>(6 + label_length));
        constexpr string_view prefix = "tls13 ";
        info.insert(info.end(), prefix.data(), prefix.data() + 6);
        info.insert(info.end(), label, label + label_length);
        info.push_back(static_cast<byte_t>(context.size()));
        info.insert(info.end(), context.begin(), context.end());
        return quic_hkdf_expand(secret, info, length);
    }

    constexpr byte_t quic_initial_salt[] = {0x38, 0x76, 0x2c, 0xf7, 0xf5, 0x59, 0x34, 0xb3, 0x4d, 0x17,
                                            0x9a, 0xe6, 0xa4, 0xc8, 0x0c, 0xad, 0xcc, 0xbb, 0x7f, 0x0a};
} // namespace


byte_vector quic_sha256(const byte_vector& data) { return sha256(data); }

vector<byte_t> quic_hkdf_extract(const byte_vector& salt, const byte_vector& ikm) {
    byte_vector actual_salt = salt;
    if (actual_salt.empty()) {
        actual_salt.assign(32, 0);
    }
    byte_vector output(32);
    unsigned int length = 0;
    HMAC(EVP_sha256(), actual_salt.data(), static_cast<int>(actual_salt.size()), ikm.data(), ikm.size(), output.data(),
         &length);
    output.resize(length);
    return output;
}

byte_vector quic_hkdf_expand(const byte_vector& prk, const byte_vector& info, const size_t length) {
    byte_vector output;
    output.reserve(length);
    byte_vector block;
    byte_t counter = 1;
    while (output.size() < length) {
        byte_vector data = block;
        data.insert(data.end(), info.begin(), info.end());
        data.push_back(counter);
        block = hmac_sha256(prk, data);
        const size_t remaining = length - output.size();
        output.insert(output.end(), block.begin(),
                      block.begin() + static_cast<ptrdiff_t>(min(remaining, block.size())));
        ++counter;
    }
    return output;
}

byte_vector quic_hkdf_expand_label(const byte_vector& secret, const string_view label, const byte_vector& context,
                                   const size_t length) {
    const string own = label;
    return expand_label_with_context(secret, own.data(), context, length);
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
    const byte_vector salt(begin(quic_initial_salt), end(quic_initial_salt));
    const byte_vector initial_secret = quic_hkdf_extract(salt, destination_connection_id);
    const byte_vector client_secret = quic_hkdf_expand_label(initial_secret, "client in", {}, 32);
    const byte_vector server_secret = quic_hkdf_expand_label(initial_secret, "server in", {}, 32);
    client = quic_derive_packet_keys(client_secret);
    server = quic_derive_packet_keys(server_secret);
}

bool quic_aead_encrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                       const byte_vector& plaintext, byte_vector& ciphertext, byte_t tag[16]) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        return false;
    }
    bool ok = false;
    int length = 0;
    ciphertext.resize(plaintext.size());
    if (EVP_EncryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
        EVP_EncryptInit_ex(ctx, nullptr, nullptr, key, nonce) == 1 &&
        (aad.empty() || EVP_EncryptUpdate(ctx, nullptr, &length, aad.data(), static_cast<int>(aad.size())) == 1) &&
        (plaintext.empty() || EVP_EncryptUpdate(ctx, ciphertext.data(), &length, plaintext.data(),
                                                static_cast<int>(plaintext.size())) == 1) &&
        EVP_EncryptFinal_ex(ctx, ciphertext.data() + length, &length) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1) {
        ok = true;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool quic_aead_decrypt(const byte_t key[16], const byte_t nonce[12], const byte_vector& aad,
                       const byte_vector& ciphertext, const byte_t tag[16], byte_vector& plaintext) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        return false;
    }
    bool ok = false;
    int length = 0;
    plaintext.resize(ciphertext.size());
    if (EVP_DecryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
        EVP_DecryptInit_ex(ctx, nullptr, nullptr, key, nonce) == 1 &&
        (aad.empty() || EVP_DecryptUpdate(ctx, nullptr, &length, aad.data(), static_cast<int>(aad.size())) == 1) &&
        (ciphertext.empty() || EVP_DecryptUpdate(ctx, plaintext.data(), &length, ciphertext.data(),
                                                 static_cast<int>(ciphertext.size())) == 1) &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, const_cast<byte_t*>(tag)) == 1 &&
        EVP_DecryptFinal_ex(ctx, plaintext.data() + length, &length) == 1) {
        ok = true;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool quic_header_protection_mask(const byte_t hp_key[16], const byte_t sample[16], byte_t mask[5]) {
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) {
        return false;
    }
    byte_t encrypted[32] = {};
    int out_length = 0;
    const bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_128_ecb(), nullptr, hp_key, nullptr) == 1 &&
                    EVP_CIPHER_CTX_set_padding(ctx, 0) == 1 &&
                    EVP_EncryptUpdate(ctx, encrypted, &out_length, sample, 16) == 1;
    if (ok) {
        memory_copy(mask, encrypted, 5);
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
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
    const byte_vector zeros(32, 0);
    schedule.early_secret = quic_hkdf_extract({}, zeros);
    const byte_vector derived_early = quic_hkdf_expand_label(schedule.early_secret, "derived", {}, 32);
    schedule.handshake_secret = quic_hkdf_extract(derived_early, shared_secret);
    schedule.client_hs_secret = quic_hkdf_expand_label(schedule.handshake_secret, "c hs traffic", hello_hash, 32);
    schedule.server_hs_secret = quic_hkdf_expand_label(schedule.handshake_secret, "s hs traffic", hello_hash, 32);
    const byte_vector derived_handshake = quic_hkdf_expand_label(schedule.handshake_secret, "derived", {}, 32);
    schedule.master_secret = quic_hkdf_extract(derived_handshake, zeros);
    schedule.client_ap_secret =
            quic_hkdf_expand_label(schedule.master_secret, "c ap traffic", server_finished_hash, 32);
    schedule.server_ap_secret =
            quic_hkdf_expand_label(schedule.master_secret, "s ap traffic", server_finished_hash, 32);
    schedule.exporter_secret = quic_hkdf_expand_label(schedule.master_secret, "exp master", server_finished_hash, 32);
    return schedule;
}

byte_vector quic_tls13_finished_verify_data(const byte_vector& base_secret, const byte_vector& transcript_hash) {
    const byte_vector finished_key = quic_hkdf_expand_label(base_secret, "finished", {}, 32);
    return hmac_sha256(finished_key, transcript_hash);
}

bool quic_x25519_keypair(byte_vector& private_key, byte_vector& public_key) {
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
    EVP_PKEY* key = nullptr;
    if (ctx == nullptr || EVP_PKEY_keygen_init(ctx) != 1 || EVP_PKEY_keygen(ctx, &key) != 1) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }
    size_t length = 0;
    EVP_PKEY_get_raw_private_key(key, nullptr, &length);
    private_key.resize(length);
    EVP_PKEY_get_raw_private_key(key, private_key.data(), &length);
    length = 0;
    EVP_PKEY_get_raw_public_key(key, nullptr, &length);
    public_key.resize(length);
    EVP_PKEY_get_raw_public_key(key, public_key.data(), &length);
    EVP_PKEY_free(key);
    EVP_PKEY_CTX_free(ctx);
    return private_key.size() == 32 && public_key.size() == 32;
}

bool quic_x25519_shared_secret(const byte_vector& private_key, const byte_vector& peer_public_key,
                               byte_vector& shared_secret) {
    EVP_PKEY* key = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, private_key.data(), private_key.size());
    EVP_PKEY* peer =
            EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, peer_public_key.data(), peer_public_key.size());
    EVP_PKEY_CTX* ctx = key == nullptr ? nullptr : EVP_PKEY_CTX_new(key, nullptr);
    bool ok = false;
    size_t length = 0;
    if (peer != nullptr && ctx != nullptr && EVP_PKEY_derive_init(ctx) == 1 &&
        EVP_PKEY_derive_set_peer(ctx, peer) == 1 && EVP_PKEY_derive(ctx, nullptr, &length) == 1) {
        shared_secret.resize(length);
        ok = EVP_PKEY_derive(ctx, shared_secret.data(), &length) == 1;
    }
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(key);
    return ok;
}

bool quic_tls13_sign(const string_view private_key_pem, const byte_vector& content, byte_vector& signature,
                     uint16_t& scheme) {
    BIO* bio = BIO_new_mem_buf(private_key_pem.data(), static_cast<int>(private_key_pem.size()));
    if (bio == nullptr) {
        return false;
    }
    EVP_PKEY* key = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    if (key == nullptr) {
        return false;
    }
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_PKEY_CTX* pctx = nullptr;
    bool ok = false;
    if (ctx != nullptr && EVP_DigestSignInit(ctx, &pctx, EVP_sha256(), nullptr, key) == 1) {
        if (EVP_PKEY_base_id(key) == EVP_PKEY_RSA) {
            scheme = 0x0804;
            EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING);
            EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, RSA_PSS_SALTLEN_DIGEST);
        } else if (EVP_PKEY_base_id(key) == EVP_PKEY_EC) {
            scheme = 0x0403;
        } else {
            EVP_MD_CTX_free(ctx);
            EVP_PKEY_free(key);
            return false;
        }
        size_t length = 0;
        if (EVP_DigestSign(ctx, nullptr, &length, content.data(), content.size()) == 1) {
            signature.resize(length);
            ok = EVP_DigestSign(ctx, signature.data(), &length, content.data(), content.size()) == 1;
            signature.resize(length);
        }
    }
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    return ok;
}

bool quic_tls13_verify(const byte_vector& certificate_der, const uint16_t scheme, const byte_vector& content,
                       const byte_vector& signature) {
    const unsigned char* data = certificate_der.data();
    X509* certificate = d2i_X509(nullptr, &data, static_cast<long>(certificate_der.size()));
    if (certificate == nullptr) {
        return false;
    }
    EVP_PKEY* key = X509_get_pubkey(certificate);
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_PKEY_CTX* pctx = nullptr;
    bool ok = false;
    if (key != nullptr && ctx != nullptr && EVP_DigestVerifyInit(ctx, &pctx, EVP_sha256(), nullptr, key) == 1) {
        if (scheme == 0x0804) {
            EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING);
            EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, RSA_PSS_SALTLEN_DIGEST);
        }
        ok = EVP_DigestVerify(ctx, signature.data(), signature.size(), content.data(), content.size()) == 1;
    }
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    X509_free(certificate);
    return ok;
}

bool quic_certificate_to_der(const string_view certificate_pem, byte_vector& certificate_der) {
    BIO* bio = BIO_new_mem_buf(certificate_pem.data(), static_cast<int>(certificate_pem.size()));
    if (bio == nullptr) {
        return false;
    }
    X509* certificate = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    if (certificate == nullptr) {
        return false;
    }
    const int length = i2d_X509(certificate, nullptr);
    if (length <= 0) {
        X509_free(certificate);
        return false;
    }
    certificate_der.resize(static_cast<size_t>(length));
    unsigned char* output = certificate_der.data();
    i2d_X509(certificate, &output);
    X509_free(certificate);
    return true;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
