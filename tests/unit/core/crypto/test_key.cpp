#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector length_bytes(size_t length) {
        byte_vector out;
        if (length < 0x80) {
            out.push_back(byte_t(length));
            return out;
        }
        byte_t reversed[4];
        size_t count = 0;
        while (length != 0) {
            reversed[count++] = byte_t(length & 0xFF);
            length >>= 8;
        }
        out.push_back(byte_t(0x80 | count));
        for (size_t i = count; i > 0; --i) {
            out.push_back(reversed[i - 1]);
        }
        return out;
    }

    byte_vector tlv(byte_t tag, const byte_vector& content) {
        byte_vector out;
        out.push_back(tag);
        const byte_vector length = length_bytes(content.size());
        for (byte_t b: length) {
            out.push_back(b);
        }
        for (byte_t b: content) {
            out.push_back(b);
        }
        return out;
    }

    byte_vector concat(const vector<byte_vector>& parts) {
        byte_vector out;
        for (const auto& part: parts) {
            for (byte_t b: part) {
                out.push_back(b);
            }
        }
        return out;
    }

    byte_vector oid_p256() { return from_hex("2a8648ce3d030107").value(); }

    byte_vector oid_ec_public_key() { return from_hex("2a8648ce3d0201").value(); }

    byte_vector oid_ed25519() { return from_hex("2b6570").value(); }

    ed25519_public_key valid_ed25519_public_key() {
        ed25519_public_key key{};
        const byte_vector bytes = from_hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a").value();
        for (size_t i = 0; i < key.size(); ++i) {
            key[i] = bytes[i];
        }
        return key;
    }

    ed25519_public_key ed25519_public_key_from_hex(const char* hex) {
        ed25519_public_key key{};
        const byte_vector bytes = from_hex(hex).value();
        for (size_t i = 0; i < key.size(); ++i) {
            key[i] = bytes[i];
        }
        return key;
    }

    byte_vector rsa_oid_value() { return from_hex("2a864886f70d010101").value(); }

    byte_vector seq_of(const vector<byte_vector>& parts) { return tlv(0x30, concat(parts)); }

    byte_vector null_der() { return tlv(0x05, {}); }

    byte_vector integer_der(const byte_vector& content) { return tlv(0x02, content); }

    byte_vector ec_generator_bits() {
        const byte_vector point =
                from_hex("046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe"
                         "1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
                        .value();
        byte_vector content{0x00};
        for (byte_t b: point) {
            content.push_back(b);
        }
        return tlv(0x03, content);
    }

    byte_vector sec1_scalar_one() {
        byte_vector scalar(32, 0);
        scalar[31] = 1;
        return seq_of({integer_der({1}), tlv(0x04, scalar), tlv(0xA0, tlv(0x06, oid_p256()))});
    }

    struct spki_parts {
        byte_vector algorithm;
        byte_vector bits;
    };

    optional<spki_parts> split_spki(const byte_vector& der) {
        der_reader reader(const_byte_view(der.data(), der.size()));
        asn1_element top;
        if (!reader.next(top) || !reader.enter(top)) {
            return none;
        }
        asn1_element algorithm;
        asn1_element bits;
        if (!reader.next(algorithm) || !reader.next(bits)) {
            return none;
        }
        spki_parts result;
        result.algorithm.assign(algorithm.raw.begin(), algorithm.raw.end());
        result.bits.assign(bits.raw.begin(), bits.raw.end());
        return result;
    }
} // namespace


TEST(KeyTest, RsaPemKeyMatchesCertificate) {
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    if (key_pem.empty() || cert_pem.empty()) {
        GTEST_SKIP() << "test-server key/cert not found";
    }
    const string_view key_text(reinterpret_cast<const char*>(key_pem.data()), key_pem.size());
    const string_view cert_text(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size());
    const optional<private_key> key = private_key::parse_pem(key_text);
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->type(), public_key::algorithm::rsa);
    const optional<x509_cert> certificate = x509_cert::parse_pem(cert_text);
    ASSERT_TRUE(certificate.has_value());
    const public_key certificate_key = certificate->subject_public_key();
    EXPECT_TRUE(certificate_key.is_valid());
    const byte_t message[] = {'N', 'e', 'F', 'o', 'r', 'c', 'e'};
    const byte_vector signature = key->sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view(message, 7));
    EXPECT_TRUE(certificate_key.verify(signature_algorithm::rsa_pkcs1_sha256, const_byte_view(message, 7),
                                       signature.view()));
    EXPECT_FALSE(certificate_key.verify(signature_algorithm::rsa_pkcs1_sha256, const_byte_view(message, 6),
                                        signature.view()));
}

TEST(KeyTest, RejectsSignatureAlgorithmFamilyMismatch) {
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    if (key_pem.empty() || cert_pem.empty()) {
        GTEST_SKIP() << "test-server key/cert not found";
    }
    const optional<private_key> key =
            private_key::parse_pem(string_view(reinterpret_cast<const char*>(key_pem.data()), key_pem.size()));
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size()));
    ASSERT_TRUE(key.has_value());
    ASSERT_TRUE(certificate.has_value());
    const public_key certificate_key = certificate->subject_public_key();
    ASSERT_TRUE(certificate_key.is_valid());
    const byte_t message[] = {'N', 'e', 'F', 'o', 'r', 'c', 'e'};
    const const_byte_view data(message, 7);
    const byte_vector signature = key->sign(signature_algorithm::rsa_pkcs1_sha256, data);
    EXPECT_TRUE(certificate_key.verify(signature_algorithm::rsa_pkcs1_sha256, data, signature.view()));
    EXPECT_FALSE(certificate_key.verify(signature_algorithm::ecdsa_secp256r1_sha256, data, signature.view()));
    EXPECT_FALSE(certificate_key.verify(signature_algorithm::ed25519, data, signature.view()));
    EXPECT_FALSE(certificate_key.verify(signature_algorithm::rsa_pss_rsae_sha256, data, signature.view()));
}

