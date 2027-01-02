#include "../../../../src/network/ssl/dtls_record.hpp"
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::text_bytes;
using namespace neforce::inner;

namespace {
    dtls_traffic_keys make_keys(const tls_cipher_suite suite) {
        const tls_cipher_traits traits = cipher_traits(suite);
        dtls_traffic_keys keys;
        keys.suite = suite;
        keys.key.assign(traits.key_length, 0x11);
        keys.iv.assign(4, 0x22);
        return keys;
    }

    optional<byte_vector> open_datagram(dtls_record_layer& layer, const byte_vector& datagram, tls_content_type& type) {
        const optional<dtls_record_header> header = dtls_parse_record_header(datagram.view());
        if (!header || datagram.size() < dtls_record_header_size + header->length) {
            return none;
        }
        return layer.open(*header, const_byte_view(datagram.data() + dtls_record_header_size, header->length), type);
    }
} // namespace


TEST(DtlsRecordTest, HeaderRoundTrip) {
    dtls_record_header header;
    header.type = tls_content_type::handshake;
    header.version = dtls12_version;
    header.epoch = 1;
    header.sequence = 0x0000A1B2C3D4ULL;
    header.length = 300;
    const byte_vector encoded = dtls_build_record_header(header);
    ASSERT_EQ(encoded.size(), dtls_record_header_size);
    EXPECT_EQ(encoded[0], static_cast<byte_t>(tls_content_type::handshake));
    const optional<dtls_record_header> parsed = dtls_parse_record_header(encoded.view());
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->type, header.type);
    EXPECT_EQ(parsed->version, header.version);
    EXPECT_EQ(parsed->epoch, header.epoch);
    EXPECT_EQ(parsed->sequence, header.sequence);
    EXPECT_EQ(parsed->length, header.length);
}

TEST(DtlsRecordTest, ShortHeaderIsRejected) {
    const byte_vector encoded(12, 0x00);
    EXPECT_FALSE(dtls_parse_record_header(encoded.view()).has_value());
}

TEST(DtlsRecordTest, PlaintextEpochZeroRoundTrip) {
    dtls_record_layer sender;
    sender.init_plaintext(0);
    dtls_record_layer receiver;
    receiver.init_plaintext(0);
    const byte_vector payload = text_bytes("dtls plaintext handshake");
    const byte_vector record = sender.seal(tls_content_type::handshake, payload.view());
    ASSERT_FALSE(record.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    const optional<dtls_record_header> header = dtls_parse_record_header(record.view());
    ASSERT_TRUE(header.has_value());
    EXPECT_EQ(header->epoch, 0u);
    EXPECT_EQ(header->length, payload.size());
    EXPECT_EQ(record.size(), dtls_record_header_size + payload.size());
    tls_content_type type{};
    const optional<byte_vector> opened = open_datagram(receiver, record, type);
    ASSERT_TRUE(opened.has_value());
    EXPECT_EQ(type, tls_content_type::handshake);
    EXPECT_EQ(*opened, payload);
}

TEST(DtlsRecordTest, AeadEpochOneRoundTripAllAesGcmSuites) {
    const tls_cipher_suite suites[] = {
            tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256, tls_cipher_suite::tls_ecdhe_rsa_aes_256_gcm_sha384,
            tls_cipher_suite::tls_ecdhe_ecdsa_aes_128_gcm_sha256, tls_cipher_suite::tls_ecdhe_ecdsa_aes_256_gcm_sha384};
    for (const tls_cipher_suite suite: suites) {
        const dtls_traffic_keys keys = make_keys(suite);
        dtls_record_layer sender;
        sender.init(1, keys);
        dtls_record_layer receiver;
        receiver.init(1, keys);
        const byte_vector payload = text_bytes("dtls aead payload");
        const byte_vector record = sender.seal(tls_content_type::application_data, payload.view());
        ASSERT_FALSE(record.empty());
        const optional<dtls_record_header> header = dtls_parse_record_header(record.view());
        ASSERT_TRUE(header.has_value());
        EXPECT_EQ(header->epoch, 1u);
        EXPECT_EQ(header->length, 8 + payload.size() + 16);
        tls_content_type type{};
        const optional<byte_vector> opened = open_datagram(receiver, record, type);
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ(type, tls_content_type::application_data);
        EXPECT_EQ(*opened, payload);
    }
}

TEST(DtlsRecordTest, ExplicitNonceCarriesEpochAndSequence) {
    const dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, keys);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("x").view());
    ASSERT_GE(record.size(), dtls_record_header_size + 8);
    EXPECT_EQ(record[dtls_record_header_size + 0], 0x00);
    EXPECT_EQ(record[dtls_record_header_size + 1], 0x01);
    for (size_t index = 2; index < 8; ++index) {
        EXPECT_EQ(record[dtls_record_header_size + index], 0x00);
    }
}

