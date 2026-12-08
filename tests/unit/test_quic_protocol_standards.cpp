#include <initializer_list>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

#define QUIC_EXPECT_THROW(statement, exception_type) EXPECT_THROW(static_cast<void>(statement), exception_type)

namespace {
    byte_vector to_bytes(const string_view text) {
        byte_vector result;
        result.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            result.push_back(static_cast<byte_t>(text[i]));
        }
        return result;
    }

    byte_vector bytes_of(std::initializer_list<byte_t> values) {
        byte_vector result;
        for (const byte_t value: values) {
            result.push_back(value);
        }
        return result;
    }

    byte_vector bytes_repeat(const byte_t value, const size_t count) {
        byte_vector result;
        result.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            result.push_back(value);
        }
        return result;
    }

    byte_vector concat(const byte_vector& lhs, const byte_vector& rhs) {
        byte_vector result = lhs;
        result.insert(result.end(), rhs.begin(), rhs.end());
        return result;
    }

    bool same_bytes(const byte_vector& lhs, const byte_vector& rhs) {
        if (lhs.size() != rhs.size()) {
            return false;
        }
        for (size_t i = 0; i < lhs.size(); ++i) {
            if (lhs[i] != rhs[i]) {
                return false;
            }
        }
        return true;
    }

    bool same_text(const string_view view, const char* text) {
        size_t length = 0;
        while (text[length] != '\0') {
            ++length;
        }
        if (view.size() != length) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            if (view[i] != text[i]) {
                return false;
            }
        }
        return true;
    }

    byte_vector make_tlv(const uint64_t id, const byte_vector& value) {
        byte_vector result = quic_varint_encode(id);
        const byte_vector length = quic_varint_encode(static_cast<uint64_t>(value.size()));
        result.insert(result.end(), length.begin(), length.end());
        result.insert(result.end(), value.begin(), value.end());
        return result;
    }

    byte_vector make_tlv_varint(const uint64_t id, const uint64_t value) {
        return make_tlv(id, quic_varint_encode(value));
    }

    quic_frame roundtrip_frame(const quic_frame& frame) {
        const byte_vector encoded = quic_encode_frame(frame);
        byte_cursor cursor(encoded.data(), encoded.size());
        quic_frame decoded = quic_decode_frame(cursor);
        EXPECT_TRUE(cursor.exhausted());
        return decoded;
    }

    void expect_decode_frame_throws(const byte_vector& bytes) {
        byte_cursor cursor(bytes.data(), bytes.size());
        QUIC_EXPECT_THROW(quic_decode_frame(cursor), quic_protocol_exception);
    }

    quic_frame decode_frame_bytes(const byte_vector& bytes) {
        byte_cursor cursor(bytes.data(), bytes.size());
        return quic_decode_frame(cursor);
    }
} // namespace


TEST(QuicVarint, EncodedSizesFollowRfcBoundaries) {
    EXPECT_EQ(quic_varint_encoded_size(0), 1u);
    EXPECT_EQ(quic_varint_encoded_size(63), 1u);
    EXPECT_EQ(quic_varint_encoded_size(64), 2u);
    EXPECT_EQ(quic_varint_encoded_size(16383), 2u);
    EXPECT_EQ(quic_varint_encoded_size(16384), 4u);
    EXPECT_EQ(quic_varint_encoded_size((1ULL << 30) - 1), 4u);
    EXPECT_EQ(quic_varint_encoded_size(1ULL << 30), 8u);
    EXPECT_EQ(quic_varint_encoded_size(quic_varint_max - 1), 8u);
    EXPECT_EQ(quic_varint_encoded_size(quic_varint_max), 8u);
}

TEST(QuicVarint, EncodesRfcVectors) {
    EXPECT_TRUE(same_bytes(quic_varint_encode(0), bytes_of({0x00})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(63), bytes_of({0x3F})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(64), bytes_of({0x40, 0x40})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(16383), bytes_of({0x7F, 0xFF})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(16384), bytes_of({0x80, 0x00, 0x40, 0x00})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(1ULL << 30), bytes_of({0xC0, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00})));
    EXPECT_TRUE(same_bytes(quic_varint_encode(quic_varint_max),
                           bytes_of({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF})));
}

TEST(QuicVarint, RoundtripBoundaryValues) {
    const uint64_t values[] = {
            0, 1, 63, 64, 16383, 16384, (1ULL << 30) - 1, 1ULL << 30, quic_varint_max - 1, quic_varint_max};
    for (const uint64_t value: values) {
        byte_vector encoded;
        quic_varint_encode(encoded, value);
        EXPECT_EQ(encoded.size(), quic_varint_encoded_size(value));

        byte_cursor cursor(encoded.data(), encoded.size());
        const auto decoded = quic_varint_decode(cursor);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(*decoded, value);
        EXPECT_TRUE(cursor.exhausted());

        size_t offset = 0;
        const auto view = const_byte_view(encoded.data(), encoded.size());
        const auto decoded_offset = quic_varint_decode(view, offset);
        ASSERT_TRUE(decoded_offset.has_value());
        EXPECT_EQ(*decoded_offset, value);
        EXPECT_EQ(offset, encoded.size());
    }
}

TEST(QuicVarint, DecodesNonMinimalEncoding) {
    const byte_vector encoded = bytes_of({0x40, 0x01});
    byte_cursor cursor(encoded.data(), encoded.size());
    const auto decoded = quic_varint_decode(cursor);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, 1u);
}

TEST(QuicVarint, RejectsOutOfRangeValues) {
    QUIC_EXPECT_THROW(quic_varint_encode(quic_varint_max + 1), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_varint_encode(UINT64_MAX), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_varint_encoded_size(quic_varint_max + 1), quic_protocol_exception);
}

TEST(QuicVarint, TruncatedInputReturnsNone) {
    {
        const byte_vector encoded = bytes_of({0x40});
        byte_cursor cursor(encoded.data(), encoded.size());
        EXPECT_FALSE(quic_varint_decode(cursor).has_value());
        EXPECT_EQ(cursor.consumed_bytes(), 0u);
    }
    {
        const byte_vector encoded = bytes_of({0x80, 0x00, 0x01});
        byte_cursor cursor(encoded.data(), encoded.size());
        EXPECT_FALSE(quic_varint_decode(cursor).has_value());
        EXPECT_EQ(cursor.consumed_bytes(), 0u);
    }
    {
        const byte_vector encoded = bytes_of({0xC0, 0x00, 0x00, 0x00, 0x00, 0x01});
        byte_cursor cursor(encoded.data(), encoded.size());
        EXPECT_FALSE(quic_varint_decode(cursor).has_value());
    }
    {
        const byte_vector encoded = bytes_of({0x40});
        size_t offset = 0;
        EXPECT_FALSE(quic_varint_decode(const_byte_view(encoded.data(), encoded.size()), offset).has_value());
        EXPECT_EQ(offset, 0u);
    }
}

