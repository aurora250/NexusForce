#include "../../../../../src/network/http/http3/quic_crypto.hpp"
#include <NeForce/core/crypto/key.hpp>
#include <NeForce/core/crypto/signature.hpp>
#include <NeForce/core/crypto/x509_store.hpp>
#include <NeForce/core/kdf/hkdf.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/http_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::read_text_file;

TEST(QuicCryptoTest, HkdfMatchesRfc5869CaseOne) {
    const byte_vector ikm = from_hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b").value();
    const byte_vector salt = from_hex("000102030405060708090a0b0c").value();
    const byte_vector info = from_hex("f0f1f2f3f4f5f6f7f8f9").value();
    const auto prk = HKDF::extract(salt.view(), ikm.view());
    EXPECT_EQ(to_hex(prk), "077709362c2e32df0ddc3f0dc47bba63"
                           "90b6c73bb50f9c3122ec844ad7c2b3e5");
    const auto okm = HKDF::expand(prk.view(), info.view(), 42);
    EXPECT_EQ(to_hex(okm), "3cb25f25faacd57a90434f64d0362f2a"
                           "2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
                           "34007208d5b887185865");
}

TEST(QuicCryptoTest, InitialKeysMatchRfc9001AppendixA) {
    const byte_vector dcid = from_hex("8394c8f03e515708").value();
    quic_packet_keys client;
    quic_packet_keys server;
    quic_derive_initial_keys(dcid, client, server);
    EXPECT_EQ(to_hex(byte_vector(client.key, client.key + 16)), "1f369613dd76d5467730efcbe3b1a22d");
    EXPECT_EQ(to_hex(byte_vector(client.iv, client.iv + 12)), "fa044b2f42a3fd3b46fb255c");
    EXPECT_EQ(to_hex(byte_vector(client.hp, client.hp + 16)), "9f50449e04a0e810283a1e9933adedd2");
    EXPECT_TRUE(server.valid);
}

TEST(QuicCryptoTest, AeadEncryptsAndRejectsTampering) {
    byte_t key[16] = {};
    byte_t nonce[12] = {};
    for (int i = 0; i < 16; ++i) {
        key[i] = static_cast<byte_t>(i);
    }
    for (int i = 0; i < 12; ++i) {
        nonce[i] = static_cast<byte_t>(0xA0 + i);
    }
    const byte_vector aad = {1, 2, 3};
    const byte_vector plaintext = {'h', 'e', 'l', 'l', 'o'};
    byte_vector ciphertext;
    byte_t tag[16] = {};
    ASSERT_TRUE(quic_aead_encrypt(key, nonce, aad, plaintext, ciphertext, tag));
    EXPECT_EQ(ciphertext.size(), plaintext.size());

    byte_vector decrypted;
    ASSERT_TRUE(quic_aead_decrypt(key, nonce, aad, ciphertext, tag, decrypted));
    EXPECT_EQ(decrypted, plaintext);

    ciphertext[0] ^= 0x01;
    EXPECT_FALSE(quic_aead_decrypt(key, nonce, aad, ciphertext, tag, decrypted));
}

TEST(QuicCryptoTest, HeaderProtectionMaskMatchesRfc9001AppendixA) {
    const byte_vector hp_key = from_hex("9f50449e04a0e810283a1e9933adedd2").value();
    const byte_vector sample = from_hex("d1b1c98dd7689fb8ec11d242b123dc9b").value();
    byte_t mask[5] = {};
    ASSERT_TRUE(quic_header_protection_mask(hp_key.data(), sample.data(), mask));
    EXPECT_EQ(to_hex(byte_vector(mask, mask + 5)), "437b9aec36");
}

TEST(QuicCryptoTest, X25519SharedSecretMatchesBothSides) {
    byte_vector client_private;
    byte_vector client_public;
    byte_vector server_private;
    byte_vector server_public;
    ASSERT_TRUE(quic_x25519_keypair(client_private, client_public));
    ASSERT_TRUE(quic_x25519_keypair(server_private, server_public));
    EXPECT_EQ(client_private.size(), 32u);
    EXPECT_EQ(client_public.size(), 32u);

    byte_vector client_secret;
    byte_vector server_secret;
    ASSERT_TRUE(quic_x25519_shared_secret(client_private, server_public, client_secret));
    ASSERT_TRUE(quic_x25519_shared_secret(server_private, client_public, server_secret));
    EXPECT_EQ(client_secret, server_secret);
}

TEST(QuicCryptoTest, KeyScheduleDerivesDistinctTrafficSecrets) {
    const byte_vector shared(32, 0x42);
    const byte_vector hello_hash(32, 0x11);
    const byte_vector finished_hash(32, 0x22);
    const auto schedule = quic_tls13_derive_secrets(shared, hello_hash, finished_hash);
    EXPECT_EQ(schedule.client_hs_secret.size(), 32u);
    EXPECT_NE(schedule.client_hs_secret, schedule.server_hs_secret);
    EXPECT_NE(schedule.client_ap_secret, schedule.server_ap_secret);
    EXPECT_NE(schedule.client_hs_secret, schedule.client_ap_secret);

    const auto client_finished = quic_tls13_finished_verify_data(schedule.client_hs_secret, hello_hash);
    const auto server_finished = quic_tls13_finished_verify_data(schedule.server_hs_secret, hello_hash);
    EXPECT_EQ(client_finished.size(), 32u);
    EXPECT_NE(client_finished, server_finished);
}