TEST(KeyTest, Ed25519Pkcs8RoundTrip) {
    const ed25519_private_key seed = [] {
        ed25519_private_key value{};
        for (size_t i = 0; i < 32; ++i) {
            value[i] = byte_t(i + 1);
        }
        return value;
    }();
    byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector inner =
            concat({tlv(0x02, byte_vector{0x00}), tlv(0x30, tlv(0x06, oid_ed25519())), tlv(0x04, seed_bytes)});
    const byte_vector der = tlv(0x30, inner);
    const optional<private_key> key = private_key::parse(const_byte_view(der.data(), der.size()));
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->type(), public_key::algorithm::ed25519);
    const public_key public_key_value = key->corresponding_public_key();
    ASSERT_TRUE(public_key_value.is_valid());
    const ed25519_public_key expected = ed25519::public_from_private(seed);
    const ed25519_public_key actual = *public_key_value.as_ed25519();
    EXPECT_EQ(to_hex(byte_vector(actual.data(), 32)), to_hex(byte_vector(expected.data(), 32)));
    const byte_t message[] = {1, 2, 3};
    const byte_vector signature = key->sign(signature_algorithm::ed25519, const_byte_view(message, 3));
    EXPECT_TRUE(public_key_value.verify(signature_algorithm::ed25519, const_byte_view(message, 3), signature.view()));
}

TEST(KeyTest, EcSec1KeyAndSpkiRoundTrip) {
    byte_vector scalar(32, 0);
    scalar[31] = 1;
    const byte_vector sec1 =
            tlv(0x30, concat({tlv(0x02, byte_vector{0x01}), tlv(0x04, scalar), tlv(0xA0, tlv(0x06, oid_p256()))}));
    const optional<ec_private_key> ec = ec_private_key::parse(const_byte_view(sec1.data(), sec1.size()));
    ASSERT_TRUE(ec.has_value());
    const ec_public_key generator = ec->public_key();
    EXPECT_EQ(to_hex(generator.encode()), "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe"
                                          "1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
    const optional<private_key> key = private_key::parse(const_byte_view(sec1.data(), sec1.size()));
    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->type(), public_key::algorithm::ec);
    const optional<public_key> spki = [] {
        byte_vector point = from_hex("046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe1a7f9"
                                     "b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
                                    .value();
        byte_vector bit_string;
        bit_string.push_back(0x00);
        for (byte_t b: point) {
            bit_string.push_back(b);
        }
        const byte_vector algorithm = tlv(0x30, concat({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())}));
        const byte_vector der = tlv(0x30, concat({algorithm, tlv(0x03, bit_string)}));
        return public_key::parse(const_byte_view(der.data(), der.size()));
    }();
    ASSERT_TRUE(spki.has_value());
    EXPECT_EQ(spki->type(), public_key::algorithm::ec);
    const byte_t message[] = {9, 8, 7};
    const byte_vector signature = key->sign(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view(message, 3));
    EXPECT_TRUE(
            spki->verify(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view(message, 3), signature.view()));
}

TEST(KeyTest, RejectsTrailingDataInSpkiAndPrivateKeys) {
    byte_vector scalar(32, 0);
    scalar[31] = 1;
    const byte_vector sec1 =
            tlv(0x30, concat({tlv(0x02, byte_vector{0x01}), tlv(0x04, scalar), tlv(0xA0, tlv(0x06, oid_p256()))}));
    const byte_vector sec1_with_public =
            tlv(0x30, concat({tlv(0x02, byte_vector{0x01}), tlv(0x04, scalar), tlv(0xA0, tlv(0x06, oid_p256())),
                              tlv(0xA1, tlv(0x03, {0x00, 0x01, 0x02}))}));
    EXPECT_TRUE(ec_private_key::parse(sec1_with_public.view()).has_value());
    EXPECT_FALSE(private_key::parse(concat({sec1, tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(tlv(0x30, concat({tlv(0x02, byte_vector{0x01}), tlv(0x04, scalar),
                                                      tlv(0xA0, tlv(0x06, oid_p256())), tlv(0x05, {})}))
                                            .view())
                         .has_value());

    const byte_vector point = from_hex("046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe"
                                       "1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
                                      .value();
    byte_vector bit_string{0x00};
    for (byte_t b: point) {
        bit_string.push_back(b);
    }
    const byte_vector ec_algorithm = tlv(0x30, concat({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())}));
    const byte_vector spki = tlv(0x30, concat({ec_algorithm, tlv(0x03, bit_string)}));
    ASSERT_TRUE(public_key::parse(spki.view()).has_value());
    EXPECT_FALSE(public_key::parse(concat({spki, tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({ec_algorithm, tlv(0x03, bit_string), tlv(0x05, {})})).view())
                         .has_value());
    byte_vector trailing_bit_string = bit_string;
    trailing_bit_string.push_back(0x00);
    EXPECT_FALSE(
            public_key::parse(tlv(0x30, concat({ec_algorithm, tlv(0x03, trailing_bit_string)})).view()).has_value());

    const ed25519_private_key seed = [] {
        ed25519_private_key value{};
        for (size_t i = 0; i < 32; ++i) {
            value[i] = byte_t(i + 1);
        }
        return value;
    }();
    const byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector ed_algorithm = tlv(0x30, tlv(0x06, oid_ed25519()));
    const byte_vector pkcs8 = tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ed_algorithm, tlv(0x04, seed_bytes)}));
    ASSERT_TRUE(private_key::parse(pkcs8.view()).has_value());
    EXPECT_FALSE(private_key::parse(concat({pkcs8, tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ed_algorithm, tlv(0x04, seed_bytes),
                                                      tlv(0x05, {})}))
                                            .view())
                         .has_value());
    byte_vector trailing_seed = seed_bytes;
    trailing_seed.push_back(0x00);
    EXPECT_FALSE(
            private_key::parse(
                    tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ed_algorithm, tlv(0x04, trailing_seed)})).view())
                    .has_value());

    const byte_vector ec_algorithm_full = tlv(0x30, concat({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())}));
    const byte_vector ec_pkcs8 = tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ec_algorithm_full, tlv(0x04, sec1)}));
    ASSERT_TRUE(private_key::parse(ec_pkcs8.view()).has_value());
    EXPECT_FALSE(private_key::parse(concat({ec_pkcs8, tlv(0x05, {})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ec_algorithm_full, tlv(0x04, sec1),
                                                      tlv(0x05, {})}))
                                            .view())
                         .has_value());
    EXPECT_FALSE(private_key::parse(tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), ec_algorithm_full,
                                                      tlv(0x04, concat({sec1, tlv(0x05, {})}))}))
                                            .view())
                         .has_value());
}