TEST(QuicPacketNumber, LengthSelectionFollowsRfcAppendix) {
    EXPECT_EQ(quic_packet_number_length(0, none), 1u);
    EXPECT_EQ(quic_packet_number_length(127, none), 1u);
    EXPECT_EQ(quic_packet_number_length(128, none), 2u);
    EXPECT_EQ(quic_packet_number_length(32767, none), 2u);
    EXPECT_EQ(quic_packet_number_length(32768, none), 3u);
    EXPECT_EQ(quic_packet_number_length(8388607, none), 3u);
    EXPECT_EQ(quic_packet_number_length(8388608, none), 4u);

    EXPECT_EQ(quic_packet_number_length(100, 99), 1u);
    EXPECT_EQ(quic_packet_number_length(100, 0), 1u);
    EXPECT_EQ(quic_packet_number_length(228, 100), 1u);
    EXPECT_EQ(quic_packet_number_length(229, 100), 2u);
    EXPECT_EQ(quic_packet_number_length(32868, 100), 2u);
    EXPECT_EQ(quic_packet_number_length(32869, 100), 3u);
    EXPECT_EQ(quic_packet_number_length(8388708, 100), 3u);
    EXPECT_EQ(quic_packet_number_length(8388709, 100), 4u);

    QUIC_EXPECT_THROW(quic_packet_number_length(100, 101), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_packet_number_length(100, 100), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_packet_number_length(quic_varint_max + 1, none), quic_protocol_exception);
}

TEST(QuicPacketNumber, DecodesRfcExample) { EXPECT_EQ(quic_decode_packet_number(0xa82f30ea, 0x9b32, 2), 0xa82f9b32u); }

TEST(QuicPacketNumber, DecodesAroundWindowBounds) {
    EXPECT_EQ(quic_decode_packet_number(0xFE, 0x01, 1), 0x101u);
    EXPECT_EQ(quic_decode_packet_number(0x101, 0xFF, 1), 0xFFu);
    EXPECT_EQ(quic_decode_packet_number(0x00, 0x01, 1), 0x01u);
    EXPECT_EQ(quic_decode_packet_number(0x3FFFFFFFFFFFFFULL, 0x01, 2), 0x40000000000001ULL);
}

TEST(QuicPacketNumber, RejectsInvalidInput) {
    QUIC_EXPECT_THROW(quic_decode_packet_number(0, 0, 0), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_decode_packet_number(0, 0, 5), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_decode_packet_number(quic_varint_max + 1, 0, 1), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_decode_packet_number(0, 0x100, 1), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_encode_packet_number(0, 0), quic_protocol_exception);
    QUIC_EXPECT_THROW(quic_encode_packet_number(0, 5), quic_protocol_exception);
}

TEST(QuicPacketNumber, EncodesTruncatedBigEndian) {
    EXPECT_TRUE(same_bytes(quic_encode_packet_number(0x1234, 1), bytes_of({0x34})));
    EXPECT_TRUE(same_bytes(quic_encode_packet_number(0x1234, 2), bytes_of({0x12, 0x34})));
    EXPECT_TRUE(same_bytes(quic_encode_packet_number(0x1234, 4), bytes_of({0x00, 0x00, 0x12, 0x34})));
    byte_vector out = bytes_of({0xAA});
    quic_encode_packet_number(out, 0x1234, 2);
    EXPECT_TRUE(same_bytes(out, bytes_of({0xAA, 0x12, 0x34})));
}

TEST(QuicLongHeader, InitialRoundtrip) {
    quic_long_header header;
    header.type = quic_long_packet_type::initial;
    header.version = quic_version_1;
    header.destination_connection_id = bytes_of({1, 2, 3, 4});
    header.source_connection_id = bytes_of({5, 6, 7, 8});
    header.token = bytes_of({9, 10});
    header.packet_number_length = 3;
    header.packet_number = 0x010203;

    const byte_vector encoded = quic_encode_long_header(header, 5);
    EXPECT_EQ(encoded.size(), 22u);
    EXPECT_EQ(encoded[0], 0xC2);
    EXPECT_TRUE(same_bytes(quic_encode_long_header(header, 0),
                           bytes_of({0xC2, 0x00, 0x00, 0x00, 0x01, 0x04, 1,  2,    3,    4,    0x04,
                                     5,    6,    7,    8,    0x02, 9,    10, 0x03, 0x01, 0x02, 0x03})));

    byte_vector packet = encoded;
    const byte_vector payload = bytes_repeat(0xAA, 5);
    packet.insert(packet.end(), payload.begin(), payload.end());
    byte_cursor cursor(packet.data(), packet.size());
    const quic_long_header decoded = quic_decode_long_header(cursor);
    EXPECT_TRUE(decoded.type == quic_long_packet_type::initial);
    EXPECT_EQ(decoded.version, quic_version_1);
    EXPECT_TRUE(same_bytes(decoded.destination_connection_id, header.destination_connection_id));
    EXPECT_TRUE(same_bytes(decoded.source_connection_id, header.source_connection_id));
    EXPECT_TRUE(same_bytes(decoded.token, header.token));
    EXPECT_EQ(decoded.packet_number_length, 3u);
    EXPECT_EQ(decoded.packet_number, 0x010203u);
    EXPECT_EQ(decoded.length, 8u);
    EXPECT_TRUE(decoded.fixed_bit);
    EXPECT_EQ(decoded.reserved_bits, 0u);
    ASSERT_EQ(cursor.remaining(), 5u);
    EXPECT_TRUE(same_bytes(bytes_of({cursor.data()[cursor.consumed_bytes()]}), bytes_of({0xAA})));
}

TEST(QuicLongHeader, ZeroRttAndHandshakeRoundtrip) {
    const quic_long_packet_type types[] = {quic_long_packet_type::zero_rtt, quic_long_packet_type::handshake};
    for (const quic_long_packet_type type: types) {
        quic_long_header header;
        header.type = type;
        header.version = quic_version_1;
        header.destination_connection_id = bytes_of({0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17});
        header.source_connection_id = bytes_of({0x18, 0x19});
        header.packet_number_length = 2;
        header.packet_number = 0x3344;
        header.fixed_bit = type == quic_long_packet_type::handshake;
        header.reserved_bits = 0;
        const byte_vector encoded = quic_encode_long_header(header, 0);
        byte_cursor cursor(encoded.data(), encoded.size());
        const quic_long_header decoded = quic_decode_long_header(cursor);
        EXPECT_TRUE(decoded.type == type);
        EXPECT_EQ(decoded.version, quic_version_1);
        EXPECT_TRUE(same_bytes(decoded.destination_connection_id, header.destination_connection_id));
        EXPECT_TRUE(same_bytes(decoded.source_connection_id, header.source_connection_id));
        EXPECT_TRUE(decoded.token.empty());
        EXPECT_EQ(decoded.packet_number, 0x3344u);
        EXPECT_EQ(decoded.length, 2u);
        EXPECT_EQ(decoded.fixed_bit, header.fixed_bit);
        EXPECT_TRUE(cursor.exhausted());
    }
}