TEST(QuicCryptoTest, CertificateSignAndVerifyRoundtrip) {
    path key_path;
    path cert_path;
    path base = path::current_path();
    for (int depth = 0; depth < 5; ++depth) {
        const path cert_candidate = base / "tests/resource/test-server.crt";
        const path key_candidate = base / "tests/resource/test-server.key";
        if (cert_candidate.exists() && key_candidate.exists()) {
            cert_path = cert_candidate;
            key_path = key_candidate;
            break;
        }
        base = base.parent_path();
    }
    if (!cert_path.exists() || !key_path.exists()) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    const string key_pem = read_text_file(key_path);
    const string cert_pem = read_text_file(cert_path);
    byte_vector cert_der;
    ASSERT_TRUE(quic_certificate_to_der(cert_pem.view(), cert_der));
    EXPECT_FALSE(cert_der.empty());

    const byte_vector content = {'t', 'e', 's', 't'};
    byte_vector signature;
    uint16_t scheme = 0;
    ASSERT_TRUE(quic_tls13_sign(key_pem.view(), content, signature, scheme));
    EXPECT_FALSE(signature.empty());
    EXPECT_TRUE(quic_tls13_verify(cert_der, scheme, content, signature));

    const byte_vector tampered = {'t', 'e', 's', 'u'};
    EXPECT_FALSE(quic_tls13_verify(cert_der, scheme, tampered, signature));
}

TEST(QuicCryptoTest, VerifyChainRequiresTrustedRootAndMatchingHostname) {
    path cert_path;
    path base = path::current_path();
    for (int depth = 0; depth < 5; ++depth) {
        const path candidate = base / "tests/resource/test-server.crt";
        if (candidate.exists()) {
            cert_path = candidate;
            break;
        }
        base = base.parent_path();
    }
    if (!cert_path.exists()) {
        GTEST_SKIP() << "test certificate unavailable";
    }

    const string cert_pem = read_text_file(cert_path);
    vector<byte_vector> chain;
    ASSERT_TRUE(quic_certificate_chain_to_der(cert_pem.view(), chain));
    EXPECT_EQ(chain.size(), 1u);

    const optional<x509_cert> certificate = x509_cert::parse_pem(cert_pem.view());
    ASSERT_TRUE(certificate.has_value());
    x509_store store;

    EXPECT_FALSE(quic_tls13_verify_chain({}, store, string_view()));
    EXPECT_FALSE(quic_tls13_verify_chain(chain, store, string_view("localhost")));

    store.add_certificate(*certificate);
    EXPECT_TRUE(quic_tls13_verify_chain(chain, store, string_view("localhost")));
    EXPECT_TRUE(quic_tls13_verify_chain(chain, store, string_view()));
    EXPECT_FALSE(quic_tls13_verify_chain(chain, store, string_view("example.com")));

    const byte_vector content = {'t', 'e', 's', 't'};
    byte_vector signature;
    uint16_t scheme = 0;
    const path key_path = cert_path.parent_path() / "test-server.key";
    if (key_path.exists()) {
        const string key_pem = read_text_file(key_path);
        ASSERT_TRUE(quic_tls13_sign(key_pem.view(), content, signature, scheme));
        EXPECT_TRUE(quic_tls13_verify_peer(chain, store, string_view("localhost"), scheme, content, signature));
        EXPECT_FALSE(quic_tls13_verify_peer(chain, store, string_view("example.com"), scheme, content, signature));
    }
}

TEST(QuicCryptoTest, RejectsInvalidX25519InputsAndLowOrderPeerKeys) {
    byte_vector secret;
    EXPECT_FALSE(quic_x25519_shared_secret(byte_vector(31, 0x11), byte_vector(32, 0x22), secret));
    EXPECT_FALSE(quic_x25519_shared_secret(byte_vector(32, 0x11), byte_vector(33, 0x22), secret));

    byte_vector private_key;
    byte_vector public_key;
    ASSERT_TRUE(quic_x25519_keypair(private_key, public_key));
    EXPECT_FALSE(quic_x25519_shared_secret(private_key, byte_vector(32, 0x00), secret));
}

TEST(QuicCryptoTest, RejectsMalformedKeysAndCertificates) {
    byte_vector signature;
    uint16_t scheme = 0;
    EXPECT_FALSE(quic_tls13_sign("not a private key", byte_vector{1, 2, 3}, signature, scheme));
    EXPECT_TRUE(signature.empty());
    EXPECT_FALSE(quic_tls13_verify(byte_vector{0x30, 0x00}, 0x0804, byte_vector{1}, byte_vector{2}));

    byte_vector der(1, 0xAA);
    EXPECT_FALSE(quic_certificate_to_der("not a certificate", der));
    EXPECT_TRUE(der.empty());
    vector<byte_vector> chain;
    EXPECT_FALSE(quic_certificate_chain_to_der("not a certificate", chain));
    EXPECT_TRUE(chain.empty());
    x509_store store;
    EXPECT_FALSE(quic_tls13_verify_chain({}, store, string_view()));
    EXPECT_FALSE(quic_certificate_to_der("", der));
    EXPECT_TRUE(der.empty());
}