TEST(KeyTest, RejectsGarbageAndMismatchedAlgorithm) {
    EXPECT_FALSE(private_key::parse(const_byte_view()).has_value());
    EXPECT_FALSE(private_key::parse_pem(string_view("not a pem")).has_value());
    const ed25519_private_key seed = ed25519::generate_private();
    byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector der = tlv(
            0x30, concat({tlv(0x02, byte_vector{0x00}), tlv(0x30, tlv(0x06, oid_ed25519())), tlv(0x04, seed_bytes)}));
    const optional<private_key> key = private_key::parse(const_byte_view(der.data(), der.size()));
    ASSERT_TRUE(key.has_value());
    EXPECT_THROW(ignore = key->sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view()), value_exception);
}

TEST(KeyTest, Ed25519Pkcs8RejectsAlgorithmParameters) {
    ed25519_private_key seed{};
    for (size_t i = 0; i < 32; ++i) {
        seed[i] = byte_t(i + 1);
    }
    const byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector algorithm = tlv(0x30, concat({tlv(0x06, oid_ed25519()), tlv(0x05, {})}));
    const byte_vector der =
            tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), algorithm, tlv(0x04, tlv(0x04, seed_bytes))}));
    EXPECT_FALSE(private_key::parse(const_byte_view(der.data(), der.size())).has_value());
}

TEST(KeyTest, Ed25519SpkiRejectsAlgorithmParameters) {
    ed25519_private_key seed{};
    for (size_t i = 0; i < 32; ++i) {
        seed[i] = byte_t(i + 1);
    }
    const byte_vector algorithm = tlv(0x30, concat({tlv(0x06, oid_ed25519()), tlv(0x05, {})}));
    byte_vector bit_string{0x00};
    for (byte_t b: seed) {
        bit_string.push_back(b);
    }
    const byte_vector der = tlv(0x30, concat({algorithm, tlv(0x03, bit_string)}));
    EXPECT_FALSE(public_key::parse(const_byte_view(der.data(), der.size())).has_value());
}

TEST(KeyTest, RejectsAllZeroEd25519PrivateKey) {
    ed25519_private_key seed{};
    const byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector der = tlv(0x30, concat({tlv(0x02, byte_vector{0x00}), tlv(0x30, tlv(0x06, oid_ed25519())),
                                              tlv(0x04, tlv(0x04, seed_bytes))}));
    const optional<private_key> key = private_key::parse(const_byte_view(der.data(), der.size()));
    ASSERT_TRUE(key.has_value());
    EXPECT_FALSE(key->is_valid());
    EXPECT_FALSE(key->corresponding_public_key().is_valid());
    EXPECT_THROW(ignore = key->sign(signature_algorithm::ed25519, const_byte_view()), value_exception);
}

TEST(KeyTest, RejectsInvalidEd25519PublicKeysAndSpki) {
    const ed25519_public_key identity =
            ed25519_public_key_from_hex("0100000000000000000000000000000000000000000000000000000000000000");
    const ed25519_public_key order_two =
            ed25519_public_key_from_hex("ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f");
    const ed25519_public_key mixed_order =
            ed25519_public_key_from_hex("9599999999999999999999999999999999999999999999999999999999999999");
    const ed25519_public_key valid = valid_ed25519_public_key();
    const byte_vector ed_algorithm = seq_of({tlv(0x06, oid_ed25519())});
    const auto spki = [&ed_algorithm](const ed25519_public_key& key) {
        byte_vector payload{0x00};
        for (size_t i = 0; i < key.size(); ++i) {
            payload.push_back(key[i]);
        }
        return seq_of({ed_algorithm, tlv(0x03, payload)});
    };

    for (const ed25519_public_key* key: {&identity, &order_two, &mixed_order}) {
        EXPECT_FALSE(public_key::from_ed25519(*key).has_value());
        EXPECT_FALSE(public_key::parse(spki(*key).view()).has_value());
    }
    EXPECT_TRUE(public_key::from_ed25519(valid).has_value());
    EXPECT_TRUE(public_key::parse(spki(valid).view()).has_value());
}

