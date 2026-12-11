#include "../../../../src/network/ssl/dtls_record.hpp"
#include <gtest/gtest.h>
using namespace neforce;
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

    byte_vector text_bytes(const string_view text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text.data()),
                           reinterpret_cast<const byte_t*>(text.data()) + text.size());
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

TEST(DtlsRecordTest, ReplayWindowSlidesOverSixtyFourRecords) {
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
    EXPECT_FALSE(window.accepts(36));
    EXPECT_TRUE(window.accepts(37));
    EXPECT_FALSE(window.is_fresh(100));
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
