#include <NeForce/core/algorithm/compare.hpp>
#include <NeForce/core/algorithm/shift.hpp>
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/curve25519.hpp>
#include <NeForce/core/crypto/ecc.hpp>
#include <NeForce/core/crypto/ed448.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/rsa.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/encrypt/chacha20_poly1305.hpp>
#include <NeForce/core/hash/hmac.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    using test::as_text;
    using test::as_u64;
    using test::fixture;
    using test::member_or_throw;
    using test::optional_member;

    string text_of(const json_value& value) { return as_text(value); }
    byte_vector bytes_of(const json_value& value) {
        const string text = as_text(value);
        return text.empty() ? byte_vector{} : test::hex_bytes(text);
    }

    string group_text(const json_value& group, const char* key) { return as_text(member_or_throw(group, key)); }

    bool has_flag(const json_value& test_case, const string& name) {
        const json_value* flags = optional_member(test_case, "flags");
        if (flags == nullptr) {
            return false;
        }
        for (const json_value& flag: flags->as_array()) {
            if (as_text(flag) == name) {
                return true;
            }
        }
        return false;
    }

    string result_of(const json_value& test_case) { return as_text(member_or_throw(test_case, "result")); }

    string case_id(const json_value& test_case) {
        const json_value& value = member_or_throw(test_case, "tcId");
        return value.is_number() ? to_string(as_u64(value)) : as_text(value);
    }

    bool is_zero(const byte_vector& value) {
        for (const byte_t byte: value) {
            if (byte != 0) {
                return false;
            }
        }
        return true;
    }

    template <typename Function>
    bool throws(Function&& function) {
        try {
            function();
            return false;
        } catch (const exception&) {
            return true;
        }
    }

    digest_algorithm digest_of(const string& name) {
        if (name == "SHA-1") {
            return digest_algorithm::sha1;
        }
        if (name == "SHA-256") {
            return digest_algorithm::sha256;
        }
        if (name == "SHA-384") {
            return digest_algorithm::sha384;
        }
        if (name == "SHA-512") {
            return digest_algorithm::sha512;
        }
        ADD_FAILURE() << "unsupported hash " << name.data();
        return digest_algorithm::sha256;
    }

    byte_vector digest_bytes(const digest_algorithm algorithm, const byte_vector& message) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return SHA1::hash(message.view());
            case digest_algorithm::sha256:
                return SHA256::hash(message.view());
            case digest_algorithm::sha384:
                return SHA384::hash(message.view());
            case digest_algorithm::sha512:
                return SHA512::hash(message.view());
            default:
                return {};
        }
    }

    ec_curve curve_of(const string& name) {
        if (name == "secp256r1") {
            return ec_curve::secp256r1;
        }
        if (name == "secp384r1") {
            return ec_curve::secp384r1;
        }
        if (name == "secp521r1") {
            return ec_curve::secp521r1;
        }
        ADD_FAILURE() << "unsupported curve " << name.data();
        return ec_curve::secp256r1;
    }

    size_t field_bytes_of(const string& name) { return name == "secp384r1" ? 48 : name == "secp521r1" ? 66 : 32; }

    signature_algorithm ecdsa_algorithm_of(const string& curve, const string& hash) {
        if (curve == "secp256r1" && hash == "SHA-256") {
            return signature_algorithm::ecdsa_secp256r1_sha256;
        }
        if (curve == "secp384r1" && hash == "SHA-384") {
            return signature_algorithm::ecdsa_secp384r1_sha384;
        }
        if (curve == "secp521r1" && hash == "SHA-512") {
            return signature_algorithm::ecdsa_secp521r1_sha512;
        }
        ADD_FAILURE() << "unsupported ECDSA combination " << curve.data() << "/" << hash.data();
        return signature_algorithm::ecdsa_secp256r1_sha256;
    }

    template <size_t N>
    array<byte_t, N> fixed_array(const byte_vector& value) {
        array<byte_t, N> result{};
        const size_t count = value.size() < N ? value.size() : N;
        copy(value.begin(), value.begin() + static_cast<ptrdiff_t>(count), result.begin());
        return result;
    }

    optional<ec_private_key> private_key_from_scalar(const ec_curve curve, const byte_vector& scalar) {
        der_writer writer;
        writer.begin_sequence();
        writer.write_integer(bigint(1));
        writer.write_octet_string(scalar.view());
        writer.end_sequence();
        return ec_private_key::parse(writer.finish().view(), curve);
    }

    void expect_bytes(const byte_vector& actual, const byte_vector& expected, const char* what) {
        EXPECT_EQ(actual.size(), expected.size()) << what;
        EXPECT_EQ(actual, expected) << what;
    }

    bool public_key_verify_safe(const public_key& key, const signature_algorithm algorithm, const byte_vector& message,
                                const byte_vector& signature) {
        return key.verify(algorithm, message.view(), signature.view());
    }
} // namespace