TEST(QuicLongHeader, RetryRoundtrip) {
    quic_long_header header;
    header.type = quic_long_packet_type::retry;
    header.version = quic_version_1;
    header.destination_connection_id = bytes_of({0x01, 0x02});
    header.source_connection_id = bytes_of({0x03});
    header.retry_token = to_bytes("retry-token");
    header.retry_integrity_tag = bytes_of({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15});

    const byte_vector encoded = quic_encode_long_header(header, 0);
    byte_cursor cursor(encoded.data(), encoded.size());
    const quic_long_header decoded = quic_decode_long_header(cursor);
    EXPECT_TRUE(decoded.type == quic_long_packet_type::retry);
    EXPECT_TRUE(same_bytes(decoded.destination_connection_id, header.destination_connection_id));
    EXPECT_TRUE(same_bytes(decoded.source_connection_id, header.source_connection_id));
    EXPECT_TRUE(same_bytes(decoded.retry_token, header.retry_token));
    EXPECT_TRUE(same_bytes(decoded.retry_integrity_tag, header.retry_integrity_tag));
    EXPECT_TRUE(cursor.exhausted());
}

TEST(QuicLongHeader, EncodesEmptyRetryIntegrityTagAsZeros) {
    quic_long_header header;
    header.type = quic_long_packet_type::retry;
    header.version = quic_version_1;
    header.destination_connection_id = bytes_of({0x01});
    header.source_connection_id = bytes_of({0x02});
    header.retry_token = bytes_of({0xAB});
    const byte_vector first = quic_encode_long_header(header, 0);
    header.retry_integrity_tag = bytes_repeat(0x00, quic_retry_integrity_tag_size);
    const byte_vector second = quic_encode_long_header(header, 0);
    EXPECT_TRUE(same_bytes(first, second));

    byte_cursor cursor(first.data(), first.size());
    const quic_long_header decoded = quic_decode_long_header(cursor);
    EXPECT_EQ(decoded.retry_integrity_tag.size(), quic_retry_integrity_tag_size);
    EXPECT_TRUE(same_bytes(decoded.retry_integrity_tag, bytes_repeat(0x00, quic_retry_integrity_tag_size)));
}

TEST(QuicLongHeader, RejectsInvalidConnectionIds) {
    quic_long_header header;
    header.destination_connection_id = bytes_repeat(0x01, 21);
    QUIC_EXPECT_THROW(quic_encode_long_header(header, 0), quic_protocol_exception);

    header.destination_connection_id.clear();
    header.source_connection_id = bytes_repeat(0x01, 21);
    QUIC_EXPECT_THROW(quic_encode_long_header(header, 0), quic_protocol_exception);

    const byte_vector encoded = bytes_of({0xC0, 0x00, 0x00, 0x00, 0x01, 21});
    byte_cursor cursor(encoded.data(), encoded.size());
    QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);
}

TEST(QuicLongHeader, RejectsInvalidPacketNumberLength) {
    quic_long_header header;
    header.packet_number_length = 0;
    QUIC_EXPECT_THROW(quic_encode_long_header(header, 0), quic_protocol_exception);
    header.packet_number_length = 5;
    QUIC_EXPECT_THROW(quic_encode_long_header(header, 0), quic_protocol_exception);

    quic_short_header short_header;
    short_header.packet_number_length = 0;
    QUIC_EXPECT_THROW(quic_encode_short_header(short_header), quic_protocol_exception);
    short_header.packet_number_length = 5;
    QUIC_EXPECT_THROW(quic_encode_short_header(short_header), quic_protocol_exception);
}

TEST(QuicLongHeader, RejectsTruncatedPackets) {
    {
        byte_vector empty;
        byte_cursor cursor(empty.data(), empty.size());
        QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);
    }
    {
        const byte_vector encoded = bytes_of({0xC0});
        byte_cursor cursor(encoded.data(), encoded.size());
        QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);
    }
    {
        const byte_vector encoded = bytes_of({0xC0, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00});
        byte_cursor cursor(encoded.data(), encoded.size());
        QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);
    }
    {
        quic_long_header header;
        header.packet_number_length = 2;
        header.packet_number = 0x1234;
        const byte_vector encoded = quic_encode_long_header(header, 5);
        byte_cursor cursor(encoded.data(), encoded.size());
        QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);
    }
}

TEST(QuicLongHeader, RejectsWrongHeaderForm) {
    const byte_vector encoded = bytes_of({0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00});
    byte_cursor cursor(encoded.data(), encoded.size());
    QUIC_EXPECT_THROW(quic_decode_long_header(cursor), quic_protocol_exception);

    quic_short_header short_header;
    short_header.destination_connection_id = bytes_of({1, 2, 3, 4});
    const byte_vector short_encoded = quic_encode_short_header(short_header);
    byte_cursor short_cursor(short_encoded.data(), short_encoded.size());
    QUIC_EXPECT_THROW(quic_decode_long_header(short_cursor), quic_protocol_exception);
}

TEST(QuicShortHeader, Roundtrip) {
    quic_short_header header;
    header.fixed_bit = true;
    header.spin_bit = true;
    header.key_phase = true;
    header.reserved_bits = 2;
    header.packet_number_length = 4;
    header.packet_number = 0x12345678;
    header.destination_connection_id = bytes_of({1, 2, 3, 4, 5, 6, 7, 8});

    const byte_vector encoded = quic_encode_short_header(header);
    EXPECT_EQ(encoded[0], 0x77);
    EXPECT_EQ(encoded.size(), 13u);

    byte_vector packet = encoded;
    packet.push_back(0xAA);
    byte_cursor cursor(packet.data(), packet.size());
    const quic_short_header decoded = quic_decode_short_header(cursor, 8);
    EXPECT_TRUE(decoded.fixed_bit);
    EXPECT_TRUE(decoded.spin_bit);
    EXPECT_TRUE(decoded.key_phase);
    EXPECT_EQ(decoded.reserved_bits, 2u);
    EXPECT_EQ(decoded.packet_number_length, 4u);
    EXPECT_EQ(decoded.packet_number, 0x12345678u);
    EXPECT_TRUE(same_bytes(decoded.destination_connection_id, header.destination_connection_id));
    ASSERT_EQ(cursor.remaining(), 1u);
    EXPECT_EQ(cursor.data()[cursor.consumed_bytes()], 0xAA);
}