TEST(KeyTest, VerifyRejectsUnknownAlgorithmEnumeration) {
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    if (key_pem.empty() || cert_pem.empty()) {
        GTEST_SKIP();
    }
    const optional<private_key> key =
            private_key::parse_pem(string_view(reinterpret_cast<const char*>(key_pem.data()), key_pem.size()));
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size()));
    ASSERT_TRUE(key.has_value());
    ASSERT_TRUE(certificate.has_value());
    const public_key public_value = certificate->subject_public_key();
    ASSERT_TRUE(public_value.is_valid());
    const byte_vector signature = key->sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view());
    EXPECT_FALSE(public_value.verify(static_cast<signature_algorithm>(0xFF), const_byte_view(), signature.view()));
}

TEST(KeyTest, DefaultConstructedKeysAreInvalid) {
    const public_key public_value;
    EXPECT_FALSE(public_value.is_valid());
    EXPECT_EQ(public_value.type(), public_key::algorithm::rsa);
    EXPECT_FALSE(public_value.as_rsa().has_value());
    EXPECT_FALSE(public_value.as_ec().has_value());
    EXPECT_FALSE(public_value.as_ed25519().has_value());
    EXPECT_FALSE(public_value.verify(signature_algorithm::rsa_pkcs1_sha256, const_byte_view(), const_byte_view()));
    EXPECT_FALSE(public_value.verify(signature_algorithm::ed25519, const_byte_view(), const_byte_view()));

    private_key private_value;
    EXPECT_FALSE(private_value.is_valid());
    EXPECT_EQ(private_value.type(), public_key::algorithm::rsa);
    EXPECT_FALSE(private_value.corresponding_public_key().is_valid());
    EXPECT_THROW(ignore = private_value.sign(signature_algorithm::rsa_pkcs1_sha256, const_byte_view()),
                 value_exception);
    EXPECT_THROW(ignore = private_value.sign(static_cast<signature_algorithm>(0xFF), const_byte_view()),
                 value_exception);

    private_key moved(move(private_value));
    EXPECT_FALSE(moved.is_valid());
    private_key assigned;
    assigned = move(moved);
    EXPECT_FALSE(assigned.is_valid());

    const rsa_public_key invalid_rsa;
    const ec_public_key invalid_ec;
    EXPECT_FALSE(public_key::from_rsa(invalid_rsa).has_value());
    EXPECT_FALSE(public_key::from_ec(invalid_ec).has_value());
    ed25519_public_key ed_key{};
    EXPECT_FALSE(public_key::from_ed25519(ed_key).has_value());
    ed_key = valid_ed25519_public_key();
    const optional<public_key> ed_public = public_key::from_ed25519(ed_key);
    ASSERT_TRUE(ed_public.has_value());
    EXPECT_TRUE(ed_public->is_valid());
    EXPECT_EQ(ed_public->type(), public_key::algorithm::ed25519);
    EXPECT_FALSE(ed_public->as_rsa().has_value());
    EXPECT_FALSE(ed_public->as_ec().has_value());
    EXPECT_TRUE(ed_public->as_ed25519().has_value());
}

