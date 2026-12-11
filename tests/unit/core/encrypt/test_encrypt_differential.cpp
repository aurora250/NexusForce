#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/encrypt/chacha20_poly1305.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    aes_key_size key_size_of(const uint64_t bits) {
        switch (bits) {
            case 128:
                return aes_key_size::bits_128;
            case 192:
                return aes_key_size::bits_192;
            case 256:
                return aes_key_size::bits_256;
            default:
                throw value_exception("invalid AES key size");
        }
    }

    bool is_big_input(const json_value& value) { return value.is_object(); }

    void check_ciphertext_store(const json_value& c, const byte_vector& ciphertext, const string& id) {
        const json_value* expected = test::optional_member(c, "ct");
        if (expected != nullptr) {
            test::expect_hex(ciphertext, test::as_text(*expected), id + " ciphertext");
            return;
        }
        const json_value* digest = test::optional_member(c, "ct_sha256");
        ASSERT_NE(digest, nullptr) << id.data();
        test::expect_hex(SHA256::hash(ciphertext.view()), test::as_text(*digest), id + " ciphertext digest");
    }

    void check_aes_gcm_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const byte_vector nonce = test::bytes_of(test::member_or_throw(c, "nonce"));
        const byte_vector aad = test::bytes_of(test::member_or_throw(c, "aad"));
        const json_value& pt_value = test::member_or_throw(c, "pt");
        const byte_vector plaintext = is_big_input(pt_value) ? test::resolve_input(pt_value) : test::bytes_of(pt_value);
        const size_t tag_length = static_cast<size_t>(test::as_u64(test::member_or_throw(c, "tag_len")));
        const byte_vector expected_tag = test::bytes_of(test::member_or_throw(c, "tag"));
        ASSERT_EQ(expected_tag.size(), tag_length);

        aes_gcm cipher(key_size_of(test::as_u64(test::member_or_throw(c, "key_bits"))), key.view());
        ASSERT_TRUE(cipher.is_valid());
        byte_vector tag(tag_length);
        const byte_vector ciphertext =
                cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), tag_length);
        check_ciphertext_store(c, ciphertext, id);
        test::expect_bytes(tag, expected_tag, id + " tag");
        EXPECT_EQ(ciphertext.size(), plaintext.size());

        const byte_vector recovered = cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tag.view());
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");

        if (plaintext.size() > 65536) {
            return;
        }
        byte_vector tampered = tag;
        tampered[tampered.size() / 2] ^= 0x01;
        EXPECT_THROW(static_cast<void>(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(), tampered.view())),
                     value_exception);

        byte_vector wrong_aad = aad;
        wrong_aad.push_back(0x7F);
        EXPECT_THROW(static_cast<void>(cipher.decrypt(ciphertext.view(), nonce.view(), wrong_aad.view(), tag.view())),
                     value_exception);

        byte_vector wrong_nonce = nonce;
        wrong_nonce[wrong_nonce.size() - 1] ^= 0x80;
        EXPECT_THROW(static_cast<void>(cipher.decrypt(ciphertext.view(), wrong_nonce.view(), aad.view(), tag.view())),
                     value_exception);

        if (!ciphertext.empty()) {
            byte_vector tampered_ct = ciphertext;
            tampered_ct[0] ^= 0x01;
            EXPECT_THROW(static_cast<void>(cipher.decrypt(tampered_ct.view(), nonce.view(), aad.view(), tag.view())),
                         value_exception);
        }
    }

    void check_static_gcm_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const byte_vector nonce = test::bytes_of(test::member_or_throw(c, "nonce"));
        const byte_vector aad = test::bytes_of(test::member_or_throw(c, "aad"));
        const byte_vector plaintext = test::bytes_of(test::member_or_throw(c, "pt"));
        const size_t tag_length = static_cast<size_t>(test::as_u64(test::member_or_throw(c, "tag_len")));
        const byte_vector expected_tag = test::bytes_of(test::member_or_throw(c, "tag"));

        byte_vector tag(tag_length);
        const byte_vector ciphertext =
                AES256::encrypt_gcm(plaintext.view(), key.view(), nonce.view(), aad.view(), tag.data(), tag_length);
        check_ciphertext_store(c, ciphertext, id);
        test::expect_bytes(tag, expected_tag, id + " tag");
        const byte_vector recovered =
                AES256::decrypt_gcm(ciphertext.view(), key.view(), nonce.view(), aad.view(), tag.view(), tag_length);
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");

        byte_vector tampered = tag;
        tampered[0] ^= 0x02;
        EXPECT_THROW(AES256::decrypt_gcm(ciphertext.view(), key.view(), nonce.view(), aad.view(), tampered.view(),
                                         tag_length),
                     value_exception);
    }

    void check_ecb_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const string algo = test::as_text(test::member_or_throw(c, "algo"));
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const json_value& pt_value = test::member_or_throw(c, "pt");
        const byte_vector plaintext = is_big_input(pt_value) ? test::resolve_input(pt_value) : test::bytes_of(pt_value);
        byte_vector ciphertext;
        if (algo == "aes128_ecb") {
            ciphertext = AES128::encrypt_ecb(plaintext.view(), key.view());
        } else {
            ciphertext = AES256::encrypt_ecb(plaintext.view(), key.view());
        }
        check_ciphertext_store(c, ciphertext, id);
        const byte_vector recovered = algo == "aes128_ecb" ? AES128::decrypt_ecb(ciphertext.view(), key.view())
                                                           : AES256::decrypt_ecb(ciphertext.view(), key.view());
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");
    }

    void check_cbc_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const byte_vector iv = test::bytes_of(test::member_or_throw(c, "iv"));
        const byte_vector plaintext = test::bytes_of(test::member_or_throw(c, "pt"));
        const byte_vector ciphertext = AES256::encrypt_cbc(plaintext.view(), key.view(), iv.view());
        check_ciphertext_store(c, ciphertext, id);
        const byte_vector recovered = AES256::decrypt_cbc(ciphertext.view(), key.view(), iv.view());
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");
    }

    void check_pkcs7_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const string algo = test::as_text(test::member_or_throw(c, "algo"));
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const byte_vector plaintext = test::bytes_of(test::member_or_throw(c, "pt"));
        const json_value* iv_value = test::optional_member(c, "iv");
        byte_vector ciphertext;
        byte_vector recovered;
        if (iv_value == nullptr) {
            ciphertext = AES256::encrypt_ecb_pkcs7(plaintext.view(), key.view());
            check_ciphertext_store(c, ciphertext, id);
            recovered = AES256::decrypt_ecb_pkcs7(ciphertext.view(), key.view());
        } else {
            const byte_vector iv = test::bytes_of(*iv_value);
            ciphertext = AES256::encrypt_cbc_pkcs7(plaintext.view(), key.view(), iv.view());
            check_ciphertext_store(c, ciphertext, id);
            recovered = AES256::decrypt_cbc_pkcs7(ciphertext.view(), key.view(), iv.view());
        }
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");
        EXPECT_EQ(ciphertext.size() % 16, 0U);
    }

    void check_chacha_case(const json_value& c) {
        const string id = test::as_text(test::member_or_throw(c, "id"));
        SCOPED_TRACE(id.data());
        const byte_vector key = test::bytes_of(test::member_or_throw(c, "key"));
        const byte_vector nonce = test::bytes_of(test::member_or_throw(c, "nonce"));
        const byte_vector aad = test::bytes_of(test::member_or_throw(c, "aad"));
        const json_value& pt_value = test::member_or_throw(c, "pt");
        const byte_vector plaintext = is_big_input(pt_value) ? test::resolve_input(pt_value) : test::bytes_of(pt_value);
        const byte_vector expected_tag = test::bytes_of(test::member_or_throw(c, "tag"));
        byte_vector tag(16);
        const byte_vector ciphertext =
                chacha20_poly1305::encrypt(plaintext.view(), key.view(), nonce.view(), aad.view(), tag.data());
        check_ciphertext_store(c, ciphertext, id);
        test::expect_bytes(tag, expected_tag, id + " tag");
        const byte_vector recovered =
                chacha20_poly1305::decrypt(ciphertext.view(), key.view(), nonce.view(), aad.view(), tag.view());
        test::expect_bytes(recovered, plaintext, id + " decrypted plaintext");
        if (plaintext.size() > 65536) {
            return;
        }
        byte_vector tampered = tag;
        tampered[15] ^= 0x04;
        EXPECT_THROW(
                chacha20_poly1305::decrypt(ciphertext.view(), key.view(), nonce.view(), aad.view(), tampered.view()),
                value_exception);
        byte_vector wrong_aad = aad;
        wrong_aad.push_back(0x01);
        EXPECT_THROW(
                chacha20_poly1305::decrypt(ciphertext.view(), key.view(), nonce.view(), wrong_aad.view(), tag.view()),
                value_exception);
    }
} // namespace