TEST(QuicShortHeader, RejectsInvalidInput) {
    quic_short_header header;
    header.destination_connection_id = bytes_repeat(0x01, 21);
    QUIC_EXPECT_THROW(quic_encode_short_header(header), quic_protocol_exception);

    const byte_vector bytes = bytes_of({0x00, 1, 2, 3, 4, 5, 6, 7, 8});
    byte_cursor cursor(bytes.data(), bytes.size());
    QUIC_EXPECT_THROW(quic_decode_short_header(cursor, 21), quic_protocol_exception);

    const byte_vector long_header = bytes_of({0xC0, 0x00, 0x00, 0x00, 0x01});
    byte_cursor long_cursor(long_header.data(), long_header.size());
    QUIC_EXPECT_THROW(quic_decode_short_header(long_cursor, 0), quic_protocol_exception);

    const byte_vector truncated = bytes_of({0x00, 1, 2, 3});
    byte_cursor truncated_cursor(truncated.data(), truncated.size());
    QUIC_EXPECT_THROW(quic_decode_short_header(truncated_cursor, 8), quic_protocol_exception);
}

TEST(QuicFrame, PaddingCoalescesAndPingRoundtrips) {
    quic_frame padding;
    padding.type = quic_frame_type::padding;
    padding.padding_count = 5;
    const quic_frame decoded_padding = roundtrip_frame(padding);
    EXPECT_TRUE(decoded_padding.type == quic_frame_type::padding);
    EXPECT_EQ(decoded_padding.padding_count, 5u);

    quic_frame ping;
    ping.type = quic_frame_type::ping;
    const quic_frame decoded_ping = roundtrip_frame(ping);
    EXPECT_TRUE(decoded_ping.type == quic_frame_type::ping);
    EXPECT_EQ(quic_encode_frame(ping).size(), 1u);

    quic_frame invalid;
    invalid.type = quic_frame_type::padding;
    invalid.padding_count = 0;
    QUIC_EXPECT_THROW(quic_encode_frame(invalid), quic_protocol_exception);
}

TEST(QuicFrame, AckRangesRoundtrip) {
    quic_frame frame;
    frame.type = quic_frame_type::ack;
    frame.largest_acknowledged = 1000;
    frame.ack_delay = 37;
    quic_ack_range first;
    first.smallest = 900;
    first.largest = 1000;
    frame.ack_ranges.push_back(first);
    quic_ack_range second;
    second.smallest = 700;
    second.largest = 800;
    frame.ack_ranges.push_back(second);
    quic_ack_range third;
    third.smallest = 100;
    third.largest = 100;
    frame.ack_ranges.push_back(third);

    const quic_frame decoded = roundtrip_frame(frame);
    EXPECT_TRUE(decoded.type == quic_frame_type::ack);
    EXPECT_EQ(decoded.largest_acknowledged, 1000u);
    EXPECT_EQ(decoded.ack_delay, 37u);
    ASSERT_EQ(decoded.ack_ranges.size(), 3u);
    EXPECT_EQ(decoded.ack_ranges[0].smallest, 900u);
    EXPECT_EQ(decoded.ack_ranges[0].largest, 1000u);
    EXPECT_EQ(decoded.ack_ranges[1].smallest, 700u);
    EXPECT_EQ(decoded.ack_ranges[1].largest, 800u);
    EXPECT_EQ(decoded.ack_ranges[2].smallest, 100u);
    EXPECT_EQ(decoded.ack_ranges[2].largest, 100u);

    quic_frame empty_ranges;
    empty_ranges.type = quic_frame_type::ack;
    empty_ranges.largest_acknowledged = 5;
    const quic_frame decoded_empty = roundtrip_frame(empty_ranges);
    ASSERT_EQ(decoded_empty.ack_ranges.size(), 1u);
    EXPECT_EQ(decoded_empty.ack_ranges[0].smallest, 5u);
    EXPECT_EQ(decoded_empty.ack_ranges[0].largest, 5u);
}

TEST(QuicFrame, AckEcnRoundtrip) {
    quic_frame frame;
    frame.type = quic_frame_type::ack_ecn;
    frame.largest_acknowledged = 42;
    frame.ack_delay = 3;
    frame.ect0 = 10;
    frame.ect1 = 20;
    frame.ce = 30;
    const quic_frame decoded = roundtrip_frame(frame);
    EXPECT_TRUE(decoded.type == quic_frame_type::ack_ecn);
    EXPECT_EQ(decoded.largest_acknowledged, 42u);
    EXPECT_EQ(decoded.ect0, 10u);
    EXPECT_EQ(decoded.ect1, 20u);
    EXPECT_EQ(decoded.ce, 30u);
    EXPECT_EQ(decoded.ack_ranges.size(), 1u);
}

TEST(QuicFrame, RejectsInvalidAckRanges) {
    {
        const byte_vector encoded = bytes_of({0x02, 0x05, 0x00, 0x00, 0x06});
        expect_decode_frame_throws(encoded);
    }
    {
        const byte_vector encoded = bytes_of({0x02, 0x0A, 0x00, 0x01, 0x00, 0x00, 0x0B});
        expect_decode_frame_throws(encoded);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::ack;
        frame.largest_acknowledged = 10;
        quic_ack_range range;
        range.smallest = 20;
        range.largest = 10;
        frame.ack_ranges.push_back(range);
        QUIC_EXPECT_THROW(quic_encode_frame(frame), quic_protocol_exception);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::ack;
        frame.largest_acknowledged = 100;
        quic_ack_range first;
        first.smallest = 90;
        first.largest = 100;
        frame.ack_ranges.push_back(first);
        quic_ack_range second;
        second.smallest = 95;
        second.largest = 99;
        frame.ack_ranges.push_back(second);
        QUIC_EXPECT_THROW(quic_encode_frame(frame), quic_protocol_exception);
    }
}

TEST(QuicFrame, ResetStreamAndStopSendingRoundtrip) {
    quic_frame reset;
    reset.type = quic_frame_type::reset_stream;
    reset.stream_id = 4;
    reset.application_error_code = 0x1234;
    reset.final_size = 0x5678_B;
    const quic_frame decoded_reset = roundtrip_frame(reset);
    EXPECT_TRUE(decoded_reset.type == quic_frame_type::reset_stream);
    EXPECT_EQ(decoded_reset.stream_id, 4u);
    EXPECT_EQ(decoded_reset.application_error_code, 0x1234u);
    EXPECT_EQ(decoded_reset.final_size, 0x5678_B);

    quic_frame stop;
    stop.type = quic_frame_type::stop_sending;
    stop.stream_id = 8;
    stop.application_error_code = 9;
    const quic_frame decoded_stop = roundtrip_frame(stop);
    EXPECT_TRUE(decoded_stop.type == quic_frame_type::stop_sending);
    EXPECT_EQ(decoded_stop.stream_id, 8u);
    EXPECT_EQ(decoded_stop.application_error_code, 9u);
}