TEST(DtlsRecordTest, TamperedAeadRecordIsRejected) {
    const dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, keys);
    dtls_record_layer receiver;
    receiver.init(1, keys);
    byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("secret").view());
    ASSERT_FALSE(record.empty());
    record[record.size() - 3] = static_cast<byte_t>(record[record.size() - 3] ^ 0x5AU);
    tls_content_type type{};
    EXPECT_FALSE(open_datagram(receiver, record, type).has_value());
}

TEST(DtlsRecordTest, ReplayedRecordIsRejected) {
    const dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, keys);
    dtls_record_layer receiver;
    receiver.init(1, keys);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("once").view());
    tls_content_type type{};
    EXPECT_TRUE(open_datagram(receiver, record, type).has_value());
    EXPECT_FALSE(open_datagram(receiver, record, type).has_value());
}

TEST(DtlsRecordTest, OutOfOrderRecordsWithinWindowAreAccepted) {
    const dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, keys);
    dtls_record_layer receiver;
    receiver.init(1, keys);
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("first").view());
    const byte_vector second = sender.seal(tls_content_type::application_data, text_bytes("second").view());
    tls_content_type type{};
    EXPECT_TRUE(open_datagram(receiver, second, type).has_value());
    EXPECT_TRUE(open_datagram(receiver, first, type).has_value());
}

TEST(DtlsRecordTest, ReplayWindowSlidesOverTwoHundredFiftySixRecords) {
    dtls_replay_window window;
    window.reset();
    EXPECT_TRUE(window.accepts(5));
    EXPECT_FALSE(window.accepts(5));
    EXPECT_TRUE(window.accepts(7));
    EXPECT_TRUE(window.accepts(6));
    EXPECT_TRUE(window.accepts(3));
    EXPECT_FALSE(window.accepts(7));
    window.reset();
    EXPECT_TRUE(window.accepts(100));
    EXPECT_TRUE(window.accepts(40));
    EXPECT_TRUE(window.accepts(36));
    EXPECT_TRUE(window.accepts(37));
    EXPECT_FALSE(window.is_fresh(100));
}

TEST(DtlsRecordTest, ReplayWindowCoversFullTwoHundredFiftySixRecordWindow) {
    EXPECT_GE(dtls_replay_window_size, static_cast<size_t>(256));
    dtls_replay_window window;
    window.reset();
    const uint64_t highest = 4096;
    EXPECT_TRUE(window.accepts(highest));
    for (size_t distance = 1; distance < dtls_replay_window_size; ++distance) {
        const uint64_t sequence = highest - static_cast<uint64_t>(distance);
        EXPECT_TRUE(window.is_fresh(sequence)) << distance;
        EXPECT_TRUE(window.accepts(sequence)) << distance;
        EXPECT_FALSE(window.accepts(sequence)) << distance;
    }
    EXPECT_FALSE(window.is_fresh(highest));
    EXPECT_FALSE(window.accepts(highest));
    const uint64_t expired = highest - dtls_replay_window_size.bytes();
    EXPECT_FALSE(window.is_fresh(expired));
    EXPECT_FALSE(window.accepts(expired));
}

TEST(DtlsRecordTest, ReplayWindowAcceptsRecord255BelowHighest) {
    dtls_replay_window window;
    window.reset();
    EXPECT_TRUE(window.accepts(500));
    EXPECT_TRUE(window.accepts(500 - 255));
    EXPECT_FALSE(window.accepts(500 - 255));
    EXPECT_FALSE(window.accepts(500 - 256));
    EXPECT_FALSE(window.is_fresh(500 - 256));
}