TEST(WycheproofAes, Gcm) {
    const fixture vectors("thirdparty/wycheproof/testvectors_v1/aes_gcm_test.json");
    const json_value& root = vectors.root();
    size_t checked = 0;
    for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
        const size_t key_bits = static_cast<size_t>(as_u64(member_or_throw(group, "keySize")));
        const size_t tag_bytes = static_cast<size_t>(as_u64(member_or_throw(group, "tagSize"))) / 8;
        const aes_key_size key_size = key_bits == 128   ? aes_key_size::bits_128
                                      : key_bits == 192 ? aes_key_size::bits_192
                                                        : aes_key_size::bits_256;
        for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
            const string case_name = case_id(test_case);
            SCOPED_TRACE(case_name.data());
            const string result = result_of(test_case);
            const byte_vector key = bytes_of(member_or_throw(test_case, "key"));
            const byte_vector iv = bytes_of(member_or_throw(test_case, "iv"));
            const byte_vector aad = bytes_of(member_or_throw(test_case, "aad"));
            const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
            const byte_vector ciphertext = bytes_of(member_or_throw(test_case, "ct"));
            const byte_vector tag = bytes_of(member_or_throw(test_case, "tag"));
            const aes_gcm cipher(key_size, key.view());
            ASSERT_TRUE(cipher.is_valid());
            if (result == "invalid") {
                EXPECT_TRUE(
                        throws([&] { (void) cipher.decrypt(ciphertext.view(), iv.view(), aad.view(), tag.view()); }));
            } else {
                byte_vector generated_tag(tag_bytes);
                const byte_vector generated =
                        cipher.encrypt(message.view(), iv.view(), aad.view(), generated_tag.data(), tag_bytes);
                expect_bytes(generated, ciphertext, "aes-gcm ciphertext");
                expect_bytes(generated_tag, tag, "aes-gcm tag");
                expect_bytes(cipher.decrypt(ciphertext.view(), iv.view(), aad.view(), tag.view()), message,
                             "aes-gcm plaintext");
            }
            ++checked;
        }
    }
    EXPECT_EQ(checked, 316U);
}

TEST(WycheproofAes, CbcPkcs5) {
    const fixture vectors("thirdparty/wycheproof/testvectors_v1/aes_cbc_pkcs5_test.json");
    const json_value& root = vectors.root();
    size_t checked = 0;
    for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
        if (as_u64(member_or_throw(group, "keySize")) != 256U) {
            continue;
        }
        for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
            const string case_name = case_id(test_case);
            SCOPED_TRACE(case_name.data());
            const string result = result_of(test_case);
            const byte_vector key = bytes_of(member_or_throw(test_case, "key"));
            const byte_vector iv = bytes_of(member_or_throw(test_case, "iv"));
            const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
            const byte_vector ciphertext = bytes_of(member_or_throw(test_case, "ct"));
            if (result == "invalid") {
                EXPECT_TRUE(
                        throws([&] { (void) AES256::decrypt_cbc_pkcs7(ciphertext.view(), key.view(), iv.view()); }));
            } else {
                expect_bytes(AES256::encrypt_cbc_pkcs7(message.view(), key.view(), iv.view()), ciphertext,
                             "aes-cbc-pkcs7 ciphertext");
                expect_bytes(AES256::decrypt_cbc_pkcs7(ciphertext.view(), key.view(), iv.view()), message,
                             "aes-cbc-pkcs7 plaintext");
            }
            ++checked;
        }
    }
    EXPECT_EQ(checked, 72U);
}