TEST(QuicFrame, CryptoAndNewTokenRoundtrip) {
    quic_frame crypto;
    crypto.type = quic_frame_type::crypto;
    crypto.offset = 0x100_B;
    crypto.data = bytes_of({1, 2, 3, 4, 5});
    const quic_frame decoded_crypto = roundtrip_frame(crypto);
    EXPECT_TRUE(decoded_crypto.type == quic_frame_type::crypto);
    EXPECT_EQ(decoded_crypto.offset, 0x100_B);
    EXPECT_TRUE(same_bytes(decoded_crypto.data, crypto.data));

    quic_frame token;
    token.type = quic_frame_type::new_token;
    token.data = to_bytes("new-token");
    const quic_frame decoded_token = roundtrip_frame(token);
    EXPECT_TRUE(decoded_token.type == quic_frame_type::new_token);
    EXPECT_TRUE(same_bytes(decoded_token.data, token.data));

    const byte_vector truncated_crypto = bytes_of({0x06, 0x00, 0x05, 0x01, 0x02});
    expect_decode_frame_throws(truncated_crypto);
}

TEST(QuicFrame, StreamFlagCombinationsRoundtrip) {
    const bool offset_flags[] = {false, true};
    const bool length_flags[] = {false, true};
    const bool fin_flags[] = {false, true};
    for (const bool has_offset: offset_flags) {
        for (const bool has_length: length_flags) {
            for (const bool fin: fin_flags) {
                quic_frame frame;
                frame.type = quic_frame_type::stream;
                frame.stream_id = 12;
                frame.has_offset = has_offset;
                frame.has_length = has_length;
                frame.fin = fin;
                frame.offset = has_offset ? 77_B : 0_B;
                frame.data = has_length ? bytes_of({0xDE, 0xAD}) : bytes_of({0xBE, 0xEF});
                const quic_frame decoded = roundtrip_frame(frame);
                EXPECT_TRUE(decoded.type == quic_frame_type::stream);
                EXPECT_EQ(decoded.stream_id, 12u);
                EXPECT_EQ(decoded.has_offset, has_offset);
                EXPECT_EQ(decoded.has_length, has_length);
                EXPECT_EQ(decoded.fin, fin);
                EXPECT_EQ(decoded.offset, frame.offset);
                EXPECT_TRUE(same_bytes(decoded.data, frame.data));
            }
        }
    }

    quic_frame open_length;
    open_length.type = quic_frame_type::stream;
    open_length.stream_id = 1;
    open_length.has_length = false;
    open_length.data = bytes_of({1, 2, 3});
    const byte_vector encoded = quic_encode_frame(open_length);
    const byte_vector with_tail = concat(encoded, bytes_of({4, 5}));
    const quic_frame decoded = decode_frame_bytes(with_tail);
    EXPECT_TRUE(same_bytes(decoded.data, bytes_of({1, 2, 3, 4, 5})));
}

TEST(QuicFrame, FlowControlFramesRoundtrip) {
    quic_frame max_data;
    max_data.type = quic_frame_type::max_data;
    max_data.maximum_data = 0x100000;
    const quic_frame decoded_max_data = roundtrip_frame(max_data);
    EXPECT_TRUE(decoded_max_data.type == quic_frame_type::max_data);
    EXPECT_EQ(decoded_max_data.maximum_data, 0x100000u);

    quic_frame max_stream_data;
    max_stream_data.type = quic_frame_type::max_stream_data;
    max_stream_data.stream_id = 3;
    max_stream_data.maximum_stream_data = 0x2000;
    const quic_frame decoded_max_stream_data = roundtrip_frame(max_stream_data);
    EXPECT_TRUE(decoded_max_stream_data.type == quic_frame_type::max_stream_data);
    EXPECT_EQ(decoded_max_stream_data.stream_id, 3u);
    EXPECT_EQ(decoded_max_stream_data.maximum_stream_data, 0x2000u);

    quic_frame data_blocked;
    data_blocked.type = quic_frame_type::data_blocked;
    data_blocked.data_limit = 0x3000;
    const quic_frame decoded_data_blocked = roundtrip_frame(data_blocked);
    EXPECT_TRUE(decoded_data_blocked.type == quic_frame_type::data_blocked);
    EXPECT_EQ(decoded_data_blocked.data_limit, 0x3000u);

    quic_frame stream_data_blocked;
    stream_data_blocked.type = quic_frame_type::stream_data_blocked;
    stream_data_blocked.stream_id = 6;
    stream_data_blocked.stream_data_limit = 0x4000;
    const quic_frame decoded_stream_data_blocked = roundtrip_frame(stream_data_blocked);
    EXPECT_TRUE(decoded_stream_data_blocked.type == quic_frame_type::stream_data_blocked);
    EXPECT_EQ(decoded_stream_data_blocked.stream_id, 6u);
    EXPECT_EQ(decoded_stream_data_blocked.stream_data_limit, 0x4000u);
}

TEST(QuicFrame, StreamCountFramesRoundtrip) {
    const quic_frame_type max_types[] = {quic_frame_type::max_streams_bidi, quic_frame_type::max_streams_uni};
    for (const quic_frame_type type: max_types) {
        quic_frame frame;
        frame.type = type;
        frame.maximum_streams = 100;
        const quic_frame decoded = roundtrip_frame(frame);
        EXPECT_TRUE(decoded.type == type);
        EXPECT_EQ(decoded.maximum_streams, 100u);
    }
    const quic_frame_type blocked_types[] = {quic_frame_type::streams_blocked_bidi,
                                             quic_frame_type::streams_blocked_uni};
    for (const quic_frame_type type: blocked_types) {
        quic_frame frame;
        frame.type = type;
        frame.streams_limit = 200;
        const quic_frame decoded = roundtrip_frame(frame);
        EXPECT_TRUE(decoded.type == type);
        EXPECT_EQ(decoded.streams_limit, 200u);
    }
}

TEST(QuicFrame, ConnectionIdFramesRoundtrip) {
    quic_frame new_id;
    new_id.type = quic_frame_type::new_connection_id;
    new_id.sequence_number = 5;
    new_id.retire_prior_to = 2;
    new_id.connection_id = bytes_of({1, 2, 3, 4, 5});
    new_id.stateless_reset_token = bytes_repeat(0x7E, quic_stateless_reset_token_size);
    const quic_frame decoded_new_id = roundtrip_frame(new_id);
    EXPECT_TRUE(decoded_new_id.type == quic_frame_type::new_connection_id);
    EXPECT_EQ(decoded_new_id.sequence_number, 5u);
    EXPECT_EQ(decoded_new_id.retire_prior_to, 2u);
    EXPECT_TRUE(same_bytes(decoded_new_id.connection_id, new_id.connection_id));
    EXPECT_TRUE(same_bytes(decoded_new_id.stateless_reset_token, new_id.stateless_reset_token));

    quic_frame retire;
    retire.type = quic_frame_type::retire_connection_id;
    retire.sequence_number = 9;
    const quic_frame decoded_retire = roundtrip_frame(retire);
    EXPECT_TRUE(decoded_retire.type == quic_frame_type::retire_connection_id);
    EXPECT_EQ(decoded_retire.sequence_number, 9u);
}