TEST(DtlsRecordTest, ReplayWindowAdvancesOnNonMonotonicSequences) {
    dtls_replay_window window;
    window.reset();
    EXPECT_TRUE(window.accepts(100));
    EXPECT_TRUE(window.accepts(50));
    EXPECT_TRUE(window.accepts(90));
    EXPECT_FALSE(window.accepts(50));
    EXPECT_FALSE(window.accepts(90));
    EXPECT_FALSE(window.accepts(100));
    EXPECT_TRUE(window.accepts(500));
    EXPECT_FALSE(window.accepts(100));
    EXPECT_FALSE(window.accepts(90));
    EXPECT_TRUE(window.accepts(500 - 255));
    EXPECT_FALSE(window.accepts(500 - 256));
    EXPECT_FALSE(window.accepts(500 - 255));
}

TEST(DtlsRecordTest, ReplayWindowHandlesSequenceWrapNearUint64Max) {
    constexpr uint64_t max_sequence = 0xFFFFFFFFFFFFFFFFULL;
    dtls_replay_window window;
    window.reset();
    EXPECT_TRUE(window.accepts(max_sequence));
    EXPECT_TRUE(window.accepts(0));
    EXPECT_TRUE(window.accepts(1));
    EXPECT_FALSE(window.accepts(0));
    EXPECT_FALSE(window.accepts(max_sequence));
    EXPECT_TRUE(window.accepts(max_sequence - 253));
    EXPECT_FALSE(window.accepts(max_sequence - 254));
    EXPECT_FALSE(window.is_fresh(max_sequence - 254));

    window.reset();
    EXPECT_TRUE(window.accepts(max_sequence - 10));
    EXPECT_TRUE(window.accepts(max_sequence - 5));
    EXPECT_TRUE(window.accepts(2));
    EXPECT_FALSE(window.accepts(max_sequence - 5));
    EXPECT_FALSE(window.accepts(max_sequence - 10));
    EXPECT_TRUE(window.accepts(max_sequence - 252));
    EXPECT_FALSE(window.accepts(max_sequence - 253));
    EXPECT_FALSE(window.is_fresh(max_sequence - 253));
}

TEST(DtlsRecordTest, ReplayWindowTreatsHalfRangeJumpAsOld) {
    dtls_replay_window window;
    window.reset();
    ASSERT_TRUE(window.accepts(0));
    const uint64_t half_range = uint64_t{1} << 63;
    EXPECT_FALSE(window.is_fresh(half_range));
    EXPECT_FALSE(window.accepts(half_range));
}

TEST(DtlsReassemblerTest, ReordersFragmentsAndReassemblesMessage) {
    byte_vector body;
    for (size_t index = 0; index < 100; ++index) {
        body.push_back(static_cast<byte_t>(index));
    }
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector tail = dtls_serialize_fragment(1, 0, body.view(), 40, 60);
    const byte_vector head = dtls_serialize_fragment(1, 0, body.view(), 0, 40);
    EXPECT_EQ(reassembler.feed(tail.view()), dtls_handshake_reassembler::feed_result::accepted);
    EXPECT_FALSE(reassembler.next().has_value());
    EXPECT_EQ(reassembler.feed(head.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> message = reassembler.next();
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(message->type, 1);
    EXPECT_EQ(message->sequence, 0);
    EXPECT_EQ(message->body, body);
    EXPECT_EQ(reassembler.next_sequence(), 1);
}

TEST(DtlsReassemblerTest, DuplicateMessageIsReported) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector body = text_bytes("certificate");
    const byte_vector message = dtls_serialize_handshake(11, 0, body.view());
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> delivered = reassembler.next();
    ASSERT_TRUE(delivered.has_value());
    EXPECT_EQ(delivered->sequence, 0);
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::duplicate);
}

TEST(DtlsReassemblerTest, ZeroLengthMessageIsDeliveredImmediately) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector message = dtls_serialize_handshake(14, 0, const_byte_view());
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> delivered = reassembler.next();
    ASSERT_TRUE(delivered.has_value());
    EXPECT_EQ(delivered->type, 14);
    EXPECT_TRUE(delivered->body.empty());
}

