#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::text_bytes;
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

    byte_vector seal_tls13_at_sequence(const tls_traffic_keys& keys, const uint64_t sequence,
                                       const tls_content_type type, const const_byte_view content) {
        byte_vector inner(content);
        inner.push_back(static_cast<byte_t>(type));
        byte_vector aad;
        byte_writer writer(aad);
        writer.write_u8(0x17U);
        writer.write_u8(0x03U);
        writer.write_u8(0x03U);
        writer.write_be16(static_cast<uint16_t>(inner.size() + 16));
        byte_vector nonce(keys.iv.begin(), keys.iv.end());
        nonce.resize(12, 0);
        for (size_t index = 0; index < 8; ++index) {
            nonce[12 - 8 + index] =
                    static_cast<byte_t>(nonce[12 - 8 + index] ^ ((sequence >> (56 - 8 * index)) & 0xFFU));
        }
        aes_gcm cipher(aes_key_size::bits_128, keys.key.view());
        byte_vector tag(16);
        byte_vector ciphertext = cipher.encrypt(inner.view(), nonce.view(), aad.view(), tag.data(), tag.size());
        ciphertext.insert(ciphertext.end(), tag.begin(), tag.end());
        return ciphertext;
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
        const optional<byte_vector> opened = receiver.open(tls_content_type::application_data, inner, sealed.view());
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
    const byte_vector first = tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "key", const_byte_view(), 16);
    const byte_vector second = tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "key", const_byte_view(), 16);
    EXPECT_EQ(first, second);
    EXPECT_EQ(first.size(), 16u);
    const byte_vector iv = tls_hkdf_expand_label(tls_hash::sha256, secret.view(), "iv", const_byte_view(), 12);
    EXPECT_EQ(iv.size(), 12u);
    EXPECT_NE(first, iv);
}

TEST(TlsRecordLayerTest, Tls12PrfProducesRequestedLength) {
    const byte_vector secret(48, 0x44);
    const byte_vector seed = text_bytes("client random server random");
    const byte_vector master = tls12_prf(tls_hash::sha256, secret.view(), "master secret", seed.view(), 48);
    EXPECT_EQ(master.size(), 48u);
    const byte_vector block = tls12_prf(tls_hash::sha256, master.view(), "key expansion", seed.view(), 40);
    EXPECT_EQ(block.size(), 40u);
    EXPECT_NE(master, block);
}

TEST(TlsRecordLayerTest, TicketAgeValidationWrapsAroundModulus) {
    EXPECT_FALSE(tls_ticket_age_valid(0, 0, milliseconds(-1), milliseconds(10)));
    EXPECT_FALSE(tls_ticket_age_valid(0, 0, milliseconds(0), milliseconds(-1)));
    EXPECT_TRUE(tls_ticket_age_valid(0xFFFFFFF0U, 0, milliseconds(0), milliseconds(20)));
    EXPECT_TRUE(tls_ticket_age_valid(5, 0, milliseconds(0xFFFFFFFFLL), milliseconds(20)));
    EXPECT_FALSE(tls_ticket_age_valid(0, 0, milliseconds(100), milliseconds(10)));
    EXPECT_TRUE(tls_ticket_age_valid(900, 850, milliseconds(50), milliseconds(5)));
    EXPECT_EQ(tls_obfuscated_ticket_age(100, milliseconds(-50)).count(), 100u);
    EXPECT_EQ(tls_obfuscated_ticket_age(100, milliseconds(60)).count(), 160u);
}