TEST(QuicFrame, RejectsInvalidConnectionIdFrames) {
    {
        quic_frame frame;
        frame.type = quic_frame_type::new_connection_id;
        frame.stateless_reset_token = bytes_repeat(0x00, quic_stateless_reset_token_size);
        QUIC_EXPECT_THROW(quic_encode_frame(frame), quic_protocol_exception);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::new_connection_id;
        frame.connection_id = bytes_of({1});
        QUIC_EXPECT_THROW(quic_encode_frame(frame), quic_protocol_exception);
    }
    {
        quic_frame frame;
        frame.type = quic_frame_type::new_connection_id;
        frame.sequence_number = 1;
        frame.retire_prior_to = 2;
        frame.connection_id = bytes_of({1});
        frame.stateless_reset_token = bytes_repeat(0x00, quic_stateless_reset_token_size);
        QUIC_EXPECT_THROW(quic_encode_frame(frame), quic_protocol_exception);
    }
    {
        const byte_vector encoded = bytes_of({0x18, 0x00, 0x00, 0x00});
        expect_decode_frame_throws(encoded);
    }
    {
        const byte_vector encoded = bytes_of({0x18, 0x01, 0x02, 0x01, 0x00});
        expect_decode_frame_throws(encoded);
    }
}

TEST(QuicFrame, PathChallengeAndResponseRoundtrip) {
    const quic_frame_type types[] = {quic_frame_type::path_challenge, quic_frame_type::path_response};
    for (const quic_frame_type type: types) {
        quic_frame frame;
        frame.type = type;
        frame.data = bytes_of({1, 2, 3, 4, 5, 6, 7, 8});
        const quic_frame decoded = roundtrip_frame(frame);
        EXPECT_TRUE(decoded.type == type);
        EXPECT_TRUE(same_bytes(decoded.data, frame.data));
    }

    quic_frame invalid;
    invalid.type = quic_frame_type::path_challenge;
    invalid.data = bytes_of({1, 2});
    QUIC_EXPECT_THROW(quic_encode_frame(invalid), quic_protocol_exception);
    expect_decode_frame_throws(bytes_of({0x1A, 1, 2, 3, 4}));
}

TEST(QuicFrame, ConnectionCloseRoundtrip) {
    quic_frame transport;
    transport.type = quic_frame_type::connection_close_transport;
    transport.error_code = 0x0A;
    transport.closing_frame_type = 0x08;
    transport.reason_phrase = to_bytes("transport failure");
    const quic_frame decoded_transport = roundtrip_frame(transport);
    EXPECT_TRUE(decoded_transport.type == quic_frame_type::connection_close_transport);
    EXPECT_EQ(decoded_transport.error_code, 0x0Au);
    EXPECT_EQ(decoded_transport.closing_frame_type, 0x08u);
    EXPECT_TRUE(same_bytes(decoded_transport.reason_phrase, transport.reason_phrase));

    quic_frame application;
    application.type = quic_frame_type::connection_close_application;
    application.error_code = 0x0102;
    application.reason_phrase = to_bytes("app failure");
    const quic_frame decoded_application = roundtrip_frame(application);
    EXPECT_TRUE(decoded_application.type == quic_frame_type::connection_close_application);
    EXPECT_EQ(decoded_application.error_code, 0x0102u);
    EXPECT_TRUE(same_bytes(decoded_application.reason_phrase, application.reason_phrase));

    const byte_vector truncated = bytes_of({0x1C, 0x00, 0x00, 0x05, 0x01});
    expect_decode_frame_throws(truncated);
}

TEST(QuicFrame, HandshakeDoneRoundtrip) {
    quic_frame frame;
    frame.type = quic_frame_type::handshake_done;
    const quic_frame decoded = roundtrip_frame(frame);
    EXPECT_TRUE(decoded.type == quic_frame_type::handshake_done);
    EXPECT_EQ(quic_encode_frame(frame).size(), 1u);
}

TEST(QuicFrame, DatagramRoundtrip) {
    quic_frame datagram;
    datagram.type = quic_frame_type::datagram;
    datagram.data = bytes_of({1, 2, 3, 4});
    const quic_frame decoded_datagram = roundtrip_frame(datagram);
    EXPECT_TRUE(decoded_datagram.type == quic_frame_type::datagram);
    EXPECT_TRUE(same_bytes(decoded_datagram.data, datagram.data));

    quic_frame with_length;
    with_length.type = quic_frame_type::datagram_with_length;
    with_length.data = bytes_of({5, 6, 7});
    const quic_frame decoded_with_length = roundtrip_frame(with_length);
    EXPECT_TRUE(decoded_with_length.type == quic_frame_type::datagram_with_length);
    EXPECT_TRUE(same_bytes(decoded_with_length.data, with_length.data));

    expect_decode_frame_throws(bytes_of({0x31, 0x05, 0x01, 0x02}));
}

TEST(QuicFrame, UnknownFrameIsPreserved) {
    quic_frame unknown;
    unknown.type = quic_frame_type::unknown;
    unknown.raw_type = 0x20;
    unknown.data = bytes_of({0xAA, 0xBB, 0xCC});
    const byte_vector encoded = quic_encode_frame(unknown);
    EXPECT_TRUE(same_bytes(encoded, bytes_of({0x20, 0xAA, 0xBB, 0xCC})));

    const quic_frame decoded = decode_frame_bytes(encoded);
    EXPECT_TRUE(decoded.type == quic_frame_type::unknown);
    EXPECT_EQ(decoded.raw_type, 0x20u);
    EXPECT_TRUE(same_bytes(decoded.data, unknown.data));
}

TEST(QuicFrame, DecodesMultipleFrames) {
    quic_frame padding;
    padding.type = quic_frame_type::padding;
    padding.padding_count = 3;
    quic_frame ping;
    ping.type = quic_frame_type::ping;
    quic_frame max_data;
    max_data.type = quic_frame_type::max_data;
    max_data.maximum_data = 0x4000;
    byte_vector payload = quic_encode_frame(padding);
    const byte_vector ping_bytes = quic_encode_frame(ping);
    const byte_vector max_data_bytes = quic_encode_frame(max_data);
    payload.insert(payload.end(), ping_bytes.begin(), ping_bytes.end());
    payload.insert(payload.end(), max_data_bytes.begin(), max_data_bytes.end());

    const vector<quic_frame> frames = quic_decode_frames(const_byte_view(payload.data(), payload.size()));
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_TRUE(frames[0].type == quic_frame_type::padding);
    EXPECT_EQ(frames[0].padding_count, 3u);
    EXPECT_TRUE(frames[1].type == quic_frame_type::ping);
    EXPECT_TRUE(frames[2].type == quic_frame_type::max_data);
    EXPECT_EQ(frames[2].maximum_data, 0x4000u);
}