TEST(DtlsReassemblerTest, OutOfOrderMessagesAreDeliveredInSequence) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector second = dtls_serialize_handshake(2, 1, text_bytes("second").view());
    const byte_vector first = dtls_serialize_handshake(2, 0, text_bytes("first").view());
    EXPECT_EQ(reassembler.feed(second.view()), dtls_handshake_reassembler::feed_result::accepted);
    EXPECT_FALSE(reassembler.next().has_value());
    EXPECT_EQ(reassembler.feed(first.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> first_message = reassembler.next();
    ASSERT_TRUE(first_message.has_value());
    EXPECT_EQ(first_message->sequence, 0);
    const optional<dtls_handshake_message> second_message = reassembler.next();
    ASSERT_TRUE(second_message.has_value());
    EXPECT_EQ(second_message->sequence, 1);
}

TEST(DtlsReassemblerTest, MalformedFragmentIsRejected) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    byte_vector message = dtls_serialize_fragment(11, 0, text_bytes("body").view(), 0, 4);
    message[9] = 0;
    message[10] = 0;
    message[11] = 90;
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::invalid);
}

TEST(DtlsRecordTest, LayerResetRestoresSequenceAndReplayWindow) {
    dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, keys);
    const byte_vector first = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    ASSERT_FALSE(first.empty());
    EXPECT_EQ(sender.next_sequence(), 1u);
    sender.reset();
    EXPECT_EQ(sender.next_sequence(), 0u);
    const byte_vector again = sender.seal(tls_content_type::application_data, text_bytes("reset").view());
    ASSERT_FALSE(again.empty());
    const optional<dtls_record_header> header = dtls_parse_record_header(again.view());
    ASSERT_TRUE(header.has_value());
    EXPECT_EQ(header->sequence, 0u);
    dtls_record_layer receiver;
    receiver.init(1, keys);
    tls_content_type type{};
    EXPECT_TRUE(open_datagram(receiver, first, type).has_value());
    receiver.reset();
    EXPECT_TRUE(open_datagram(receiver, first, type).has_value());
}

TEST(DtlsRecordTest, SealRejectsMalformedKeyMaterial) {
    dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    keys.iv.assign(3, 0x22);
    dtls_record_layer bad_iv;
    bad_iv.init(1, keys);
    EXPECT_TRUE(bad_iv.seal(tls_content_type::application_data, text_bytes("x").view()).empty());

    dtls_traffic_keys short_key = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    short_key.key.assign(8, 0x11);
    dtls_record_layer bad_key;
    bad_key.init(1, short_key);
    EXPECT_TRUE(bad_key.seal(tls_content_type::application_data, text_bytes("x").view()).empty());

    dtls_traffic_keys wrong_suite = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls_record_layer non_dtls;
    non_dtls.init(1, wrong_suite);
    EXPECT_TRUE(non_dtls.seal(tls_content_type::application_data, text_bytes("x").view()).empty());

    dtls_traffic_keys good = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer sender;
    sender.init(1, good);
    const byte_vector record = sender.seal(tls_content_type::application_data, text_bytes("payload").view());
    const optional<dtls_record_header> header = dtls_parse_record_header(record.view());
    ASSERT_TRUE(header.has_value());
    const_byte_view body(record.data() + dtls_record_header_size, record.size() - dtls_record_header_size);
    tls_content_type type{};
    dtls_record_layer wrong_epoch;
    wrong_epoch.init(2, good);
    EXPECT_FALSE(wrong_epoch.open(*header, body, type).has_value());
    dtls_record_layer bad_iv_open;
    bad_iv_open.init(1, short_key);
    EXPECT_FALSE(bad_iv_open.open(*header, body, type).has_value());
    EXPECT_FALSE(bad_iv_open.open(*header, const_byte_view(body.data(), 10), type).has_value());
    dtls_record_header mismatched = *header;
    mismatched.length = static_cast<uint16_t>(mismatched.length + 1);
    EXPECT_FALSE(bad_iv_open.open(mismatched, body, type).has_value());

    dtls_record_layer plain;
    plain.init_plaintext(0);
    const byte_vector plain_record = plain.seal(tls_content_type::handshake, text_bytes("abc").view());
    const optional<dtls_record_header> plain_header = dtls_parse_record_header(plain_record.view());
    ASSERT_TRUE(plain_header.has_value());
    dtls_record_header plain_wrong = *plain_header;
    plain_wrong.length = 2;
    EXPECT_FALSE(plain.open(plain_wrong, text_bytes("abc").view(), type).has_value());
    EXPECT_FALSE(plain.open(plain_wrong, text_bytes("abc").view(), type).has_value());
    EXPECT_TRUE(plain.open(*plain_header, text_bytes("abc").view(), type).has_value());
    EXPECT_EQ(type, tls_content_type::handshake);
}

