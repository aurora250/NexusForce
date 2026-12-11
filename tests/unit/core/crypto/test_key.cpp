#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/x509.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
#include "../../../helper/utils.hpp"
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