TEST(EncryptDifferential, ReferenceVectors) {
    const test::fixture vectors("encrypt/encrypt_differential.json");
    const json_value& root = vectors.root();
    const json_value& cases = test::member_or_throw(root, "cases");
    ASSERT_TRUE(cases.is_array());
    ASSERT_GT(cases.as_array().size(), 150U);

    for (const json_value& c: cases.as_array()) {
        const string algo = test::as_text(test::member_or_throw(c, "algo"));
        if (algo == "aes_gcm") {
            check_aes_gcm_case(c);
        } else if (algo == "aes256_static_gcm") {
            check_static_gcm_case(c);
        } else if (algo == "aes128_ecb" || algo == "aes256_ecb") {
            check_ecb_case(c);
        } else if (algo == "aes256_cbc") {
            check_cbc_case(c);
        } else if (algo == "aes256_ecb_pkcs7" || algo == "aes256_cbc_pkcs7") {
            check_pkcs7_case(c);
        } else if (algo == "chacha20poly1305") {
            check_chacha_case(c);
        } else {
            FAIL() << "unknown algorithm " << algo.data();
        }
    }
}

TEST(EncryptDifferential, AesGcmParameterValidation) {
    const byte_vector key = test::pattern_bytes(0x11, 16);
    const byte_vector nonce = test::pattern_bytes(0x22, 12);
    const byte_vector aad = test::pattern_bytes(0x33, 5);
    const byte_vector plaintext = test::pattern_bytes(0x44, 32);

    aes_gcm uninitialized;
    EXPECT_FALSE(uninitialized.is_valid());
    EXPECT_EQ(uninitialized.key_size(), 0U);
    byte_vector tag(16);
    EXPECT_THROW(static_cast<void>(
                         uninitialized.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), tag.size())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(aes_gcm(aes_key_size::bits_256, key.view())), value_exception);
    EXPECT_THROW(static_cast<void>(aes_gcm(aes_key_size::bits_128, test::pattern_bytes(0x55, 32).view())),
                 value_exception);

    aes_gcm cipher(aes_key_size::bits_128, key.view());
    EXPECT_THROW(static_cast<void>(cipher.encrypt(plaintext.view(), const_byte_view{}, aad.view(), tag.data(), 16)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), nullptr, 16)),
                 value_exception);
    for (const size_t bad_tag: {0U, 1U, 3U, 17U, 32U}) {
        EXPECT_THROW(static_cast<void>(cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), bad_tag)),
                     value_exception)
                << bad_tag;
    }
    const byte_vector ciphertext = cipher.encrypt(plaintext.view(), nonce.view(), aad.view(), tag.data(), 16);
    for (const size_t bad_tag: {0U, 3U, 17U}) {
        EXPECT_THROW(static_cast<void>(cipher.decrypt(ciphertext.view(), nonce.view(), aad.view(),
                                                      const_byte_view(tag.data(), bad_tag))),
                     value_exception)
                << bad_tag;
    }
}