TEST(WycheproofChaCha, Poly1305) {
    const fixture vectors("thirdparty/wycheproof/testvectors_v1/chacha20_poly1305_test.json");
    const json_value& root = vectors.root();
    size_t checked = 0;
    for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
        for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
            const string case_name = case_id(test_case);
            SCOPED_TRACE(case_name.data());
            const string result = result_of(test_case);
            const byte_vector key = bytes_of(member_or_throw(test_case, "key"));
            const byte_vector iv = bytes_of(member_or_throw(test_case, "iv"));
            const byte_vector aad = bytes_of(member_or_throw(test_case, "aad"));
            const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
            const byte_vector ciphertext = bytes_of(member_or_throw(test_case, "ct"));
            const byte_vector tag = bytes_of(member_or_throw(test_case, "tag"));
            if (result == "invalid") {
                EXPECT_TRUE(throws([&] {
                    (void) chacha20_poly1305::decrypt(ciphertext.view(), key.view(), iv.view(), aad.view(), tag.view());
                }));
            } else {
                byte_t generated_tag[16];
                const byte_vector generated =
                        chacha20_poly1305::encrypt(message.view(), key.view(), iv.view(), aad.view(), generated_tag);
                expect_bytes(generated, ciphertext, "chacha20 ciphertext");
                expect_bytes(byte_vector(generated_tag, 16), tag, "chacha20 tag");
                expect_bytes(
                        chacha20_poly1305::decrypt(ciphertext.view(), key.view(), iv.view(), aad.view(), tag.view()),
                        message, "chacha20 plaintext");
            }
            ++checked;
        }
    }
    EXPECT_EQ(checked, 325U);
}

TEST(WycheproofHash, Hmac) {
    for (const pair<const char*, hmac_algorithm>& item:
         vector<pair<const char*, hmac_algorithm>>{{"hmac_sha1_test.json", hmac_algorithm::sha1},
                                                   {"hmac_sha256_test.json", hmac_algorithm::sha256},
                                                   {"hmac_sha384_test.json", hmac_algorithm::sha384},
                                                   {"hmac_sha512_test.json", hmac_algorithm::sha512}}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + item.first).data());
        const json_value& root = vectors.root();
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            const size_t tag_bytes = static_cast<size_t>(as_u64(member_or_throw(group, "tagSize"))) / 8;
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector key = bytes_of(member_or_throw(test_case, "key"));
                const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
                const byte_vector expected = bytes_of(member_or_throw(test_case, "tag"));
                const byte_vector actual = HMAC::hash(item.second, key.view(), message.view());
                ASSERT_GE(actual.size(), tag_bytes);
                const bool matches =
                        expected.size() == tag_bytes &&
                        equal(actual.begin(), actual.begin() + static_cast<ptrdiff_t>(tag_bytes), expected.begin());
                if (result == "valid") {
                    EXPECT_TRUE(matches);
                } else {
                    EXPECT_FALSE(matches);
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 100U);
    }
}

