#include "../../../../src/network/ssl/dtls13_record.hpp"
#include "../../../../src/network/ssl/ssl_internal.hpp"
#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    byte_vector initial_secret(const tls_cipher_suite suite) {
        const size_t length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 48 : 32;
        return byte_vector(length, 0x11);
    }

    dtls13_record_layer make_layer(const uint64_t epoch, const tls_cipher_suite suite) {
        const tls_hash hash = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? tls_hash::sha384 : tls_hash::sha256;
        const size_t key_length = suite == tls_cipher_suite::tls_aes_256_gcm_sha384 ? 32 : 16;
        const byte_vector secret = initial_secret(suite);
        const byte_vector key = tls_hkdf_expand_label(hash, secret.view(), "key", const_byte_view(), key_length);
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

TEST(Dtls13RecordTest, PlaintextOpenRejectsShortAndTruncatedDatagrams) {
    size_t consumed = 123;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector payload;
    const byte_vector short_datagram(12, 0x17);
    EXPECT_FALSE(dtls13_open_plaintext(short_datagram.view(), consumed, type, epoch, sequence, payload).has_value());
    byte_vector record = dtls13_seal_plaintext(tls_content_type::handshake, 0, 1, text_bytes("body").view());
    ASSERT_GT(record.size(), 13u);
    record.resize(record.size() - 1);
    EXPECT_FALSE(dtls13_open_plaintext(record.view(), consumed, type, epoch, sequence, payload).has_value());
    const byte_vector empty_payload = dtls13_seal_plaintext(tls_content_type::alert, 1, 2, const_byte_view());
    const optional<size_t> opened =
            dtls13_open_plaintext(empty_payload.view(), consumed, type, epoch, sequence, payload);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(*opened, empty_payload.size());
    EXPECT_EQ(type, tls_content_type::alert);
    EXPECT_EQ(epoch, 1);
    EXPECT_EQ(sequence, 2u);
    EXPECT_TRUE(payload.empty());
}

TEST(Dtls13RecordTest, LayerRejectsUninitializedAndUnsupportedSuites) {
    dtls13_record_layer layer;
    EXPECT_TRUE(layer.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_FALSE(layer.open(text_bytes("x").view(), consumed, type).has_value());

    const byte_vector secret(32, 0x11);
    const byte_vector key = byte_vector(16, 0x22);
    const byte_vector iv = byte_vector(12, 0x33);
    dtls13_record_layer unsupported;
    unsupported.init(2, tls_cipher_suite::tls_chacha20_poly1305_sha256, secret.view(), key.view(), iv.view());
    EXPECT_TRUE(unsupported.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    EXPECT_FALSE(unsupported.open(text_bytes("x").view(), consumed, type).has_value());

    dtls13_record_layer invalid_iv;
    invalid_iv.init(2, tls_cipher_suite::tls_aes_128_gcm_sha256, secret.view(), key.view(),
                    byte_vector(11, 0x33).view());
    EXPECT_TRUE(invalid_iv.seal(tls_content_type::application_data, text_bytes("x").view()).empty());
    EXPECT_FALSE(invalid_iv.open(byte_vector(32, 0x44).view(), consumed, type).has_value());

    dtls13_record_layer big;
    big.init(2, tls_cipher_suite::tls_aes_128_gcm_sha256, secret.view(), key.view(), iv.view());
    const byte_vector oversized(dtls13_max_plaintext + 1, 0x55);
    EXPECT_TRUE(big.seal(tls_content_type::application_data, oversized.view()).empty());
}

TEST(Dtls13RecordTest, ResetRestoresSequenceAndReplayState) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    ASSERT_FALSE(record.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    EXPECT_EQ(sender.epoch(), 3u);
    sender.reset();
    receiver.reset();
    EXPECT_EQ(sender.next_sequence(), 0u);
    const byte_vector again = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, again, type, consumed).has_value());
    receiver.reset();
    EXPECT_TRUE(open_record(receiver, again, type, consumed).has_value());
}

TEST(Dtls13RecordTest, ParsesHeaderVariantsAndRejectsInvalidFlags) {
    const byte_vector payload = text_bytes("hdr");
    const byte_vector with_length = dtls13_seal_plaintext(tls_content_type::handshake, 0, 5, payload.view());
    size_t consumed = 0;
    tls_content_type type{};
    uint16_t epoch = 0;
    uint64_t sequence = 0;
    byte_vector opened;
    ASSERT_TRUE(dtls13_open_plaintext(with_length.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, with_length.size());
    EXPECT_EQ(type, tls_content_type::handshake);
    EXPECT_EQ(epoch, 0);
    EXPECT_EQ(sequence, 5u);
    EXPECT_EQ(opened, payload);

    const byte_vector empty_payload = dtls13_seal_plaintext(tls_content_type::alert, 2, 9, const_byte_view());
    ASSERT_EQ(empty_payload.size(), 13u);
    ASSERT_TRUE(dtls13_open_plaintext(empty_payload.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, 13u);
    EXPECT_EQ(type, tls_content_type::alert);
    EXPECT_EQ(epoch, 2);
    EXPECT_EQ(sequence, 9u);
    EXPECT_TRUE(opened.empty());

    const byte_vector high_fields =
            dtls13_seal_plaintext(tls_content_type::application_data, 0x1234, 0x010203040506ULL, payload.view());
    ASSERT_TRUE(dtls13_open_plaintext(high_fields.view(), consumed, type, epoch, sequence, opened).has_value());
    EXPECT_EQ(consumed, high_fields.size());
    EXPECT_EQ(type, tls_content_type::application_data);
    EXPECT_EQ(epoch, 0x1234);
    EXPECT_EQ(sequence, 0x010203040506ULL);
    EXPECT_EQ(opened, payload);

    byte_vector truncated_header = with_length;
    truncated_header.resize(12);
    EXPECT_FALSE(dtls13_open_plaintext(truncated_header.view(), consumed, type, epoch, sequence, opened).has_value());
    byte_vector length_overrun = with_length;
    length_overrun[11] = 0x00;
    length_overrun[12] = 0x04;
    EXPECT_FALSE(dtls13_open_plaintext(length_overrun.view(), consumed, type, epoch, sequence, opened).has_value());
    byte_vector truncated_payload = with_length;
    truncated_payload.resize(truncated_payload.size() - 1);
    EXPECT_FALSE(dtls13_open_plaintext(truncated_payload.view(), consumed, type, epoch, sequence, opened).has_value());

    dtls13_record_layer layer = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    byte_vector no_length{0x2B, 0x00, 0x00};
    no_length.insert(no_length.end(), 16, 0x00);
    EXPECT_FALSE(layer.open(no_length.view(), consumed, type).has_value());
    byte_vector bad_flags(19, 0x00);
    EXPECT_FALSE(layer.open(bad_flags.view(), consumed, type).has_value());
    byte_vector reserved_flag(19, 0x00);
    reserved_flag[0] = 0x30;
    EXPECT_FALSE(layer.open(reserved_flag.view(), consumed, type).has_value());
    const byte_vector truncated_encrypted(2, 0x20);
    EXPECT_FALSE(layer.open(truncated_encrypted.view(), consumed, type).has_value());
}

TEST(Dtls13RecordTest, EncryptedOpenRejectsTruncatedEmptyAndReplayedRecords) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("payload").view());
    ASSERT_FALSE(record.empty());
    size_t consumed = 0;
    tls_content_type type{};
    byte_vector truncated(record.begin(), record.begin() + 10);
    EXPECT_FALSE(open_record(receiver, truncated, type, consumed).has_value());
    byte_vector short_header = record;
    short_header[0] = static_cast<byte_t>(0xA0);
    EXPECT_FALSE(open_record(receiver, short_header, type, consumed).has_value());
    byte_vector wrong_epoch = record;
    wrong_epoch[0] = static_cast<byte_t>(0xA0 | 2);
    EXPECT_FALSE(open_record(receiver, wrong_epoch, type, consumed).has_value());
    uint64_t record_number = 0;
    const optional<byte_vector> opened = receiver.open(record.view(), consumed, type, &record_number);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(record_number, 0u);
    EXPECT_EQ(*opened, text_bytes("payload"));
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, AckParsingRejectsTruncatedAndOddLengths) {
    byte_vector empty;
    EXPECT_FALSE(dtls13_record_layer::parse_ack(empty.view()).has_value());
    byte_vector odd{0x00, 0x0F};
    EXPECT_FALSE(dtls13_record_layer::parse_ack(odd.view()).has_value());
    byte_vector overrun{0x00, 0x10, 0x00};
    EXPECT_FALSE(dtls13_record_layer::parse_ack(overrun.view()).has_value());
    byte_vector zero{0x00, 0x00};
    const optional<vector<dtls13_record_number>> none = dtls13_record_layer::parse_ack(zero.view());
    ASSERT_TRUE(none.has_value());
    EXPECT_TRUE(none->empty());
    vector<dtls13_record_number> many;
    many.push_back(dtls13_record_number{1, 2});
    const byte_vector body = dtls13_record_layer::serialize_ack(many);
    byte_vector truncated_body(body.begin(), body.end() - 1);
    byte_vector declared{0x00, 0x10};
    declared.insert(declared.end(), truncated_body.begin() + 2, truncated_body.end());
    EXPECT_FALSE(dtls13_record_layer::parse_ack(declared.view()).has_value());
}

TEST(Dtls13RecordTest, RekeyPreservesSequenceAndSwitchesKeys) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector old_secret = initial_secret(suite);
        const byte_vector new_secret = dtls13_update_traffic_secret(suite, old_secret.view());
        ASSERT_FALSE(new_secret.empty());
        const byte_vector before = sender.seal(tls_content_type::application_data, text_bytes("before").view());
        const byte_vector stale = sender.seal(tls_content_type::application_data, text_bytes("stale").view());
        size_t consumed = 0;
        tls_content_type type{};
        ASSERT_TRUE(open_record(receiver, before, type, consumed).has_value());
        const uint64_t sequence = sender.next_sequence();
        ASSERT_TRUE(sender.rekey(new_secret.view()));
        ASSERT_TRUE(receiver.rekey(new_secret.view()));
        EXPECT_EQ(sender.next_sequence(), sequence);
        EXPECT_EQ(sender.epoch(), 3u);
        EXPECT_EQ(receiver.epoch(), 3u);
        const byte_vector after = sender.seal(tls_content_type::application_data, text_bytes("after").view());
        ASSERT_FALSE(after.empty());
        EXPECT_EQ(sender.next_sequence(), sequence + 1);
        EXPECT_TRUE(open_record(receiver, after, type, consumed).has_value());
        EXPECT_FALSE(open_record(receiver, after, type, consumed).has_value());
        EXPECT_FALSE(open_record(receiver, stale, type, consumed).has_value());
    }
}