TEST(EncryptDifferential, AesGcmLengthLimitRejected) {
    const byte_t dummy[16] = {};
    const size_t limit = (static_cast<size_t>(1) << 36) - 32;
    const const_byte_view oversized(dummy, limit + 1);
    const byte_vector key = test::pattern_bytes(0x5A, 32);
    const byte_vector nonce = test::pattern_bytes(0x5B, 12);
    byte_vector tag(16);
    EXPECT_THROW(static_cast<void>(
                         AES256::encrypt_gcm(oversized, key.view(), nonce.view(), const_byte_view{}, tag.data(), 16)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(
                         AES256::decrypt_gcm(oversized, key.view(), nonce.view(), const_byte_view{}, tag.view(), 16)),
                 value_exception);
    aes_gcm cipher(aes_key_size::bits_256, key.view());
    EXPECT_THROW(static_cast<void>(cipher.encrypt(oversized, nonce.view(), const_byte_view{}, tag.data(), 16)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(cipher.decrypt(oversized, nonce.view(), const_byte_view{}, tag.view())),
                 value_exception);
}

TEST(EncryptDifferential, AesGcmContextInvocationLimit) {
    const byte_vector key = test::pattern_bytes(0x66, 32);
    const byte_vector nonce = test::pattern_bytes(0x77, 12);
    const byte_vector aad = test::pattern_bytes(0x88, 3);
    const byte_vector plaintext = test::pattern_bytes(0x99, 48);
    EXPECT_EQ(AES256_gcm_context::default_max_invocations(), 1ULL << 32);

    AES256_gcm_context limited(key.view(), nonce.view(), 2);
    EXPECT_EQ(limited.max_invocations(), 2U);
    byte_vector tag(16);
    const byte_vector first = limited.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size());
    const byte_vector second = limited.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size());
    EXPECT_EQ(first, second);
    EXPECT_EQ(limited.invocations(), 2U);
    EXPECT_THROW(static_cast<void>(limited.encrypt(plaintext.view(), aad.view(), tag.data(), tag.size())),
                 value_exception);

    AES256_gcm_context decrypt_limited(key.view(), nonce.view(), 1);
    const byte_vector recovered = decrypt_limited.decrypt(first.view(), aad.view(), tag.view(), tag.size());
    EXPECT_EQ(recovered, plaintext);
    EXPECT_THROW(static_cast<void>(decrypt_limited.decrypt(first.view(), aad.view(), tag.view(), tag.size())),
                 value_exception);

    EXPECT_THROW(static_cast<void>(AES256_gcm_context(key.view(), nonce.view(), 0)), value_exception);
    EXPECT_THROW(static_cast<void>(AES256_gcm_context(test::pattern_bytes(0xAA, 16).view(), nonce.view(), 1)),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256_gcm_context(key.view(), const_byte_view{}, 1)), value_exception);
}