TEST(TlsRecordLayerTest, SeedBoundsAndInvalidSuitesAreRejected) {
    tls_traffic_keys unknown = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    unknown.suite = static_cast<tls_cipher_suite>(0xFFFF);
    tls_record_layer layer;
    layer.init(tls_version::tls_1_3, unknown, false);
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    tls_content_type type{};
    EXPECT_FALSE(layer.open(tls_content_type::application_data, type, byte_vector(32, 0x11).view()).has_value());

    const tls_traffic_keys good = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    tls_record_layer tls13;
    tls13.init(tls_version::tls_1_3, good, false);
    EXPECT_TRUE(tls13.seal(tls_content_type::application_data, byte_vector(16385, 0x22).view()).empty());
    EXPECT_FALSE(tls13.open(tls_content_type::application_data, type, byte_vector(16641, 0x22).view()).has_value());
    EXPECT_FALSE(tls13.open(tls_content_type::application_data, type, byte_vector(15, 0x22).view()).has_value());

    const byte_vector padded = tls13.seal(tls_content_type::application_data, text_bytes("padding").view());
    ASSERT_FALSE(padded.empty());
    tls_record_layer tls13_receiver;
    tls13_receiver.init(tls_version::tls_1_3, good, false);
    ASSERT_TRUE(tls13_receiver.open(tls_content_type::application_data, type, padded.view()).has_value());
    EXPECT_EQ(type, tls_content_type::application_data);

    tls_record_layer zero_type_sender;
    zero_type_sender.init(tls_version::tls_1_3, good, false);
    const byte_vector zero_inner = zero_type_sender.seal(static_cast<tls_content_type>(0), const_byte_view());
    ASSERT_FALSE(zero_inner.empty());
    tls_record_layer zero_receiver;
    zero_receiver.init(tls_version::tls_1_3, good, false);
    EXPECT_FALSE(zero_receiver.open(tls_content_type::application_data, type, zero_inner.view()).has_value());
}

TEST(TlsRecordLayerTest, Tls12OpenRejectsShortPayloadsAndHonorsExplicitNonce) {
    const tls_traffic_keys aes = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    tls_record_layer sender;
    sender.init(tls_version::tls_1_2, aes, false);
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_2, aes, false);
    const byte_vector sealed = sender.seal(tls_content_type::application_data, text_bytes("tls12").view());
    ASSERT_FALSE(sealed.empty());
    tls_content_type type{};
    EXPECT_FALSE(receiver.open(tls_content_type::application_data, type, byte_vector(16, 0x11).view()).has_value());
    EXPECT_TRUE(receiver.open(tls_content_type::application_data, type, sealed.view()).has_value());

    const tls_traffic_keys chacha = make_keys(tls_cipher_suite::tls_ecdhe_rsa_chacha20_poly1305_sha256);
    tls_record_layer chacha_receiver;
    chacha_receiver.init(tls_version::tls_1_2, chacha, false);
    EXPECT_FALSE(
            chacha_receiver.open(tls_content_type::application_data, type, byte_vector(8, 0x11).view()).has_value());
    EXPECT_FALSE(
            chacha_receiver.open(tls_content_type::application_data, type, byte_vector(16, 0x11).view()).has_value());

    tls_record_layer sha384;
    sha384.init(tls_version::tls_1_2, make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384), true);
    const byte_vector sha384_record = sha384.seal(tls_content_type::handshake, text_bytes("sha384").view());
    ASSERT_FALSE(sha384_record.empty());
    tls_record_layer sha384_receiver;
    sha384_receiver.init(tls_version::tls_1_2, make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384), false);
    ASSERT_TRUE(sha384_receiver.open(tls_content_type::handshake, type, sha384_record.view()).has_value());
    EXPECT_EQ(type, tls_content_type::handshake);
}

TEST(TlsRecordLayerTest, ExtensionParsingRejectsMalformedBlocksAndFindsValues) {
    const byte_vector valid = byte_vector{0x00, 0x0A, 0x00, 0x02, 0x00, 0x1D};
    const optional<vector<tls_extension>> parsed = tls_parse_extensions(valid.view());
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->size(), 1u);
    const_byte_view value{};
    EXPECT_TRUE(tls_find_extension(*parsed, 0x000A, value));
    EXPECT_EQ(value.size(), 2u);
    EXPECT_EQ(value[0], 0x00);
    EXPECT_EQ(value[1], 0x1D);
    EXPECT_FALSE(tls_find_extension(*parsed, 0x000B, value));

    const byte_vector truncated_header = byte_vector{0x00, 0x0A, 0x00};
    EXPECT_FALSE(tls_parse_extensions(truncated_header.view()).has_value());
    const byte_vector overrun = byte_vector{0x00, 0x0A, 0x00, 0x04, 0x00, 0x1D};
    EXPECT_FALSE(tls_parse_extensions(overrun.view()).has_value());
    const byte_vector duplicate = byte_vector{0x00, 0x0A, 0x00, 0x02, 0x00, 0x1D, 0x00, 0x0A, 0x00, 0x00};
    EXPECT_FALSE(tls_parse_extensions(duplicate.view()).has_value());
    const optional<vector<tls_extension>> empty = tls_parse_extensions(const_byte_view());
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(empty->empty());
    EXPECT_EQ(tls_hash_size(tls_hash::sha256), 32u);
    EXPECT_EQ(tls_hash_size(tls_hash::sha384), 48u);
}