TEST(KeyTest, RejectsMalformedSpkiStructures) {
    const byte_vector rsa_oid = from_hex("2a864886f70d010101").value();
    const byte_vector rsa_algorithm = tlv(0x30, concat({tlv(0x06, rsa_oid), tlv(0x05, {})}));
    const byte_vector bad_rsa_algorithm = tlv(0x30, concat({tlv(0x06, rsa_oid), tlv(0x04, {})}));
    const byte_vector ec_oid = from_hex("2a8648ce3d0201").value();
    const byte_vector bad_curve_oid = from_hex("2a8648ce3d030199").value();
    const byte_vector bad_ec_algorithm = tlv(0x30, concat({tlv(0x06, ec_oid), tlv(0x06, bad_curve_oid)}));
    const byte_vector missing_curve = tlv(0x30, tlv(0x06, ec_oid));
    const byte_vector unknown_algorithm = tlv(0x30, tlv(0x06, from_hex("2b6571").value()));
    const byte_vector empty_bit_string = tlv(0x03, {});
    const byte_vector nonzero_unused = tlv(0x03, {0x01, 0x00, 0x01});
    const byte_vector wrong_bit_string = tlv(0x03, {0x00, 0x30, 0x00});

    EXPECT_FALSE(public_key::parse(const_byte_view()).has_value());
    const byte_vector garbage = {0x01, 0x02, 0x03};
    EXPECT_FALSE(public_key::parse(garbage.view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, tlv(0x04, {0x01})).view()).has_value());
    EXPECT_FALSE(
            public_key::parse(tlv(0x30, concat({tlv(0x30, tlv(0x04, {0x01})), empty_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({tlv(0x30, {}), wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({bad_rsa_algorithm, wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({rsa_algorithm, empty_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({rsa_algorithm, nonzero_unused})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({rsa_algorithm, wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({missing_curve, wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({bad_ec_algorithm, wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, concat({unknown_algorithm, wrong_bit_string})).view()).has_value());
    EXPECT_FALSE(public_key::parse(
                         tlv(0x30, concat({tlv(0x30, tlv(0x06, from_hex("2b6570").value())), wrong_bit_string})).view())
                         .has_value());
    const byte_vector short_ed_key =
            tlv(0x30, concat({tlv(0x30, tlv(0x06, from_hex("2b6570").value())), tlv(0x03, {0x00, 0x01})}));
    EXPECT_FALSE(public_key::parse(short_ed_key.view()).has_value());
}

TEST(KeyTest, RejectsWrongPemLabelsAndUnsupportedAlgorithms) {
    const byte_vector key_pem = read_file("tests/resource/test-server.key");
    const byte_vector cert_pem = read_file("tests/resource/test-server.crt");
    if (key_pem.empty() || cert_pem.empty()) {
        GTEST_SKIP();
    }
    const optional<private_key> key =
            private_key::parse_pem(string_view(reinterpret_cast<const char*>(key_pem.data()), key_pem.size()));
    ASSERT_TRUE(key.has_value());
    const optional<x509_cert> certificate =
            x509_cert::parse_pem(string_view(reinterpret_cast<const char*>(cert_pem.data()), cert_pem.size()));
    ASSERT_TRUE(certificate.has_value());
    const byte_vector garbage = {0x01, 0x02, 0x03};
    EXPECT_FALSE(private_key::parse_pem(pem_encode("PRIVATE KEY", garbage.view()).view()).has_value());
    EXPECT_FALSE(private_key::parse_pem(pem_encode("EC PRIVATE KEY", garbage.view()).view()).has_value());
    const byte_t message[] = {1};
    EXPECT_THROW(ignore = key->sign(static_cast<signature_algorithm>(0xFE), const_byte_view(message, 1)),
                 value_exception);
    const public_key public_value = certificate->subject_public_key();
    ASSERT_TRUE(public_value.is_valid());
    EXPECT_FALSE(public_value.verify(static_cast<signature_algorithm>(0xFE), const_byte_view(message, 1),
                                     const_byte_view(message, 1)));
}

TEST(KeyTest, CoversSpkiParserErrorBranches) {
    const byte_vector rsa_alg = seq_of({tlv(0x06, rsa_oid_value()), null_der()});
    const byte_vector rsa_alg_no_param = seq_of({tlv(0x06, rsa_oid_value())});
    const byte_vector rsa_alg_extra = seq_of({tlv(0x06, rsa_oid_value()), null_der(), null_der()});
    const byte_vector rsa_alg_bad_param = seq_of({tlv(0x06, rsa_oid_value()), tlv(0x04, {0x01})});
    const byte_vector rsa_spki = read_file("tests/resource/crypto/rsa_spki.der");
    ASSERT_FALSE(rsa_spki.empty());
    const optional<spki_parts> parts = split_spki(rsa_spki);
    ASSERT_TRUE(parts.has_value());
    EXPECT_TRUE(public_key::parse(rsa_spki.view()).has_value());
    EXPECT_TRUE(public_key::parse(seq_of({rsa_alg_no_param, parts->bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg_extra, parts->bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg_bad_param, parts->bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg, tlv(0x04, {0x01})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg, tlv(0x03, {})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg, tlv(0x03, {0x01, 0x00, 0x01})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg, tlv(0x03, {0x00, 0x30, 0x00})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({rsa_alg, parts->bits, null_der()}).view()).has_value());
    EXPECT_FALSE(public_key::parse(concat({rsa_spki, null_der()}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({}).view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, seq_of({})).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({tlv(0x30, {})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({tlv(0x30, tlv(0x04, {0x01}))}).view()).has_value());

    const byte_vector ec_alg = seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())});
    const byte_vector ec_bits = ec_generator_bits();
    const byte_vector ec_missing_curve = seq_of({tlv(0x06, oid_ec_public_key())});
    const byte_vector ec_curve_octet = seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x04, {0x00})});
    const byte_vector ec_bad_curve =
            seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, from_hex("2a8648ce3d030199").value())});
    const byte_vector ec_alg_extra = seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256()), null_der()});
    EXPECT_FALSE(public_key::parse(seq_of({ec_missing_curve, ec_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_curve_octet, ec_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_bad_curve, ec_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg_extra, ec_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg, tlv(0x04, {0x00})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg, tlv(0x03, {})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg, tlv(0x03, {0x01, 0x00, 0x01})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg, tlv(0x03, {0x00, 0x30, 0x00})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ec_alg, ec_bits, null_der()}).view()).has_value());
    EXPECT_TRUE(public_key::parse(seq_of({ec_alg, ec_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(concat({seq_of({ec_alg, ec_bits}), null_der()}).view()).has_value());

    const byte_vector ed_alg = seq_of({tlv(0x06, oid_ed25519())});
    const ed25519_public_key valid_ed_key = valid_ed25519_public_key();
    byte_vector ed_payload{0x00};
    for (size_t i = 0; i < valid_ed_key.size(); ++i) {
        ed_payload.push_back(valid_ed_key[i]);
    }
    const byte_vector ed_bits = tlv(0x03, ed_payload);
    EXPECT_TRUE(public_key::parse(seq_of({ed_alg, ed_bits}).view()).has_value());
    EXPECT_FALSE(
            public_key::parse(seq_of({seq_of({tlv(0x06, oid_ed25519()), null_der()}), ed_bits}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ed_alg}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ed_alg, tlv(0x04, {0x00})}).view()).has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ed_alg, tlv(0x03, {0x00, 0x01})}).view()).has_value());
    EXPECT_FALSE(
            public_key::parse(seq_of({ed_alg, tlv(0x03, concat({byte_vector{0x01}, byte_vector(32, 0x01)}))}).view())
                    .has_value());
    EXPECT_FALSE(public_key::parse(seq_of({ed_alg, ed_bits, null_der()}).view()).has_value());
    EXPECT_FALSE(public_key::parse(concat({seq_of({ed_alg, ed_bits}), null_der()}).view()).has_value());
}

TEST(KeyTest, CoversPkcs8AndLegacyParserErrorBranches) {
    const byte_vector version0 = integer_der({0x00});
    const byte_vector rsa_pkcs1 = read_file("tests/resource/crypto/rsa_pkcs1_private.der");
    ASSERT_FALSE(rsa_pkcs1.empty());
    const byte_vector rsa_alg = seq_of({tlv(0x06, rsa_oid_value()), null_der()});
    const byte_vector rsa_alg_octet = seq_of({tlv(0x06, rsa_oid_value()), tlv(0x04, {0})});
    const byte_vector rsa_alg_extra = seq_of({tlv(0x06, rsa_oid_value()), null_der(), null_der()});
    const byte_vector rsa_inner = tlv(0x04, rsa_pkcs1);

    EXPECT_FALSE(private_key::parse(tlv(0x04, {}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({tlv(0x04, {0})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, tlv(0x04, {0})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, seq_of({})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, seq_of({tlv(0x04, {0})})}).view()).has_value());
    EXPECT_TRUE(private_key::parse(seq_of({version0, rsa_alg, rsa_inner}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg_octet, rsa_inner}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg_extra, rsa_inner}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg, integer_der({1})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg, tlv(0x04, {0x30, 0x00})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg, rsa_inner, null_der()}).view()).has_value());

    const byte_vector sec1 = sec1_scalar_one();
    const byte_vector ec_alg = seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())});
    EXPECT_TRUE(private_key::parse(seq_of({version0, ec_alg, tlv(0x04, sec1)}).view()).has_value());
    EXPECT_FALSE(
            private_key::parse(seq_of({version0, seq_of({tlv(0x06, oid_ec_public_key())}), tlv(0x04, sec1)}).view())
                    .has_value());
    EXPECT_FALSE(private_key::parse(
                         seq_of({version0, seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x04, {0})}), tlv(0x04, sec1)})
                                 .view())
                         .has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0,
                                            seq_of({tlv(0x06, oid_ec_public_key()),
                                                    tlv(0x06, from_hex("2a8648ce3d030199").value())}),
                                            tlv(0x04, sec1)})
                                            .view())
                         .has_value());
    EXPECT_FALSE(private_key::parse(
                         seq_of({version0, seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256()), null_der()}),
                                 tlv(0x04, sec1)})
                                 .view())
                         .has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, ec_alg, integer_der({1})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, ec_alg, tlv(0x04, {0x30, 0x00})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, ec_alg, tlv(0x04, sec1), null_der()}).view()).has_value());
    EXPECT_FALSE(
            private_key::parse(seq_of({version0, ec_alg, tlv(0x04, concat({sec1, null_der()}))}).view()).has_value());

    const byte_vector ed_alg = seq_of({tlv(0x06, oid_ed25519())});
    const byte_vector seed(32, 0x01);
    EXPECT_TRUE(private_key::parse(seq_of({version0, ed_alg, tlv(0x04, seed)}).view()).has_value());
    EXPECT_TRUE(
            private_key::parse(seq_of({version0, ed_alg, tlv(0x04, concat({byte_vector{0x04, 0x20}, seed}))}).view())
                    .has_value());
    EXPECT_FALSE(
            private_key::parse(seq_of({version0, ed_alg, tlv(0x04, concat({byte_vector{0x04, 0x21}, seed}))}).view())
                    .has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, ed_alg, integer_der({1})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, ed_alg, tlv(0x04, seed), null_der()}).view()).has_value());
    EXPECT_FALSE(private_key::parse(
                         seq_of({version0, seq_of({tlv(0x06, from_hex("2b6571").value())}), tlv(0x04, seed)}).view())
                         .has_value());

    EXPECT_TRUE(private_key::parse(rsa_pkcs1.view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, integer_der({1})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, tlv(0x04, {0x00})}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, tlv(0x01, {0x00})}).view()).has_value());
}