TEST(EncryptDifferential, BlockCipherParameterValidation) {
    const byte_vector key128 = test::pattern_bytes(0x01, 16);
    const byte_vector key256 = test::pattern_bytes(0x02, 32);
    const byte_vector block = test::pattern_bytes(0x03, 16);
    const byte_vector iv = test::pattern_bytes(0x04, 16);

    EXPECT_THROW(static_cast<void>(AES128::encrypt_ecb(block.view(), const_byte_view{})), value_exception);
    EXPECT_THROW(static_cast<void>(AES128::encrypt_ecb(block.view(), test::pattern_bytes(0x05, 15).view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES128::encrypt_ecb(test::pattern_bytes(0x06, 17).view(), key128.view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_ecb(block.view(), key128.view())), value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_ecb(test::pattern_bytes(0x07, 20).view(), key256.view())),
                 value_exception);
    EXPECT_THROW(static_cast<void>(AES256::encrypt_cbc(block.view(), key256.view(), const_byte_view{})),
                 value_exception);
    EXPECT_THROW(
            static_cast<void>(AES256::encrypt_cbc(block.view(), key256.view(), test::pattern_bytes(0x08, 15).view())),
            value_exception);
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc(test::pattern_bytes(0x09, 24).view(), key256.view(), iv.view())),
                 value_exception);

    EXPECT_TRUE(AES128::encrypt_ecb(const_byte_view{}, key128.view()).empty());
    EXPECT_TRUE(AES128::decrypt_ecb(const_byte_view{}, key128.view()).empty());
    EXPECT_TRUE(AES256::encrypt_cbc(const_byte_view{}, key256.view(), iv.view()).empty());
}