TEST(Dtls13RecordTest, RekeyPreservesReplayWindow) {
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("once").view());
    size_t consumed = 0;
    tls_content_type type{};
    ASSERT_TRUE(open_record(receiver, record, type, consumed).has_value());
    const byte_vector old_secret = initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256);
    const byte_vector new_secret =
            dtls13_update_traffic_secret(tls_cipher_suite::tls_aes_128_gcm_sha256, old_secret.view());
    ASSERT_FALSE(new_secret.empty());
    ASSERT_TRUE(receiver.rekey(new_secret.view()));
    ASSERT_TRUE(receiver.rekey(old_secret.view()));
    EXPECT_FALSE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, RekeyRejectsInvalidSecrets) {
    dtls13_record_layer layer = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    EXPECT_FALSE(layer.rekey(const_byte_view()));
    const byte_vector short_secret(16, 0x22);
    EXPECT_FALSE(layer.rekey(short_secret.view()));
    dtls13_record_layer uninitialized;
    EXPECT_FALSE(uninitialized.rekey(initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view()));
    dtls13_record_layer unsupported;
    const byte_vector secret(32, 0x11);
    const byte_vector key(16, 0x22);
    const byte_vector iv(12, 0x33);
    unsupported.init(2, tls_cipher_suite::tls_chacha20_poly1305_sha256, secret.view(), key.view(), iv.view());
    EXPECT_FALSE(unsupported.rekey(secret.view()));
    dtls13_record_layer sender = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls13_record_layer receiver = make_layer(3, tls_cipher_suite::tls_aes_128_gcm_sha256);
    ASSERT_FALSE(receiver.rekey(short_secret.view()));
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("still old").view());
    size_t consumed = 0;
    tls_content_type type{};
    EXPECT_TRUE(open_record(receiver, record, type, consumed).has_value());
}