TEST(KeyTest, CoversMalformedEcdsaSignatureBranches) {
    const byte_vector sec1 = sec1_scalar_one();
    const optional<private_key> ec_key = private_key::parse(sec1.view());
    ASSERT_TRUE(ec_key.has_value());
    const public_key ec_public = ec_key->corresponding_public_key();
    ASSERT_TRUE(ec_public.is_valid());
    const byte_t message_bytes[] = {1, 2, 3};
    const const_byte_view message(message_bytes, 3);
    auto rejects = [&](const byte_vector& signature) {
        EXPECT_FALSE(ec_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, message, signature.view()));
    };
    rejects(tlv(0x04, {}));
    rejects(seq_of({}));
    rejects(seq_of({tlv(0x02, {0x01})}));
    rejects(seq_of({tlv(0x02, {0x01}), tlv(0x02, {0x01}), tlv(0x02, {0x01})}));
    rejects(seq_of({tlv(0x02, {}), tlv(0x02, {0x01})}));
    rejects(seq_of({tlv(0x04, {0x01}), tlv(0x02, {0x01})}));
    rejects(seq_of({tlv(0x02, {0x80}), tlv(0x02, {0x01})}));
    rejects(seq_of({tlv(0x02, {0x01}), tlv(0x02, {0x80})}));
    rejects(concat({seq_of({tlv(0x02, {0x01}), tlv(0x02, {0x01})}), null_der()}));
}

