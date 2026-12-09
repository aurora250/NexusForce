#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/http/http3/quic_crypto.hpp>
#include <NeForce/core/file/file.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    string read_text_file(const path& file) {
        const neforce::file f(file);
        return f.read();
    }
} // namespace


TEST(QuicCryptoTest, HkdfMatchesRfc5869CaseOne) {
    const byte_vector ikm = from_hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b").value();
    const byte_vector salt = from_hex("000102030405060708090a0b0c").value();
    const byte_vector info = from_hex("f0f1f2f3f4f5f6f7f8f9").value();
    const auto prk = quic_hkdf_extract(salt, ikm);
    EXPECT_EQ(to_hex(prk), "077709362c2e32df0ddc3f0dc47bba63"
                           "90b6c73bb50f9c3122ec844ad7c2b3e5");
    const auto okm = quic_hkdf_expand(prk, info, 42);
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