TEST(DtlsRecordTest, SerializeFragmentRejectsOutOfBoundsRanges) {
    const byte_vector body = text_bytes("fragment");
    EXPECT_TRUE(dtls_serialize_fragment(1, 0, body.view(), body.size() + 1, 1).empty());
    EXPECT_TRUE(dtls_serialize_fragment(1, 0, body.view(), 4, body.size()).empty());
    const byte_vector fragment = dtls_serialize_fragment(1, 0, body.view(), 3, 2);
    ASSERT_EQ(fragment.size(), 12u + 2u);
    EXPECT_EQ(fragment[12], 'g');
    EXPECT_EQ(fragment[13], 'm');
}

TEST(DtlsReassemblerTest, RejectsShortConflictingAndOversizedFragments) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    EXPECT_EQ(reassembler.feed(const_byte_view()), dtls_handshake_reassembler::feed_result::invalid);
    const byte_vector short_message(11, 0x00);
    EXPECT_EQ(reassembler.feed(short_message.view()), dtls_handshake_reassembler::feed_result::invalid);

    byte_vector first = dtls_serialize_fragment(11, 0, text_bytes("abcd").view(), 0, 2);
    EXPECT_EQ(reassembler.feed(first.view()), dtls_handshake_reassembler::feed_result::accepted);
    byte_vector conflicting = first;
    conflicting[0] = 12;
    EXPECT_EQ(reassembler.feed(conflicting.view()), dtls_handshake_reassembler::feed_result::invalid);

    byte_vector wrong_length = dtls_serialize_fragment(11, 0, text_bytes("abcde").view(), 2, 2);
    wrong_length[1] = 0;
    wrong_length[2] = 0;
    wrong_length[3] = 6;
    EXPECT_EQ(reassembler.feed(wrong_length.view()), dtls_handshake_reassembler::feed_result::invalid);

    byte_vector bad_type = dtls_serialize_handshake(25, 0, text_bytes("x").view());
    EXPECT_EQ(reassembler.feed(bad_type.view()), dtls_handshake_reassembler::feed_result::invalid);
    byte_vector hello_request_with_body = dtls_serialize_handshake(0, 0, text_bytes("x").view());
    EXPECT_EQ(reassembler.feed(hello_request_with_body.view()), dtls_handshake_reassembler::feed_result::invalid);
    EXPECT_EQ(reassembler.next_sequence(), 0u);
    EXPECT_FALSE(reassembler.next().has_value());
}

TEST(DtlsReassemblerTest, BoundsEntryCountAndBufferedBytes) {
    const byte_vector body = text_bytes("reassembly body");
    dtls_handshake_reassembler entries;
    entries.reset();
    for (uint16_t sequence = 1; sequence <= dtls_max_reassembly_messages; ++sequence) {
        const byte_vector message = dtls_serialize_handshake(11, sequence, body.view());
        EXPECT_EQ(entries.feed(message.view()), dtls_handshake_reassembler::feed_result::accepted);
    }
    const byte_vector overflow = dtls_serialize_handshake(11, dtls_max_reassembly_messages + 1, body.view());
    EXPECT_EQ(entries.feed(overflow.view()), dtls_handshake_reassembler::feed_result::invalid);
    EXPECT_GT(entries.buffered_bytes(), 0u);
    entries.discard_out_of_order();
    EXPECT_EQ(entries.buffered_bytes(), 0u);
    EXPECT_EQ(entries.feed(overflow.view()), dtls_handshake_reassembler::feed_result::accepted);

    dtls_handshake_reassembler bytes;
    bytes.reset();
    const byte_vector huge = dtls_serialize_handshake(11, 1, byte_vector(600000, 0x41).view());
    EXPECT_EQ(bytes.feed(huge.view()), dtls_handshake_reassembler::feed_result::invalid);
    EXPECT_EQ(bytes.buffered_bytes(), 0u);
}