TEST(KeyTest, RejectsNonMinimalAndOversizedEcdsaSignatureIntegers) {
    const byte_vector sec1 = sec1_scalar_one();
    const optional<private_key> ec_key = private_key::parse(sec1.view());
    ASSERT_TRUE(ec_key.has_value());
    const public_key ec_public = ec_key->corresponding_public_key();
    ASSERT_TRUE(ec_public.is_valid());
    const byte_t message_bytes[] = {9, 8, 7};
    const const_byte_view message(message_bytes, sizeof(message_bytes));
    const byte_vector valid_signature = ec_key->sign(signature_algorithm::ecdsa_secp256r1_sha256, message);
    EXPECT_TRUE(ec_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, message, valid_signature.view()));

    der_reader reader(valid_signature.view());
    asn1_element top;
    asn1_element r;
    asn1_element s;
    ASSERT_TRUE(reader.next(top));
    ASSERT_TRUE(reader.enter(top));
    ASSERT_TRUE(reader.next(r));
    ASSERT_TRUE(reader.next(s));
    const byte_vector r_content(r.value.data(), r.value.size());
    const byte_vector s_content(s.value.data(), s.value.size());
    auto verify_components = [&](const byte_vector& r_bytes, const byte_vector& s_bytes) {
        const byte_vector signature = seq_of({tlv(0x02, r_bytes), tlv(0x02, s_bytes)});
        return ec_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, message, signature.view());
    };

    byte_vector non_minimal_r{0x00};
    for (byte_t byte: r_content) {
        non_minimal_r.push_back(byte);
    }
    EXPECT_FALSE(verify_components(non_minimal_r, s_content));
    byte_vector non_minimal_s{0x00};
    for (byte_t byte: s_content) {
        non_minimal_s.push_back(byte);
    }
    EXPECT_FALSE(verify_components(r_content, non_minimal_s));
    const byte_vector oversized_r(2049, 0x01);
    EXPECT_FALSE(verify_components(oversized_r, s_content));
}

TEST(KeyTest, CoversKeyObjectMethodBranches) {
    const byte_vector rsa_der = read_file("tests/resource/crypto/rsa_pkcs1_private.der");
    ASSERT_FALSE(rsa_der.empty());
    const optional<private_key> rsa_key = private_key::parse(rsa_der.view());
    ASSERT_TRUE(rsa_key.has_value());
    EXPECT_TRUE(rsa_key->is_valid());
    const public_key rsa_public = rsa_key->corresponding_public_key();
    ASSERT_TRUE(rsa_public.is_valid());
    const byte_t message_bytes[] = {1, 2, 3};
    const const_byte_view message(message_bytes, 3);
    EXPECT_FALSE(rsa_key->sign(signature_algorithm::rsa_pss_rsae_sha256, message).empty());
    EXPECT_THROW(ignore = rsa_key->sign(signature_algorithm::ecdsa_secp256r1_sha256, message), value_exception);
    EXPECT_THROW(ignore = rsa_key->sign(signature_algorithm::ed25519, message), value_exception);
    EXPECT_FALSE(rsa_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, message, const_byte_view()));
    EXPECT_FALSE(rsa_public.verify(signature_algorithm::ed25519, message, const_byte_view()));

    const byte_vector sec1 = sec1_scalar_one();
    const optional<private_key> ec_key = private_key::parse(sec1.view());
    ASSERT_TRUE(ec_key.has_value());
    EXPECT_TRUE(ec_key->is_valid());
    const public_key ec_public = ec_key->corresponding_public_key();
    ASSERT_TRUE(ec_public.is_valid());
    const byte_vector ec_signature = ec_key->sign(signature_algorithm::ecdsa_secp256r1_sha256, message);
    EXPECT_FALSE(ec_signature.empty());
    EXPECT_THROW(ignore = ec_key->sign(signature_algorithm::ecdsa_secp384r1_sha384, message), value_exception);
    EXPECT_THROW(ignore = ec_key->sign(signature_algorithm::rsa_pkcs1_sha256, message), value_exception);
    const byte_t dummy[] = {1};
    EXPECT_FALSE(ec_public.verify(signature_algorithm::rsa_pkcs1_sha256, message, const_byte_view(dummy, 1)));
    EXPECT_FALSE(ec_public.verify(signature_algorithm::ecdsa_secp384r1_sha384, message, const_byte_view(dummy, 1)));
    EXPECT_FALSE(ec_public.verify(signature_algorithm::ed25519, message, const_byte_view(dummy, 1)));

    ed25519_public_key ed_raw{};
    ed_raw = valid_ed25519_public_key();
    const optional<public_key> ed_public = public_key::from_ed25519(ed_raw);
    ASSERT_TRUE(ed_public.has_value());
    EXPECT_FALSE(ed_public->verify(signature_algorithm::rsa_pkcs1_sha256, message, const_byte_view(dummy, 1)));
    EXPECT_FALSE(ed_public->verify(signature_algorithm::ed25519, message, const_byte_view(dummy, 1)));
}

TEST(KeyTest, RejectsNonSequenceSpkiTopLevel) {
    const byte_vector octet_string = tlv(0x04, byte_vector{0x01});
    EXPECT_FALSE(public_key::parse(octet_string.view()).has_value());
    const byte_vector set_value = tlv(0x31, {});
    EXPECT_FALSE(public_key::parse(set_value.view()).has_value());
}

TEST(KeyTest, RejectsPrimitiveSequenceTags) {
    const byte_vector primitive_sequence = tlv(0x10, {});
    EXPECT_FALSE(public_key::parse(primitive_sequence.view()).has_value());
    EXPECT_FALSE(public_key::parse(tlv(0x30, primitive_sequence).view()).has_value());
    EXPECT_FALSE(private_key::parse(primitive_sequence.view()).has_value());
    EXPECT_FALSE(private_key::parse(tlv(0x30, concat({integer_der({0}), primitive_sequence})).view()).has_value());

    const optional<private_key> ec_key = private_key::parse(sec1_scalar_one().view());
    ASSERT_TRUE(ec_key.has_value());
    const public_key ec_public = ec_key->corresponding_public_key();
    ASSERT_TRUE(ec_public.is_valid());
    const byte_t message[] = {1};
    EXPECT_FALSE(ec_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view(message, 1),
                                  primitive_sequence.view()));
}