TEST(TlsRecordLayerTest, ResetClearsKeysAndSequence) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    tls_record_layer layer;
    layer.init(tls_version::tls_1_3, keys, false);
    const byte_vector sealed = layer.seal(tls_content_type::application_data, text_bytes("before reset").view());
    ASSERT_FALSE(sealed.empty());
    EXPECT_EQ(layer.sequence(), 1u);
    layer.reset();
    EXPECT_EQ(layer.sequence(), 0u);
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, text_bytes("after reset").view()).empty());
    tls_content_type type{};
    EXPECT_FALSE(layer.open(tls_content_type::application_data, type, sealed.view()).has_value());

    tls_record_layer fresh;
    EXPECT_TRUE(fresh.seal(tls_content_type::application_data, text_bytes("fresh").view()).empty());
    EXPECT_FALSE(fresh.open(tls_content_type::application_data, type, sealed.view()).has_value());
    fresh.reset();
    EXPECT_EQ(fresh.sequence(), 0u);
}

TEST(TlsRecordLayerTest, OpenRejectsRecordExactlyAtSequenceLimit) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector previous = seal_tls13_at_sequence(
            keys, tls_max_records_per_key - 1, tls_content_type::application_data, text_bytes("previous").view());
    tls_record_layer allowed;
    allowed.init(tls_version::tls_1_3, keys, false);
    allowed.set_sequence(tls_max_records_per_key - 1);
    tls_content_type type{};
    const optional<byte_vector> opened = allowed.open(tls_content_type::application_data, type, previous.view());
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, text_bytes("previous"));

    const byte_vector record = seal_tls13_at_sequence(keys, tls_max_records_per_key, tls_content_type::application_data,
                                                      text_bytes("limit").view());
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_3, keys, false);
    receiver.set_sequence(tls_max_records_per_key);
    EXPECT_FALSE(receiver.open(tls_content_type::application_data, type, record.view()).has_value());
}

TEST(TlsRecordLayerTest, OpenAcceptsMaximumTls13CiphertextSize) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector content(16623, 0x5A);
    const byte_vector record = seal_tls13_at_sequence(keys, 0, tls_content_type::application_data, content.view());
    ASSERT_EQ(record.size(), 16640u);
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_3, keys, false);
    tls_content_type type{};
    const optional<byte_vector> opened = receiver.open(tls_content_type::application_data, type, record.view());
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, content);
    EXPECT_EQ(type, tls_content_type::application_data);
}

TEST(TlsRecordLayerTest, RecordSequenceLimitRejectsFurtherRecords) {
    const tls_traffic_keys keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    tls_record_layer sender;
    sender.init(tls_version::tls_1_3, keys, false);
    sender.set_sequence(tls_max_records_per_key - 1);
    tls_record_layer receiver;
    receiver.init(tls_version::tls_1_3, keys, false);
    receiver.set_sequence(tls_max_records_per_key - 1);
    const byte_vector last = sender.seal(tls_content_type::application_data, text_bytes("last").view());
    ASSERT_FALSE(last.empty());
    EXPECT_EQ(sender.sequence(), tls_max_records_per_key);
    EXPECT_TRUE(sender.seal(tls_content_type::application_data, text_bytes("over").view()).empty());
    tls_content_type type{};
    const optional<byte_vector> opened = receiver.open(tls_content_type::application_data, type, last.view());
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, text_bytes("last"));
    EXPECT_EQ(receiver.sequence(), tls_max_records_per_key);
    EXPECT_FALSE(receiver.open(tls_content_type::application_data, type, last.view()).has_value());

    tls_record_layer exhausted;
    exhausted.init(tls_version::tls_1_3, keys, false);
    exhausted.set_sequence(tls_max_records_per_key);
    EXPECT_TRUE(exhausted.seal(tls_content_type::application_data, text_bytes("exhausted").view()).empty());
    EXPECT_FALSE(exhausted.open(tls_content_type::application_data, type, last.view()).has_value());
}