TEST(EncryptDifferential, Pkcs7RejectsInvalidPadding) {
    const byte_vector key = test::pattern_bytes(0x0A, 32);
    const byte_vector iv = test::pattern_bytes(0x0B, 16);
    byte_vector zero_padding(16, 0x41);
    zero_padding[15] = 0x00;
    const byte_vector zero_ciphertext = AES256::encrypt_ecb(zero_padding.view(), key.view());
    EXPECT_THROW(static_cast<void>(AES256::decrypt_ecb_pkcs7(zero_ciphertext.view(), key.view())), value_exception);

    byte_vector oversized(16, 0x41);
    oversized[15] = 0x11;
    EXPECT_THROW(AES256::decrypt_ecb_pkcs7(AES256::encrypt_ecb(oversized.view(), key.view()).view(), key.view()),
                 value_exception);

    byte_vector inconsistent(16, 0x41);
    inconsistent[14] = 0x03;
    inconsistent[15] = 0x02;
    EXPECT_THROW(AES256::decrypt_ecb_pkcs7(AES256::encrypt_ecb(inconsistent.view(), key.view()).view(), key.view()),
                 value_exception);
    const byte_vector cbc_ciphertext = AES256::encrypt_cbc(inconsistent.view(), key.view(), iv.view());
    EXPECT_THROW(static_cast<void>(AES256::decrypt_cbc_pkcs7(cbc_ciphertext.view(), key.view(), iv.view())),
                 value_exception);

    const byte_vector empty_plaintext;
    const byte_vector padded = AES256::encrypt_ecb_pkcs7(empty_plaintext.view(), key.view());
    EXPECT_EQ(padded.size(), 16U);
    EXPECT_TRUE(AES256::decrypt_ecb_pkcs7(padded.view(), key.view()).empty());
}

TEST(EncryptDifferential, ChaChaParameterValidation) {
    const byte_vector key = test::pattern_bytes(0x0C, 32);
    const byte_vector nonce = test::pattern_bytes(0x0D, 12);
    const byte_vector aad = test::pattern_bytes(0x0E, 4);
    const byte_vector plaintext = test::pattern_bytes(0x0F, 33);
    byte_vector tag(16);
    EXPECT_THROW(chacha20_poly1305::encrypt(plaintext.view(), test::pattern_bytes(0x10, 31).view(), nonce.view(),
                                            aad.view(), tag.data()),
                 value_exception);
    EXPECT_THROW(chacha20_poly1305::encrypt(plaintext.view(), key.view(), test::pattern_bytes(0x11, 8).view(),
                                            aad.view(), tag.data()),
                 value_exception);
    EXPECT_THROW(static_cast<void>(
                         chacha20_poly1305::encrypt(plaintext.view(), key.view(), nonce.view(), aad.view(), nullptr)),
                 value_exception);
    const byte_vector ciphertext =
            chacha20_poly1305::encrypt(plaintext.view(), key.view(), nonce.view(), aad.view(), tag.data());
    EXPECT_THROW(chacha20_poly1305::decrypt(ciphertext.view(), key.view(), nonce.view(), aad.view(),
                                            const_byte_view(tag.data(), 15)),
                 value_exception);
}