TEST(KeyTest, CoversPkcs8OptionalParametersAndMissingInnerFields) {
    const byte_vector version0 = integer_der({0x00});
    const byte_vector rsa_pkcs1 = read_file("tests/resource/crypto/rsa_pkcs1_private.der");
    ASSERT_FALSE(rsa_pkcs1.empty());
    const byte_vector rsa_alg_no_param = seq_of({tlv(0x06, rsa_oid_value())});
    const byte_vector rsa_inner = tlv(0x04, rsa_pkcs1);
    EXPECT_TRUE(private_key::parse(seq_of({version0, rsa_alg_no_param, rsa_inner}).view()).has_value());
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg_no_param}).view()).has_value());
    const byte_vector rsa_alg = seq_of({tlv(0x06, rsa_oid_value()), null_der()});
    EXPECT_FALSE(private_key::parse(seq_of({version0, rsa_alg}).view()).has_value());

    const byte_vector ec_alg = seq_of({tlv(0x06, oid_ec_public_key()), tlv(0x06, oid_p256())});
    EXPECT_FALSE(private_key::parse(seq_of({version0, ec_alg}).view()).has_value());

    const byte_vector ed_alg = seq_of({tlv(0x06, oid_ed25519())});
    EXPECT_FALSE(private_key::parse(seq_of({version0, ed_alg}).view()).has_value());
    const byte_vector malformed_ed_iv = concat({byte_vector{0x05, 0x20}, byte_vector(32, 0x01)});
    EXPECT_FALSE(private_key::parse(seq_of({version0, ed_alg, tlv(0x04, malformed_ed_iv)}).view()).has_value());
}

TEST(KeyTest, MovedFromPrivateKeysRetainTypeAndFailOperations) {
    const byte_t message_bytes[] = {1, 2, 3};
    const const_byte_view message(message_bytes, 3);

    const byte_vector rsa_der = read_file("tests/resource/crypto/rsa_pkcs1_private.der");
    ASSERT_FALSE(rsa_der.empty());
    optional<private_key> rsa_parsed = private_key::parse(rsa_der.view());
    ASSERT_TRUE(rsa_parsed.has_value());
    private_key rsa_source = move(*rsa_parsed);
    ASSERT_TRUE(rsa_source.is_valid());
    private_key rsa_moved(move(rsa_source));
    EXPECT_EQ(rsa_source.type(), public_key::algorithm::rsa);
    EXPECT_FALSE(rsa_source.is_valid());
    EXPECT_FALSE(rsa_source.corresponding_public_key().is_valid());
    EXPECT_THROW(ignore = rsa_source.sign(signature_algorithm::rsa_pkcs1_sha256, message), value_exception);
    EXPECT_TRUE(rsa_moved.is_valid());

    const byte_vector sec1 = sec1_scalar_one();
    optional<private_key> ec_parsed = private_key::parse(sec1.view());
    ASSERT_TRUE(ec_parsed.has_value());
    private_key ec_source = move(*ec_parsed);
    ASSERT_TRUE(ec_source.is_valid());
    private_key ec_moved(move(ec_source));
    EXPECT_EQ(ec_source.type(), public_key::algorithm::ec);
    EXPECT_FALSE(ec_source.is_valid());
    EXPECT_FALSE(ec_source.corresponding_public_key().is_valid());
    EXPECT_THROW(ignore = ec_source.sign(signature_algorithm::ecdsa_secp256r1_sha256, message), value_exception);
    EXPECT_TRUE(ec_moved.is_valid());

    ed25519_private_key seed{};
    for (size_t i = 0; i < 32; ++i) {
        seed[i] = byte_t(i + 1);
    }
    const byte_vector seed_bytes(seed.data(), seed.size());
    const byte_vector ed_alg = seq_of({tlv(0x06, oid_ed25519())});
    const byte_vector ed_der = seq_of({integer_der({0x00}), ed_alg, tlv(0x04, seed_bytes)});
    optional<private_key> ed_parsed = private_key::parse(ed_der.view());
    ASSERT_TRUE(ed_parsed.has_value());
    private_key ed_source = move(*ed_parsed);
    ASSERT_TRUE(ed_source.is_valid());
    private_key ed_moved(move(ed_source));
    EXPECT_EQ(ed_source.type(), public_key::algorithm::ed25519);
    EXPECT_FALSE(ed_source.is_valid());
    EXPECT_FALSE(ed_source.corresponding_public_key().is_valid());
    EXPECT_THROW(ignore = ed_source.sign(signature_algorithm::ed25519, message), value_exception);
    EXPECT_TRUE(ed_moved.is_valid());

    const byte_vector rsa_spki = read_file("tests/resource/crypto/rsa_spki.der");
    ASSERT_FALSE(rsa_spki.empty());
    optional<public_key> public_parsed = public_key::parse(rsa_spki.view());
    ASSERT_TRUE(public_parsed.has_value());
    public_key public_source = move(*public_parsed);
    ASSERT_TRUE(public_source.is_valid());
    public_key public_moved(move(public_source));
    EXPECT_EQ(public_source.type(), public_key::algorithm::rsa);
    EXPECT_FALSE(public_source.is_valid());
    EXPECT_FALSE(public_source.verify(signature_algorithm::rsa_pkcs1_sha256, message, const_byte_view()));
    EXPECT_TRUE(public_moved.is_valid());
}

TEST(KeyTest, RejectsEmptyEcdsaSignatureDer) {
    const byte_vector sec1 = sec1_scalar_one();
    const optional<private_key> ec_key = private_key::parse(sec1.view());
    ASSERT_TRUE(ec_key.has_value());
    const public_key ec_public = ec_key->corresponding_public_key();
    ASSERT_TRUE(ec_public.is_valid());
    const byte_t message[] = {1};
    EXPECT_FALSE(ec_public.verify(signature_algorithm::ecdsa_secp256r1_sha256, const_byte_view(message, 1),
                                  const_byte_view()));
}