TEST(DtlsReassemblerTest, AcceptsKeyUpdateHandshakeTypeAtUpperBoundary) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector key_update = dtls_serialize_handshake(24, 0, text_bytes("x").view());
    EXPECT_EQ(reassembler.feed(key_update.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> message = reassembler.next();
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(message->type, 24);
}

TEST(DtlsRecordTest, ReplayWindowClearsAfterLargeJump) {
    dtls_replay_window window;
    window.reset();
    EXPECT_TRUE(window.accepts(10));
    EXPECT_TRUE(window.accepts(300));
    EXPECT_FALSE(window.is_fresh(10));
    EXPECT_FALSE(window.accepts(10));
    EXPECT_TRUE(window.accepts(299));
    EXPECT_FALSE(window.accepts(299));
    EXPECT_FALSE(window.is_fresh(44));
    window.reset();
    EXPECT_TRUE(window.accepts(1));
    EXPECT_TRUE(window.accepts(1 + 256));
    EXPECT_FALSE(window.is_fresh(1));
}

TEST(DtlsRecordTest, RecordLayerRejectsMalformedSecureRecords) {
    const dtls_traffic_keys keys = make_keys(tls_cipher_suite::tls_ecdhe_rsa_aes_128_gcm_sha256);
    dtls_record_layer secure;
    secure.init(1, keys);
    EXPECT_EQ(secure.record_overhead(), 24u);
    EXPECT_EQ(secure.epoch(), 1u);
    EXPECT_TRUE(secure.secure());
    dtls_record_layer plain;
    plain.init_plaintext(0);
    EXPECT_EQ(plain.record_overhead(), 0u);
    EXPECT_EQ(plain.epoch(), 0u);
    EXPECT_FALSE(plain.secure());

    dtls_record_header header;
    header.type = tls_content_type::application_data;
    header.version = dtls12_version;
    header.epoch = 1;
    header.sequence = 0;
    header.length = 10;
    tls_content_type type{};
    const byte_vector tiny(10, 0x5A);
    EXPECT_FALSE(secure.open(header, tiny.view(), type).has_value());

    byte_vector oversized(16385 + 24, 0);
    header.length = static_cast<uint16_t>(oversized.size());
    EXPECT_FALSE(secure.open(header, oversized.view(), type).has_value());

    dtls_traffic_keys tls13_keys = make_keys(tls_cipher_suite::tls_aes_128_gcm_sha256);
    dtls_record_layer non_dtls;
    non_dtls.init(1, tls13_keys);
    header.length = 10;
    EXPECT_FALSE(non_dtls.open(header, tiny.view(), type).has_value());
    dtls_traffic_keys short_iv = keys;
    short_iv.iv.assign(3, 0x22);
    dtls_record_layer bad_iv;
    bad_iv.init(1, short_iv);
    EXPECT_FALSE(bad_iv.open(header, tiny.view(), type).has_value());
    dtls_traffic_keys short_key = keys;
    short_key.key.assign(8, 0x11);
    dtls_record_layer bad_key;
    bad_key.init(1, short_key);
    EXPECT_FALSE(bad_key.open(header, tiny.view(), type).has_value());
}

TEST(DtlsReassemblerTest, RejectsOversizedDeclaredMessageLength) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    byte_vector message = dtls_serialize_handshake(11, 0, text_bytes("x").view());
    ASSERT_EQ(message.size(), 13u);
    message[1] = 0x01;
    message[2] = 0x00;
    message[3] = 0x00;
    EXPECT_EQ(reassembler.feed(message.view()), dtls_handshake_reassembler::feed_result::invalid);
    EXPECT_FALSE(reassembler.next().has_value());
    EXPECT_EQ(reassembler.next_sequence(), 0u);
}

TEST(DtlsReassemblerTest, AcceptsOverlappingFragments) {
    dtls_handshake_reassembler reassembler;
    reassembler.reset();
    const byte_vector body = text_bytes("overlap");
    const byte_vector head = dtls_serialize_fragment(11, 0, body.view(), 0, 4);
    const byte_vector middle = dtls_serialize_fragment(11, 0, body.view(), 2, 4);
    const byte_vector tail = dtls_serialize_fragment(11, 0, body.view(), 5, 2);
    EXPECT_EQ(reassembler.feed(head.view()), dtls_handshake_reassembler::feed_result::accepted);
    EXPECT_FALSE(reassembler.next().has_value());
    EXPECT_EQ(reassembler.feed(middle.view()), dtls_handshake_reassembler::feed_result::accepted);
    EXPECT_EQ(reassembler.feed(tail.view()), dtls_handshake_reassembler::feed_result::accepted);
    const optional<dtls_handshake_message> message = reassembler.next();
    ASSERT_TRUE(message.has_value());
    EXPECT_EQ(message->type, 11);
    EXPECT_EQ(message->body, body);
    EXPECT_FALSE(reassembler.next().has_value());
}