TEST(WycheproofHkdf, Rfc5869) {
    for (const pair<const char*, digest_algorithm>& item:
         vector<pair<const char*, digest_algorithm>>{{"hkdf_sha256_test.json", digest_algorithm::sha256},
                                                     {"hkdf_sha384_test.json", digest_algorithm::sha384},
                                                     {"hkdf_sha512_test.json", digest_algorithm::sha512}}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + item.first).data());
        const json_value& root = vectors.root();
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector ikm = bytes_of(member_or_throw(test_case, "ikm"));
                const byte_vector salt = bytes_of(member_or_throw(test_case, "salt"));
                const byte_vector info = bytes_of(member_or_throw(test_case, "info"));
                const size_t size = static_cast<size_t>(as_u64(member_or_throw(test_case, "size")));
                auto derive = [&]() -> byte_vector {
                    if (item.second == digest_algorithm::sha256) {
                        return HKDF::derive(ikm.view(), salt.view(), info.view(), size);
                    }
                    if (item.second == digest_algorithm::sha384) {
                        return HKDF_SHA384::derive(ikm.view(), salt.view(), info.view(), size);
                    }
                    return HKDF_SHA512::derive(ikm.view(), salt.view(), info.view(), size);
                };
                if (result == "invalid") {
                    EXPECT_TRUE(throws(derive));
                } else {
                    expect_bytes(derive(), bytes_of(member_or_throw(test_case, "okm")), "hkdf okm");
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 80U);
    }
}

TEST(WycheproofEcdsa, DerAndP1363) {
    for (const string& name:
         vector<string>{"ecdsa_secp256r1_sha256_test.json", "ecdsa_secp256r1_sha256_p1363_test.json",
                        "ecdsa_secp384r1_sha384_test.json", "ecdsa_secp384r1_sha384_p1363_test.json",
                        "ecdsa_secp521r1_sha512_test.json", "ecdsa_secp521r1_sha512_p1363_test.json"}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + name).data());
        const json_value& root = vectors.root();
        SCOPED_TRACE(name.data());
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            const string curve_name = group_text(member_or_throw(group, "publicKey"), "curve");
            const string hash_name = group_text(group, "sha");
            const byte_vector public_der = bytes_of(member_or_throw(group, "publicKeyDer"));
            const optional<public_key> public_value = public_key::parse(public_der.view());
            ASSERT_TRUE(public_value.has_value()) << name.data();
            const bool p1363 = name.find("_p1363_") != string::npos;
            const optional<ec_public_key> ec_public = public_value->as_ec();
            ASSERT_TRUE(ec_public.has_value()) << name.data();
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
                const byte_vector signature = bytes_of(member_or_throw(test_case, "sig"));
                bool actual = false;
                try {
                    if (p1363) {
                        const size_t half = field_bytes_of(curve_name);
                        if (signature.size() == half * 2) {
                            const digest_algorithm algorithm = digest_of(hash_name);
                            const byte_vector digest = digest_bytes(algorithm, message);
                            const ecdsa_signature parsed{
                                    bigint::from_bytes(const_byte_view(signature.data(), half)),
                                    bigint::from_bytes(const_byte_view(signature.data() + half, half))};
                            actual = ec_public->verify(digest.view(), parsed);
                        }
                    } else {
                        const signature_algorithm algorithm = ecdsa_algorithm_of(curve_name, hash_name);
                        actual = public_key_verify_safe(*public_value, algorithm, message, signature);
                    }
                } catch (const exception& error) {
                    ADD_FAILURE() << "unexpected exception: " << error.what();
                }
                if (result == "valid") {
                    EXPECT_TRUE(actual);
                } else {
                    EXPECT_FALSE(actual);
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 250U);
    }
}