TEST(QuicFrame, RejectsTruncatedFrames) {
    expect_decode_frame_throws(byte_vector());
    expect_decode_frame_throws(bytes_of({0x08}));
    expect_decode_frame_throws(bytes_of({0x0A, 0x00, 0x05, 0x01}));
    expect_decode_frame_throws(bytes_of({0x11, 0x00}));
    expect_decode_frame_throws(bytes_of({0x19}));
}

TEST(QuicFrame, FrameTypeNames) {
    EXPECT_TRUE(same_text(quic_frame_type_name(quic_frame_type::padding), "PADDING"));
    EXPECT_TRUE(same_text(quic_frame_type_name(quic_frame_type::ping), "PING"));
    EXPECT_TRUE(same_text(quic_frame_type_name(quic_frame_type::ack), "ACK"));
    EXPECT_TRUE(same_text(quic_frame_type_name(quic_frame_type::stream), "STREAM"));
    EXPECT_TRUE(
            same_text(quic_frame_type_name(quic_frame_type::connection_close_transport), "CONNECTION_CLOSE_TRANSPORT"));
    EXPECT_TRUE(same_text(quic_frame_type_name(quic_frame_type::unknown), "UNKNOWN"));
}

TEST(QuicTransportParameters, DefaultsRoundtrip) {
    quic_transport_parameters parameters;
    const byte_vector encoded = quic_encode_transport_parameters(parameters);
    EXPECT_TRUE(encoded.empty());
    const quic_transport_parameters decoded =
            quic_decode_transport_parameters(const_byte_view(encoded.data(), encoded.size()));
    EXPECT_EQ(decoded.max_idle_timeout, milliseconds{0});
    EXPECT_EQ(decoded.max_udp_payload_size, quic_default_max_udp_payload_size);
    EXPECT_EQ(decoded.ack_delay_exponent, quic_default_ack_delay_exponent);
    EXPECT_EQ(decoded.max_ack_delay, quic_default_max_ack_delay);
    EXPECT_EQ(decoded.active_connection_id_limit, quic_default_active_connection_id_limit);
    EXPECT_FALSE(decoded.disable_active_migration);
    EXPECT_FALSE(decoded.has_preferred_address);
}

TEST(QuicTransportParameters, FullRoundtrip) {
    quic_transport_parameters parameters;
    parameters.original_destination_connection_id = bytes_of({1, 2, 3, 4});
    parameters.max_idle_timeout = 30000;
    parameters.stateless_reset_token = bytes_repeat(0xAB, quic_stateless_reset_token_size);
    parameters.max_udp_payload_size = 1400;
    parameters.initial_max_data = 1000000;
    parameters.initial_max_stream_data_bidi_local = 111;
    parameters.initial_max_stream_data_bidi_remote = 222;
    parameters.initial_max_stream_data_uni = 333;
    parameters.initial_max_streams_bidi = 100;
    parameters.initial_max_streams_uni = 3;
    parameters.ack_delay_exponent = 4;
    parameters.max_ack_delay = 100;
    parameters.disable_active_migration = true;
    parameters.has_preferred_address = true;
    parameters.preferred_address.ipv4_address = bytes_of({127, 0, 0, 1});
    parameters.preferred_address.ipv4_port = 4433;
    parameters.preferred_address.ipv6_address = bytes_repeat(0x20, 16);
    parameters.preferred_address.ipv6_port = 8443;
    parameters.preferred_address.connection_id = bytes_of({9, 9, 9, 9});
    parameters.preferred_address.stateless_reset_token = bytes_repeat(0x5A, quic_stateless_reset_token_size);
    parameters.active_connection_id_limit = 4;
    parameters.initial_source_connection_id = bytes_of({5, 6, 7, 8});
    parameters.retry_source_connection_id = bytes_of({9, 10});

    const byte_vector encoded = quic_encode_transport_parameters(parameters);
    const quic_transport_parameters decoded =
            quic_decode_transport_parameters(const_byte_view(encoded.data(), encoded.size()));
    EXPECT_TRUE(same_bytes(decoded.original_destination_connection_id, parameters.original_destination_connection_id));
    EXPECT_EQ(decoded.max_idle_timeout, milliseconds{30000});
    EXPECT_TRUE(same_bytes(decoded.stateless_reset_token, parameters.stateless_reset_token));
    EXPECT_EQ(decoded.max_udp_payload_size, 1400u);
    EXPECT_EQ(decoded.initial_max_data, 1000000u);
    EXPECT_EQ(decoded.initial_max_stream_data_bidi_local, 111u);
    EXPECT_EQ(decoded.initial_max_stream_data_bidi_remote, 222u);
    EXPECT_EQ(decoded.initial_max_stream_data_uni, 333u);
    EXPECT_EQ(decoded.initial_max_streams_bidi, 100u);
    EXPECT_EQ(decoded.initial_max_streams_uni, 3u);
    EXPECT_EQ(decoded.ack_delay_exponent, 4u);
    EXPECT_EQ(decoded.max_ack_delay, milliseconds{100});
    EXPECT_TRUE(decoded.disable_active_migration);
    ASSERT_TRUE(decoded.has_preferred_address);
    EXPECT_TRUE(same_bytes(decoded.preferred_address.ipv4_address, parameters.preferred_address.ipv4_address));
    EXPECT_EQ(decoded.preferred_address.ipv4_port, 4433u);
    EXPECT_TRUE(same_bytes(decoded.preferred_address.ipv6_address, parameters.preferred_address.ipv6_address));
    EXPECT_EQ(decoded.preferred_address.ipv6_port, 8443u);
    EXPECT_TRUE(same_bytes(decoded.preferred_address.connection_id, parameters.preferred_address.connection_id));
    EXPECT_TRUE(same_bytes(decoded.preferred_address.stateless_reset_token,
                           parameters.preferred_address.stateless_reset_token));
    EXPECT_EQ(decoded.active_connection_id_limit, 4u);
    EXPECT_TRUE(same_bytes(decoded.initial_source_connection_id, parameters.initial_source_connection_id));
    EXPECT_TRUE(same_bytes(decoded.retry_source_connection_id, parameters.retry_source_connection_id));
}