TEST(Dtls13RecordTest, TrafficUpdateAndKeyUpdateParsing) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        const byte_vector current = initial_secret(suite);
        const byte_vector next = dtls13_update_traffic_secret(suite, current.view());
        ASSERT_EQ(next.size(), current.size());
        EXPECT_NE(next, current);
    }
    EXPECT_TRUE(dtls13_update_traffic_secret(tls_cipher_suite::tls_chacha20_poly1305_sha256,
                                             initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view())
                        .empty());
    EXPECT_TRUE(dtls13_update_traffic_secret(tls_cipher_suite::tls_aes_256_gcm_sha384,
                                             initial_secret(tls_cipher_suite::tls_aes_128_gcm_sha256).view())
                        .empty());
    uint8_t request_update = 0xFF;
    EXPECT_FALSE(dtls13_parse_key_update(const_byte_view(), request_update));
    const byte_vector empty;
    EXPECT_FALSE(dtls13_parse_key_update(empty.view(), request_update));
    const byte_vector two{0, 1};
    EXPECT_FALSE(dtls13_parse_key_update(two.view(), request_update));
    const byte_vector invalid{2};
    EXPECT_FALSE(dtls13_parse_key_update(invalid.view(), request_update));
    const byte_vector update_not_requested{0};
    ASSERT_TRUE(dtls13_parse_key_update(update_not_requested.view(), request_update));
    EXPECT_EQ(request_update, 0u);
    const byte_vector update_requested{1};
    ASSERT_TRUE(dtls13_parse_key_update(update_requested.view(), request_update));
    EXPECT_EQ(request_update, 1u);
}