TEST(WycheproofEcdh, AsnAndEcpoint) {
    for (const string& name: vector<string>{"ecdh_secp256r1_test.json", "ecdh_secp256r1_ecpoint_test.json",
                                            "ecdh_secp384r1_test.json", "ecdh_secp384r1_ecpoint_test.json",
                                            "ecdh_secp521r1_test.json", "ecdh_secp521r1_ecpoint_test.json"}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + name).data());
        const json_value& root = vectors.root();
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            const string curve_name = group_text(group, "curve");
            const string encoding = group_text(group, "encoding");
            const ec_curve curve = curve_of(curve_name);
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector public_bytes = bytes_of(member_or_throw(test_case, "public"));
                const byte_vector private_bytes = bytes_of(member_or_throw(test_case, "private"));
                const byte_vector shared = bytes_of(member_or_throw(test_case, "shared"));
                const optional<ec_private_key> private_key = private_key_from_scalar(curve, private_bytes);
                optional<ec_public_key> peer;
                bool parse_ok = private_key.has_value();
                if (parse_ok) {
                    if (encoding == "ecpoint") {
                        peer = ec_public_key::parse(curve, public_bytes.view());
                    } else {
                        const optional<public_key> parsed = public_key::parse(public_bytes.view());
                        if (parsed) {
                            peer = parsed->as_ec();
                        }
                    }
                    parse_ok = peer.has_value();
                }
                bool accepted = false;
                byte_vector actual_shared;
                if (parse_ok) {
                    try {
                        actual_shared = private_key->exchange(*peer);
                        accepted = true;
                    } catch (const exception&) {
                        accepted = false;
                    }
                }
                if (result == "valid") {
                    EXPECT_TRUE(accepted);
                    if (accepted) {
                        expect_bytes(actual_shared, shared, "ecdh valid shared");
                    }
                } else if (result == "invalid") {
                    EXPECT_FALSE(accepted);
                } else {
                    if (has_flag(test_case, "CompressedPublic")) {
                        EXPECT_TRUE(accepted);
                        if (accepted) {
                            expect_bytes(actual_shared, shared, "ecdh acceptable shared");
                        }
                    } else if (has_flag(test_case, "InvalidAsn") || has_flag(test_case, "UnnamedCurve") ||
                               has_flag(test_case, "UnusedParam") || has_flag(test_case, "ModifiedGenerator") ||
                               has_flag(test_case, "ModifiedCofactor") || has_flag(test_case, "NoCofactor") ||
                               has_flag(test_case, "ModifiedCurveParameter")) {
                        EXPECT_FALSE(accepted);
                    } else {
                        EXPECT_TRUE(accepted);
                        if (accepted) {
                            expect_bytes(actual_shared, shared, "ecdh acceptable shared");
                        }
                    }
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 300U);
    }
}

TEST(WycheproofX25519, Exchange) {
    const fixture vectors("thirdparty/wycheproof/testvectors_v1/x25519_test.json");
    const json_value& root = vectors.root();
    size_t checked = 0;
    for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
        for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
            const string case_name = case_id(test_case);
            SCOPED_TRACE(case_name.data());
            const string result = result_of(test_case);
            const byte_vector private_bytes = bytes_of(member_or_throw(test_case, "private"));
            const byte_vector public_bytes = bytes_of(member_or_throw(test_case, "public"));
            const byte_vector shared = bytes_of(member_or_throw(test_case, "shared"));
            const x25519_private_key private_key = fixed_array<32>(private_bytes);
            const x25519_public_key public_key = fixed_array<32>(public_bytes);
            byte_vector actual;
            bool accepted = false;
            try {
                const x25519_public_key value = x25519::exchange(private_key, public_key);
                actual.assign(value.begin(), value.end());
                accepted = true;
            } catch (const exception&) {
                accepted = false;
            }
            if (result == "valid") {
                EXPECT_TRUE(accepted);
                if (accepted) {
                    expect_bytes(actual, shared, "x25519 valid shared");
                }
            } else if (result == "invalid") {
                EXPECT_FALSE(accepted);
            } else {
                if (has_flag(test_case, "ZeroSharedSecret") || is_zero(shared)) {
                    EXPECT_FALSE(accepted);
                } else {
                    EXPECT_TRUE(accepted);
                    if (accepted) {
                        expect_bytes(actual, shared, "x25519 acceptable shared");
                    }
                }
            }
            ++checked;
        }
    }
    EXPECT_EQ(checked, 518U);
}