TEST(QuicCryptoTest, SignsWithEd25519AndEcdsaCurveKeys) {
    const byte_vector content = {'t', 'e', 's', 't'};
    {
        const byte_vector key_bytes = read_file("tests/resource/vectors/key/ed25519_0_pkcs8.pem");
        const byte_vector spki_bytes = read_file("tests/resource/vectors/key/ed25519_0_spki.der");
        ASSERT_FALSE(key_bytes.empty());
        ASSERT_FALSE(spki_bytes.empty());
        const string_view key_text(reinterpret_cast<const char*>(key_bytes.data()), key_bytes.size());
        byte_vector signature;
        uint16_t scheme = 0;
        ASSERT_TRUE(quic_tls13_sign(key_text, content, signature, scheme));
        EXPECT_EQ(scheme, static_cast<uint16_t>(signature_algorithm::ed25519));
        EXPECT_EQ(signature.size(), 64U);
        const optional<public_key> key = public_key::parse(const_byte_view(spki_bytes.data(), spki_bytes.size()));
        ASSERT_TRUE(key.has_value());
        EXPECT_TRUE(key->verify(signature_algorithm::ed25519, content.view(), signature.view()));
    }

    const char* const key_paths[] = {"tests/resource/crypto/ecc-dtls/server-ec.key",
                                     "tests/resource/crypto/ecc-dtls/server-ec384.key"};
    const signature_algorithm algorithms[] = {signature_algorithm::ecdsa_secp256r1_sha256,
                                              signature_algorithm::ecdsa_secp384r1_sha384};
    for (size_t i = 0; i < 2; ++i) {
        const byte_vector key_bytes = read_file(key_paths[i]);
        ASSERT_FALSE(key_bytes.empty());
        const string_view key_text(reinterpret_cast<const char*>(key_bytes.data()), key_bytes.size());
        byte_vector signature;
        uint16_t scheme = 0;
        ASSERT_TRUE(quic_tls13_sign(key_text, content, signature, scheme));
        EXPECT_EQ(scheme, static_cast<uint16_t>(algorithms[i]));
        EXPECT_FALSE(signature.empty());
    }

    const string_view p521_pem = "-----BEGIN PRIVATE KEY-----\n"
                                 "MIHuAgEAMBAGByqGSM49AgEGBSuBBAAjBIHWMIHTAgEBBEIBGEzvruZhkoRZGDaa\n"
                                 "hZCDV+h40Hyfur1jmK0mlcFzSUPZOxQfUBt6+N37IhZvSF64YBzq+SENXX+ETA7D\n"
                                 "AxW+cZuhgYkDgYYABAAVLTNz/J2EdWlkiOWW5C6FNTHr3cadZGvzwGHvIqh1fzYI\n"
                                 "YxvRX+X/OxlPhQxsZ/4JkbyhaByUmD+/b6u61S64iQFy/GUWbnFIQ/l9hitl3r9/\n"
                                 "kqgBj8PELsmHNwTBBcl5rms252Lfwqydu/isxH9GVIdi6aS/KDpDr8lRfNwlvgMj\n"
                                 "hg==\n"
                                 "-----END PRIVATE KEY-----\n";
    byte_vector signature;
    uint16_t scheme = 0;
    ASSERT_TRUE(quic_tls13_sign(p521_pem, content, signature, scheme));
    EXPECT_EQ(scheme, static_cast<uint16_t>(signature_algorithm::ecdsa_secp521r1_sha512));
    EXPECT_FALSE(signature.empty());
}

TEST(QuicCryptoTest, RejectsInvalidCertificateChainAndEmptyPemBlock) {
    x509_store store;
    const vector<byte_vector> invalid_chain{byte_vector{0x30, 0x00}};
    EXPECT_FALSE(quic_tls13_verify_chain(invalid_chain, store, string_view()));
    vector<byte_vector> chain;
    const string empty_pem = "-----BEGIN CERTIFICATE-----\n-----END CERTIFICATE-----\n";
    EXPECT_FALSE(quic_certificate_chain_to_der(empty_pem.view(), chain));
    EXPECT_TRUE(chain.empty());
}

TEST(QuicCryptoTest, NonceXorsAllPacketNumberBytesOnce) {
    const byte_t iv[12] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b};
    const uint64_t packet_number = 0x0102030405060708ULL;
    byte_t nonce[12] = {};
    quic_make_nonce(iv, packet_number, nonce);
    EXPECT_EQ(to_hex(byte_vector(nonce, nonce + 12)), "00010203050705030d0f0d03");
}