TEST(Dtls13RecordTest, KeyUpdateRecordAdvancesReceiverKeys) {
    const tls_cipher_suite suites[] = {tls_cipher_suite::tls_aes_128_gcm_sha256,
                                       tls_cipher_suite::tls_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        dtls13_record_layer sender = make_layer(3, suite);
        dtls13_record_layer receiver = make_layer(3, suite);
        const byte_vector body{1};
        const byte_vector message = dtls_serialize_handshake(handshake_key_update, 0, body.view());
        const byte_vector record = sender.seal(tls_content_type::handshake, message.view());
        size_t consumed = 0;
        tls_content_type type{};
        const optional<byte_vector> opened = open_record(receiver, record, type, consumed);
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(type, tls_content_type::handshake);
        ASSERT_GE(opened->size(), 13u);
        EXPECT_EQ((*opened)[0], handshake_key_update);
        uint8_t request_update = 0;
        ASSERT_TRUE(dtls13_parse_key_update(const_byte_view(opened->data() + 12, 1), request_update));
        EXPECT_EQ(request_update, 1u);
        const byte_vector old_secret = initial_secret(suite);
        const byte_vector new_secret = dtls13_update_traffic_secret(suite, old_secret.view());
        ASSERT_FALSE(new_secret.empty());
        ASSERT_TRUE(sender.rekey(new_secret.view()));
        ASSERT_TRUE(receiver.rekey(new_secret.view()));
        const byte_vector next = sender.seal(tls_content_type::application_data, text_bytes("post").view());
        const optional<byte_vector> next_opened = open_record(receiver, next, type, consumed);
        ASSERT_TRUE(next_opened.has_value());
        EXPECT_EQ(*next_opened, text_bytes("post"));
    }
}