TEST(WycheproofEddsa, Verify) {
    for (const pair<const char*, bool>& item:
         vector<pair<const char*, bool>>{{"ed25519_test.json", false}, {"ed448_test.json", true}}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + item.first).data());
        const json_value& root = vectors.root();
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            const json_value& public_key_value = member_or_throw(group, "publicKey");
            const byte_vector public_bytes = bytes_of(member_or_throw(public_key_value, "pk"));
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
                const byte_vector signature = bytes_of(member_or_throw(test_case, "sig"));
                bool actual = false;
                if (!item.second) {
                    actual = ed25519::verify(fixed_array<32>(public_bytes), message.view(), signature.view());
                } else {
                    actual = ed448::verify(fixed_array<57>(public_bytes), message.view(), signature.view());
                }
                if (result == "valid") {
                    EXPECT_TRUE(actual);
                } else {
                    EXPECT_FALSE(actual);
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 80U);
    }
}

TEST(WycheproofRsa, Pkcs1AndPss) {
    for (const pair<const char*, bool>& item:
         vector<pair<const char*, bool>>{{"rsa_signature_2048_sha256_test.json", false},
                                         {"rsa_signature_2048_sha384_test.json", false},
                                         {"rsa_signature_2048_sha512_test.json", false},
                                         {"rsa_signature_3072_sha256_test.json", false},
                                         {"rsa_signature_4096_sha256_test.json", false},
                                         {"rsa_signature_8192_sha256_test.json", false},
                                         {"rsa_pss_2048_sha1_mgf1_20_test.json", true},
                                         {"rsa_pss_2048_sha256_mgf1_32_test.json", true},
                                         {"rsa_pss_2048_sha384_mgf1_48_test.json", true},
                                         {"rsa_pss_2048_sha256_mgf1sha1_20_test.json", true},
                                         {"rsa_pss_4096_sha512_mgf1_64_test.json", true}}) {
        const fixture vectors((string("thirdparty/wycheproof/testvectors_v1/") + item.first).data());
        const json_value& root = vectors.root();
        SCOPED_TRACE(item.first);
        size_t checked = 0;
        for (const json_value& group: member_or_throw(root, "testGroups").as_array()) {
            const string hash_name = group_text(group, "sha");
            const digest_algorithm algorithm = digest_of(hash_name);
            const byte_vector public_der = bytes_of(member_or_throw(group, "publicKeyDer"));
            const optional<rsa_public_key> key = rsa_public_key::parse(public_der.view());
            ASSERT_TRUE(key.has_value()) << item.first;
            const size_t salt_length = item.second ? static_cast<size_t>(as_u64(member_or_throw(group, "sLen"))) : 0;
            digest_algorithm mgf_algorithm = algorithm;
            if (item.second) {
                mgf_algorithm = digest_of(group_text(group, "mgfSha"));
            }
            for (const json_value& test_case: member_or_throw(group, "tests").as_array()) {
                const string case_name = case_id(test_case);
                SCOPED_TRACE(case_name.data());
                const string result = result_of(test_case);
                const byte_vector message = bytes_of(member_or_throw(test_case, "msg"));
                const byte_vector signature = bytes_of(member_or_throw(test_case, "sig"));
                const byte_vector digest = digest_bytes(algorithm, message);
                bool actual = false;
                try {
                    actual = item.second ? key->verify_pss(algorithm, mgf_algorithm, digest.view(), signature.view(),
                                                           salt_length)
                                         : key->verify_pkcs1(algorithm, digest.view(), signature.view());
                } catch (const exception& error) {
                    ADD_FAILURE() << "unexpected exception: " << error.what();
                }
                if (result == "valid") {
                    EXPECT_TRUE(actual);
                } else if (result == "invalid") {
                    EXPECT_FALSE(actual);
                } else {
                    // Wycheproof's only acceptable RSA PKCS#1 case is the missing NULL in
                    // DigestInfo; this library deliberately accepts that encoding.
                    EXPECT_TRUE(actual);
                }
                ++checked;
            }
        }
        EXPECT_GT(checked, 50U);
    }
}
