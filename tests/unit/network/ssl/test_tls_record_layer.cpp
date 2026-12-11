#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;

namespace {
    tls_traffic_keys make_keys(const tls_cipher_suite suite) {
        const tls_cipher_traits traits = cipher_traits(suite);
        tls_traffic_keys keys;
        keys.suite = suite;
        keys.key.assign(traits.key_length, 0x11);
        keys.iv.assign(traits.iv_length, 0x22);
        return keys;
    }

    byte_vector text_bytes(const string_view text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

    void expect_round_trip(const tls_version version, const tls_cipher_suite suite) {
        const tls_traffic_keys keys = make_keys(suite);
        tls_record_layer sender;
        sender.init(version, keys, false);
        tls_record_layer receiver;
        receiver.init(version, keys, false);
        const byte_vector plaintext = text_bytes("native tls record payload");
        const byte_vector sealed = sender.seal(tls_content_type::application_data, plaintext.view());
        ASSERT_FALSE(sealed.empty());
        tls_content_type inner{};
        const optional<byte_vector> opened =
                receiver.open(tls_content_type::application_data, inner, sealed.view());
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(inner, tls_content_type::application_data);
        EXPECT_EQ(*opened, plaintext);
    }
} // namespace


TEST(TlsRecordLayerTest, Tls13RoundTripAllAeadSuites) {
    expect_round_trip(tls_version::tls_1_3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    expect_round_trip(tls_version::tls_1_3, tls_cipher_suite::tls_aes_256_gcm_sha384);
    expect_round_trip(tls_version::tls_1_3, tls_cipher_suite::tls_chacha20_poly1305_sha256);
}

TEST(TlsRecordLayerTest, Tls12RoundTripAllAeadSuites) {
    expect_round_trip(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    expect_round_trip(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384);
    expect_round_trip(tls_version::tls_1_2, tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256);
}

TEST(TlsRecordLayerTest, TamperedRecordIsRejected) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    tls_record_layer sender;
    sender.init(tls_version::tls_1_3, keys, false);
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_3, keys, false);
    byte_vector sealed = sender.seal(tls_content_type::handshake, text_bytes("finished").view());
    ASSERT_FALSE(sealed.empty());
    sealed[sealed.size() / 2] = static_cast<byte_t>(sealed[sealed.size() / 2] ^ 0x01U);
    tls_content_type inner{};
    EXPECT_FALSE(receiver.open(tls_content_type::application_data, inner, sealed.view()).has_value());
}

TEST(TlsRecordLayerTest, SequenceNumbersAreSynchronized) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    tls_record_layer sender;
    sender.init(tls_version::tls_1_3, keys, false);
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_3, keys, false);
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("first").view());
    const byte_vector second = sender.seal(tls_content_type::application_data, text_bytes("second").view());
    tls_content_type inner{};
    EXPECT_TRUE(receiver.open(tls_content_type::application_data, inner, first.view()).has_value());
    EXPECT_TRUE(receiver.open(tls_content_type::application_data, inner, second.view()).has_value());

    tls_record_layer desynchronized;
    desynchronized.init(tls_version::tls_1_3, keys, false);
    EXPECT_FALSE(desynchronized.open(tls_content_type::application_data, inner, second.view()).has_value());
}

TEST(TlsRecordLayerTest, HkdfExpandLabelIsDeterministicAndLengthBound) {
    const byte_vector secret(32, 0x33);
    const byte_vector first =
            tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "key", const_byte_view(), 16);
    const byte_vector second =
            tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "key", const_byte_view(), 16);
    EXPECT_EQ(first, second);
    EXPECT_EQ(first.size(), 16u);
    const byte_vector iv = tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "iv", const_byte_view(), 12);
    EXPECT_EQ(iv.size(), 12u);
    EXPECT_NE(first, iv);
}

TEST(TlsRecordLayerTest, Tls12PrfProducesRequestedLength) {
    const byte_vector secret(48, 0x44);
    const byte_vector seed = text_bytes("client random server random");
    const byte_vector master =
            tls12_prf(tls_hash::sha256, secret.view(), "master secret", seed.view(), 48);
    EXPECT_EQ(master.size(), 48u);
    const byte_vector block =
            tls12_prf(tls_hash::sha256, master.view(), "key expansion", seed.view(), 40);
    EXPECT_EQ(block.size(), 40u);
    EXPECT_NE(master, block);
}
