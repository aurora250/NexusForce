#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::inner;

namespace {
    byte_vector text_bytes(const string_view text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
    }

    dtls13_record_layer make_layer(const uint64_t epoch, const tls_cipher_suite suite) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t key_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
        byte_vector secret(tls_hash_size(hash), 0x11);
        const byte_vector key =
                tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), key_length);
        const byte_vector iv = tls_hkdf_expand_label(hash, secret.view(), "iv", const_byte_view(), 12);
        dtls13_record_layer layer;
        layer.init(epoch, suite, secret.view(), key.view(), iv.view());
        return layer;
    }

    optional<byte_vector> open_record(dtls13_record_layer& layer, const byte_vector& datagram, tls_content_type& type,
                                      size_t& consumed) {
        return layer.open(datagram.view(), consumed, type);
    }
} // namespace


TEST(Dtls13RecordTest, PlaintextRoundTrip) {
    const byte_vector payload = text_bytes("dtls13 plaintext handshake");
    const byte_vector record = dtls13_seal_plaintext(tls_content_type::handshake, 0, 7, payload.view());
    ASSERT_EQ(record.size(), 13 + payload.size());
    size_t consumed = 0;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector opened;
    ASSERT_TRUE(dtls13_open_plaintext(record.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, record.size());
    EXPECT_EQ(type, tls_content_type::handshake);
    EXPECT_EQ(epoch, 0);
    EXPECT_EQ(sequence, 7u);
    EXPECT_EQ(opened, payload);
}

TEST(Dtls13RecordTest, EncryptedRoundTripAllSuites) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector payload = text_bytes("dtls13 application data");
        const byte_vector record = sender.seal(tls_content_type::application_data, payload.view());
        ASSERT_FALSE(record.empty());
        EXPECT_GE(record.size(), dtls13_header_min_size + 16);
        size_t consumed = 0;
        tls_content_type type{};
        const optional<byte_vector> opened = open_record(receiver, record, type, consumed);
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(consumed, record.size());
        EXPECT_EQ(type, tls_content_type::application_data);
        EXPECT_EQ(*opened, payload);
    }
}

TEST(Dtls13RecordTest, SequenceNumberIsMaskedOnWire) {
    dtls13_record_layer sender = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::handshake, text_bytes("x").view());
    ASSERT_FALSE(record.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    dtls13_record_layer receiver = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, TamperedRecordIsRejected) {
    dtls13_record_layer sender = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(2, tls_cipher_suite::tls_aes_128_gcm_sha256);
    byte_vector record = sender.seal(tls_content_type::handshake, text_bytes("finished").view());
    ASSERT_FALSE(record.empty());
    record[record.size() - 1] = static_cast<byte_t>(record[record.size() - 1] ^ 0x01U);
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, ReplayedRecordIsRejected) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("once").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, OutOfOrderWithinEpochIsAccepted) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("first").view());
    const byte_vector second = sender.seal(tls_content_type::application_data, text_bytes("second").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, second, type, consumed).has_value());
    EXPECT_TRUE(open_record(receiver, first, type, consumed).has_value());
}

TEST(Dtls13RecordTest, AckRoundTrip) {
    vector<dtls13_record_number> numbers;
    numbers.push_back(dtls13_record_number{2, 5});
    numbers.push_back(dtls13_record_number{3, 0x0102030405ULL});
    const byte_vector body = dtls13_record_layer::serialize_ack(numbers);
    const optional<vector<dtls13_record_number>> parsed = dtls13_record_layer::parse_ack(body.view());
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed->size(), 2u);
    EXPECT_EQ((*parsed)[0].epoch, 2u);
    EXPECT_EQ((*parsed)[0].sequence, 5u);
    EXPECT_EQ((*parsed)[1].epoch, 3u);
    EXPECT_EQ((*parsed)[1].sequence, 0x0102030405ULL);
}

TEST(Dtls13RecordTest, MalformedAckIsRejected) {
    byte_vector body;
    body.push_back(0x00);
    body.push_back(0x10);
    EXPECT_FALSE(dtls13_record_layer::parse_ack(body.view()).has_value());
}