TEST(QuicTransportParameters, ExtensionsRoundtrip) {
    quic_transport_parameters parameters;
    quic_transport_parameter_extension extension;
    extension.id = 0x1234;
    extension.value = bytes_of({0xDE, 0xAD, 0xBE, 0xEF});
    parameters.extensions.push_back(extension);
    quic_transport_parameter_extension second;
    second.id = 0x00010000;
    second.value = bytes_of({0x01});
    parameters.extensions.push_back(second);

    const byte_vector encoded = quic_encode_transport_parameters(parameters);
    const quic_transport_parameters decoded =
            quic_decode_transport_parameters(const_byte_view(encoded.data(), encoded.size()));
    ASSERT_EQ(decoded.extensions.size(), 2u);
    EXPECT_EQ(decoded.extensions[0].id, 0x1234u);
    EXPECT_TRUE(same_bytes(decoded.extensions[0].value, extension.value));
    EXPECT_EQ(decoded.extensions[1].id, 0x00010000u);
    EXPECT_TRUE(same_bytes(decoded.extensions[1].value, second.value));
}

TEST(QuicTransportParameters, RejectsDuplicateParameters) {
    const byte_vector duplicated_known = concat(make_tlv_varint(0x01, 5), make_tlv_varint(0x01, 6));
    QUIC_EXPECT_THROW(
            quic_decode_transport_parameters(const_byte_view(duplicated_known.data(), duplicated_known.size())),
            quic_protocol_exception);

    const byte_vector duplicated_unknown = concat(make_tlv_varint(0x20, 5), make_tlv_varint(0x20, 6));
    QUIC_EXPECT_THROW(
            quic_decode_transport_parameters(const_byte_view(duplicated_unknown.data(), duplicated_unknown.size())),
            quic_protocol_exception);

    quic_transport_parameters parameters;
    quic_transport_parameter_extension first;
    first.id = 0x20;
    first.value = bytes_of({1});
    parameters.extensions.push_back(first);
    parameters.extensions.push_back(first);
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    quic_transport_parameters reserved;
    quic_transport_parameter_extension reserved_extension;
    reserved_extension.id = 0x01;
    reserved_extension.value = bytes_of({1});
    reserved.extensions.push_back(reserved_extension);
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(reserved), quic_protocol_exception);
}

TEST(QuicTransportParameters, RejectsInvalidValues) {
    const byte_vector payloads[] = {
            make_tlv(0x02, bytes_repeat(0x00, 15)),
            make_tlv(0x03, quic_varint_encode(1199)),
            make_tlv_varint(0x0a, 21),
            make_tlv_varint(0x0b, 16384),
            make_tlv_varint(0x0e, 1),
            make_tlv(0x0c, bytes_of({0x00})),
            make_tlv(0x0f, bytes_repeat(0x00, 21)),
            make_tlv(0x01, bytes_of({0x01, 0x02})),
            make_tlv_varint(0x08, quic_max_stream_count + 1),
            make_tlv_varint(0x09, quic_max_stream_count + 1),
    };
    for (const byte_vector& payload: payloads) {
        QUIC_EXPECT_THROW(quic_decode_transport_parameters(const_byte_view(payload.data(), payload.size())),
                          quic_protocol_exception);
    }

    quic_transport_parameters parameters;
    parameters.max_udp_payload_size = 1199;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.ack_delay_exponent = 21;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.max_ack_delay = 16384;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.active_connection_id_limit = 1;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.stateless_reset_token = bytes_repeat(0x00, 15);
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.initial_max_streams_bidi = quic_max_stream_count + 1;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters = quic_transport_parameters();
    parameters.initial_max_streams_uni = quic_max_stream_count + 1;
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);
}

TEST(QuicTransportParameters, RejectsTruncatedInput) {
    const byte_vector truncated_identifier = bytes_of({0x40});
    QUIC_EXPECT_THROW(
            quic_decode_transport_parameters(const_byte_view(truncated_identifier.data(), truncated_identifier.size())),
            quic_protocol_exception);

    const byte_vector truncated_length = bytes_of({0x01, 0x40});
    QUIC_EXPECT_THROW(
            quic_decode_transport_parameters(const_byte_view(truncated_length.data(), truncated_length.size())),
            quic_protocol_exception);

    const byte_vector truncated_value = bytes_of({0x01, 0x04, 0x00});
    QUIC_EXPECT_THROW(quic_decode_transport_parameters(const_byte_view(truncated_value.data(), truncated_value.size())),
                      quic_protocol_exception);
}

TEST(QuicTransportParameters, PreferredAddressRejectsInvalidContent) {
    byte_vector value = bytes_repeat(0x00, 4 + 2 + 16 + 2);
    value.push_back(0x00);
    value.insert(value.end(), quic_stateless_reset_token_size, static_cast<byte_t>(0x00));
    const byte_vector parameter = make_tlv(0x0D, value);
    QUIC_EXPECT_THROW(quic_decode_transport_parameters(const_byte_view(parameter.data(), parameter.size())),
                      quic_protocol_exception);

    quic_transport_parameters parameters;
    parameters.has_preferred_address = true;
    parameters.preferred_address.connection_id = bytes_of({1});
    parameters.preferred_address.stateless_reset_token = bytes_repeat(0x00, quic_stateless_reset_token_size);
    parameters.preferred_address.ipv4_address = bytes_of({1, 2, 3});
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);

    parameters.preferred_address.ipv4_address = bytes_of({1, 2, 3, 4});
    parameters.preferred_address.stateless_reset_token = bytes_repeat(0x00, 15);
    QUIC_EXPECT_THROW(quic_encode_transport_parameters(parameters), quic_protocol_exception);
}

TEST(QuicVersionNegotiation, RoundtripCarriesConnectionIdsAndVersions) {
    quic_version_negotiation_packet packet;
    packet.destination_connection_id = {0x01, 0x02, 0x03, 0x04};
    packet.source_connection_id = {0x05, 0x06};
    packet.supported_versions = {quic_version_1, 0x1a2a3a4a};

    const auto encoded = quic_encode_version_negotiation(packet);
    const auto decoded = quic_decode_version_negotiation(const_byte_view(encoded.data(), encoded.size()));
    EXPECT_EQ(decoded.destination_connection_id, packet.destination_connection_id);
    EXPECT_EQ(decoded.source_connection_id, packet.source_connection_id);
    EXPECT_EQ(decoded.supported_versions, packet.supported_versions);
}

TEST(QuicVersionNegotiation, RejectsEmptyVersionList) {
    quic_version_negotiation_packet packet;
    EXPECT_THROW(static_cast<void>(quic_encode_version_negotiation(packet)), quic_protocol_exception);
}

TEST(QuicVersionNegotiation, RejectsTruncatedPacket) {
    quic_version_negotiation_packet packet;
    packet.destination_connection_id = {0x01};
    packet.supported_versions = {quic_version_1};
    const auto encoded = quic_encode_version_negotiation(packet);
    EXPECT_THROW(
            static_cast<void>(quic_decode_version_negotiation(const_byte_view(encoded.data(), encoded.size() - 1))),
            quic_protocol_exception);
}
