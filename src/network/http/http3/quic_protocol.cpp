#include <NeForce/core/memory/endian.hpp>
#include <NeForce/network/http/http3/quic_protocol.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    NEFORCE_NORETURN void throw_protocol_error(const char* message) {
        NEFORCE_THROW_EXCEPTION(quic_protocol_exception(message));
    }

    void append_bytes(byte_vector& out, const byte_t* data, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            out.push_back(data[i]);
        }
    }

    void append_vector(byte_vector& out, const byte_vector& data) { append_bytes(out, data.data(), data.size()); }

    void append_view(byte_vector& out, const_byte_view data) { append_bytes(out, data.data(), data.size()); }

    void append_be16(byte_vector& out, uint16_t value) {
        byte_t buffer[2];
        endian::write_be16(buffer, value);
        append_bytes(out, buffer, 2);
    }

    void append_be32(byte_vector& out, uint32_t value) {
        byte_t buffer[4];
        endian::write_be32(buffer, value);
        append_bytes(out, buffer, 4);
    }

    byte_t read_byte_value(byte_cursor& cursor, const char* message) {
        const auto value = cursor.try_read_byte();
        if (!value) {
            throw_protocol_error(message);
        }
        return *value;
    }

    uint32_t read_be32_value(byte_cursor& cursor, const char* message) {
        const auto value = cursor.try_read_be32();
        if (!value) {
            throw_protocol_error(message);
        }
        return *value;
    }

    uint64_t read_varint_value(byte_cursor& cursor, const char* message) {
        const auto value = quic_varint_decode(cursor);
        if (!value) {
            throw_protocol_error(message);
        }
        return *value;
    }

    const_byte_view read_view_value(byte_cursor& cursor, size_t count, const char* message) {
        const auto value = cursor.try_read_bytes(count);
        if (!value) {
            throw_protocol_error(message);
        }
        return *value;
    }

    byte_vector read_vector_value(byte_cursor& cursor, size_t count, const char* message) {
        const const_byte_view view = read_view_value(cursor, count, message);
        byte_vector result;
        result.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            result.push_back(view[i]);
        }
        return result;
    }

    byte_vector read_remaining_value(byte_cursor& cursor) {
        return read_vector_value(cursor, cursor.remaining(), "QUIC frame payload truncated");
    }

    byte_vector read_length_prefixed_value(byte_cursor& cursor, const char* message) {
        const uint64_t length = read_varint_value(cursor, message);
        if (length > cursor.remaining()) {
            throw_protocol_error(message);
        }
        return read_vector_value(cursor, static_cast<size_t>(length), message);
    }

    void validate_packet_number_length(size_t length) {
        if (length < 1 || length > 4) {
            throw_protocol_error("QUIC packet number length must be in 1..4");
        }
    }

    void validate_connection_id_size(size_t size, const char* message) {
        if (size > quic_max_connection_id_length) {
            throw_protocol_error(message);
        }
    }

    void append_packet_number(byte_vector& out, uint64_t packet_number, size_t packet_number_length) {
        validate_packet_number_length(packet_number_length);
        for (size_t i = 0; i < packet_number_length; ++i) {
            const size_t shift = 8 * (packet_number_length - 1 - i);
            out.push_back(static_cast<byte_t>((packet_number >> shift) & 0xFF));
        }
    }

    uint64_t read_packet_number_value(byte_cursor& cursor, size_t packet_number_length) {
        validate_packet_number_length(packet_number_length);
        uint64_t value = 0;
        for (size_t i = 0; i < packet_number_length; ++i) {
            value = (value << 8) | read_byte_value(cursor, "QUIC packet number truncated");
        }
        return value;
    }

    uint64_t decode_parameter_varint(const_byte_view value, const char* message) {
        size_t offset = 0;
        const auto decoded = quic_varint_decode(value, offset);
        if (!decoded || offset != value.size()) {
            throw_protocol_error(message);
        }
        return *decoded;
    }

    void append_transport_parameter(byte_vector& out, uint64_t id, const_byte_view value) {
        quic_varint_encode(out, id);
        quic_varint_encode(out, static_cast<uint64_t>(value.size()));
        append_view(out, value);
    }

    void append_transport_parameter_varint(byte_vector& out, uint64_t id, uint64_t value) {
        const byte_vector encoded = quic_varint_encode(value);
        append_transport_parameter(out, id, const_byte_view(encoded.data(), encoded.size()));
    }

    byte_vector encode_preferred_address(const quic_preferred_address& address) {
        byte_vector out;
        if (address.ipv4_address.empty()) {
            for (size_t i = 0; i < 4; ++i) {
                out.push_back(0);
            }
        } else {
            if (address.ipv4_address.size() != 4) {
                throw_protocol_error("QUIC preferred address IPv4 address must be 4 bytes");
            }
            append_vector(out, address.ipv4_address);
        }
        append_be16(out, address.ipv4_port);
        if (address.ipv6_address.empty()) {
            for (size_t i = 0; i < 16; ++i) {
                out.push_back(0);
            }
        } else {
            if (address.ipv6_address.size() != 16) {
                throw_protocol_error("QUIC preferred address IPv6 address must be 16 bytes");
            }
            append_vector(out, address.ipv6_address);
        }
        append_be16(out, address.ipv6_port);
        if (address.connection_id.empty() || address.connection_id.size() > quic_max_connection_id_length) {
            throw_protocol_error("QUIC preferred address connection ID must be in 1..20 bytes");
        }
        out.push_back(static_cast<byte_t>(address.connection_id.size()));
        append_vector(out, address.connection_id);
        if (address.stateless_reset_token.size() != quic_stateless_reset_token_size) {
            throw_protocol_error("QUIC preferred address stateless reset token must be 16 bytes");
        }
        append_vector(out, address.stateless_reset_token);
        return out;
    }

    quic_preferred_address decode_preferred_address(const_byte_view value) {
        constexpr size_t fixed_size = 4 + 2 + 16 + 2 + 1 + quic_stateless_reset_token_size;
        if (value.size() < fixed_size) {
            throw_protocol_error("QUIC preferred address is truncated");
        }
        quic_preferred_address address;
        size_t offset = 0;
        address.ipv4_address.reserve(4);
        for (size_t i = 0; i < 4; ++i) {
            address.ipv4_address.push_back(value[offset++]);
        }
        address.ipv4_port = endian::read_be16(value.data() + offset);
        offset += 2;
        address.ipv6_address.reserve(16);
        for (size_t i = 0; i < 16; ++i) {
            address.ipv6_address.push_back(value[offset++]);
        }
        address.ipv6_port = endian::read_be16(value.data() + offset);
        offset += 2;
        const size_t connection_id_length = value[offset++];
        if (connection_id_length < 1 || connection_id_length > quic_max_connection_id_length) {
            throw_protocol_error("QUIC preferred address connection ID length must be in 1..20");
        }
        if (value.size() - offset < connection_id_length + quic_stateless_reset_token_size) {
            throw_protocol_error("QUIC preferred address is truncated");
        }
        address.connection_id.reserve(connection_id_length);
        for (size_t i = 0; i < connection_id_length; ++i) {
            address.connection_id.push_back(value[offset++]);
        }
        address.stateless_reset_token.reserve(quic_stateless_reset_token_size);
        for (size_t i = 0; i < quic_stateless_reset_token_size; ++i) {
            address.stateless_reset_token.push_back(value[offset++]);
        }
        if (offset != value.size()) {
            throw_protocol_error("QUIC preferred address has trailing bytes");
        }
        return address;
    }

    void encode_ack_frame(byte_vector& out, const quic_frame& frame) {
        out.push_back(frame.type == quic_frame_type::ack_ecn ? 0x03 : 0x02);
        quic_varint_encode(out, frame.largest_acknowledged);
        quic_varint_encode(out, frame.ack_delay);
        const size_t additional_range_count = frame.ack_ranges.empty() ? 0 : frame.ack_ranges.size() - 1;
        quic_varint_encode(out, static_cast<uint64_t>(additional_range_count));
        uint64_t first_ack_range = 0;
        uint64_t previous_smallest = 0;
        if (!frame.ack_ranges.empty()) {
            const quic_ack_range& first = frame.ack_ranges.front();
            if (first.largest != frame.largest_acknowledged || first.smallest > first.largest) {
                throw_protocol_error("QUIC ACK frame range is inconsistent with largest acknowledged");
            }
            first_ack_range = frame.largest_acknowledged - first.smallest;
            previous_smallest = first.smallest;
        }
        quic_varint_encode(out, first_ack_range);
        for (size_t i = 1; i < frame.ack_ranges.size(); ++i) {
            const quic_ack_range& range = frame.ack_ranges[i];
            if (range.smallest > range.largest) {
                throw_protocol_error("QUIC ACK frame range has smallest greater than largest");
            }
            if (range.largest > quic_varint_max) {
                throw_protocol_error("QUIC ACK frame range exceeds varint limit");
            }
            if (previous_smallest < range.largest + 2) {
                throw_protocol_error("QUIC ACK frame ranges overlap or are not descending");
            }
            const uint64_t gap = previous_smallest - range.largest - 2;
            const uint64_t range_length = range.largest - range.smallest;
            quic_varint_encode(out, gap);
            quic_varint_encode(out, range_length);
            previous_smallest = range.smallest;
        }
        if (frame.type == quic_frame_type::ack_ecn) {
            quic_varint_encode(out, frame.ect0);
            quic_varint_encode(out, frame.ect1);
            quic_varint_encode(out, frame.ce);
        }
    }

    quic_frame decode_ack_frame(uint64_t raw_type, byte_cursor& cursor) {
        quic_frame frame;
        frame.type = raw_type == 0x03 ? quic_frame_type::ack_ecn : quic_frame_type::ack;
        frame.raw_type = raw_type;
        frame.largest_acknowledged = read_varint_value(cursor, "QUIC ACK largest acknowledged truncated");
        frame.ack_delay = read_varint_value(cursor, "QUIC ACK delay truncated");
        const uint64_t range_count = read_varint_value(cursor, "QUIC ACK range count truncated");
        const uint64_t first_ack_range = read_varint_value(cursor, "QUIC ACK first range truncated");
        if (first_ack_range > frame.largest_acknowledged) {
            throw_protocol_error("QUIC ACK first range exceeds largest acknowledged");
        }
        quic_ack_range first;
        first.largest = frame.largest_acknowledged;
        first.smallest = frame.largest_acknowledged - first_ack_range;
        frame.ack_ranges.push_back(first);
        uint64_t previous_smallest = first.smallest;
        for (uint64_t i = 0; i < range_count; ++i) {
            const uint64_t gap = read_varint_value(cursor, "QUIC ACK gap truncated");
            const uint64_t range_length = read_varint_value(cursor, "QUIC ACK range length truncated");
            if (previous_smallest < gap + 2) {
                throw_protocol_error("QUIC ACK frame ranges overlap or are not descending");
            }
            const uint64_t largest = previous_smallest - gap - 2;
            if (range_length > largest) {
                throw_protocol_error("QUIC ACK frame range length exceeds available packet numbers");
            }
            quic_ack_range range;
            range.largest = largest;
            range.smallest = largest - range_length;
            frame.ack_ranges.push_back(range);
            previous_smallest = range.smallest;
        }
        if (frame.type == quic_frame_type::ack_ecn) {
            frame.ect0 = read_varint_value(cursor, "QUIC ACK ECT0 truncated");
            frame.ect1 = read_varint_value(cursor, "QUIC ACK ECT1 truncated");
            frame.ce = read_varint_value(cursor, "QUIC ACK CE truncated");
        }
        return frame;
    }

    void encode_stream_frame(byte_vector& out, const quic_frame& frame) {
        uint64_t wire_type = 0x08;
        if (frame.has_offset) {
            wire_type |= 0x04;
        }
        if (frame.has_length) {
            wire_type |= 0x02;
        }
        if (frame.fin) {
            wire_type |= 0x01;
        }
        out.push_back(static_cast<byte_t>(wire_type));
        quic_varint_encode(out, frame.stream_id);
        if (frame.has_offset) {
            quic_varint_encode(out, frame.offset.bytes());
        }
        if (frame.has_length) {
            quic_varint_encode(out, static_cast<uint64_t>(frame.data.size()));
        }
        append_vector(out, frame.data);
    }

    quic_frame decode_stream_frame(uint64_t raw_type, byte_cursor& cursor) {
        quic_frame frame;
        frame.type = quic_frame_type::stream;
        frame.raw_type = raw_type;
        frame.has_offset = (raw_type & 0x04) != 0;
        frame.has_length = (raw_type & 0x02) != 0;
        frame.fin = (raw_type & 0x01) != 0;
        frame.stream_id = read_varint_value(cursor, "QUIC STREAM stream ID truncated");
        if (frame.has_offset) {
            frame.offset = byte_size{read_varint_value(cursor, "QUIC STREAM offset truncated")};
        }
        if (frame.has_length) {
            frame.data = read_length_prefixed_value(cursor, "QUIC STREAM length truncated");
        } else {
            frame.data = read_remaining_value(cursor);
        }
        return frame;
    }
} // namespace


size_t quic_varint_encoded_size(uint64_t value) {
    if (value < (1ULL << 6)) {
        return 1;
    }
    if (value < (1ULL << 14)) {
        return 2;
    }
    if (value < (1ULL << 30)) {
        return 4;
    }
    if (value <= quic_varint_max) {
        return 8;
    }
    throw_protocol_error("QUIC varint value exceeds 2^62-1");
}

void quic_varint_encode(byte_vector& out, uint64_t value) {
    const size_t length = quic_varint_encoded_size(value);
    switch (length) {
        case 1:
            out.push_back(static_cast<byte_t>(value));
            break;
        case 2:
            out.push_back(static_cast<byte_t>(0x40 | ((value >> 8) & 0x3F)));
            out.push_back(static_cast<byte_t>(value & 0xFF));
            break;
        case 4:
            out.push_back(static_cast<byte_t>(0x80 | ((value >> 24) & 0x3F)));
            out.push_back(static_cast<byte_t>((value >> 16) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 8) & 0xFF));
            out.push_back(static_cast<byte_t>(value & 0xFF));
            break;
        default:
            out.push_back(static_cast<byte_t>(0xC0 | ((value >> 56) & 0x3F)));
            out.push_back(static_cast<byte_t>((value >> 48) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 40) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 32) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 24) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 16) & 0xFF));
            out.push_back(static_cast<byte_t>((value >> 8) & 0xFF));
            out.push_back(static_cast<byte_t>(value & 0xFF));
            break;
    }
}

byte_vector quic_varint_encode(uint64_t value) {
    byte_vector out;
    quic_varint_encode(out, value);
    return out;
}

optional<uint64_t> quic_varint_decode(byte_cursor& cursor) {
    const size_t remaining = cursor.remaining();
    if (remaining == 0) {
        return none;
    }
    const auto* data = cursor.data() + cursor.consumed_bytes();
    const auto length = static_cast<size_t>(1) << (data[0] >> 6);
    if (remaining < length) {
        return none;
    }
    uint64_t value = data[0] & 0x3F;
    for (size_t i = 1; i < length; ++i) {
        value = (value << 8) | data[i];
    }
    cursor.skip(length);
    return value;
}

optional<uint64_t> quic_varint_decode(const_byte_view data, size_t& offset) {
    if (offset >= data.size()) {
        return none;
    }
    const byte_t* bytes = data.data() + offset;
    const size_t remaining = data.size() - offset;
    const size_t length = static_cast<size_t>(1) << (bytes[0] >> 6);
    if (remaining < length) {
        return none;
    }
    uint64_t value = bytes[0] & 0x3F;
    for (size_t i = 1; i < length; ++i) {
        value = (value << 8) | bytes[i];
    }
    offset += length;
    return value;
}

size_t quic_packet_number_length(uint64_t packet_number, optional<uint64_t> largest_acknowledged) {
    if (packet_number > quic_varint_max) {
        throw_protocol_error("QUIC packet number exceeds 2^62-1");
    }
    uint64_t unacknowledged = 0;
    if (largest_acknowledged) {
        if (packet_number < *largest_acknowledged) {
            throw_protocol_error("QUIC packet number is less than largest acknowledged");
        }
        unacknowledged = packet_number - *largest_acknowledged;
        if (unacknowledged == 0) {
            throw_protocol_error("QUIC packet number is already acknowledged");
        }
    } else {
        unacknowledged = packet_number + 1;
    }
    if (unacknowledged <= (1ULL << 7)) {
        return 1;
    }
    if (unacknowledged <= (1ULL << 15)) {
        return 2;
    }
    if (unacknowledged <= (1ULL << 23)) {
        return 3;
    }
    return 4;
}

uint64_t quic_decode_packet_number(uint64_t largest_acknowledged, uint64_t truncated_packet_number,
                                   size_t packet_number_length) {
    validate_packet_number_length(packet_number_length);
    if (largest_acknowledged > quic_varint_max) {
        throw_protocol_error("QUIC largest acknowledged packet number exceeds 2^62-1");
    }
    const auto window = static_cast<uint64_t>(1) << (8 * packet_number_length);
    if (truncated_packet_number >= window) {
        throw_protocol_error("QUIC truncated packet number does not fit packet number length");
    }
    const auto mask = window - 1;
    const auto expected = static_cast<int64_t>(largest_acknowledged) + 1;
    auto candidate = static_cast<int64_t>((static_cast<uint64_t>(expected) & ~mask) | truncated_packet_number);
    const auto half_window = static_cast<int64_t>(window / 2);
    const auto largest_valid = static_cast<int64_t>((static_cast<uint64_t>(1) << 62) - window);
    if (candidate <= expected - half_window && candidate < largest_valid) {
        candidate += static_cast<int64_t>(window);
    } else if (candidate > expected + half_window && candidate >= static_cast<int64_t>(window)) {
        candidate -= static_cast<int64_t>(window);
    }
    return static_cast<uint64_t>(candidate);
}

void quic_encode_packet_number(byte_vector& out, uint64_t packet_number, size_t packet_number_length) {
    append_packet_number(out, packet_number, packet_number_length);
}

byte_vector quic_encode_packet_number(uint64_t packet_number, size_t packet_number_length) {
    byte_vector out;
    append_packet_number(out, packet_number, packet_number_length);
    return out;
}

byte_vector quic_encode_long_header(const quic_long_header& header, size_t payload_length) {
    validate_connection_id_size(header.destination_connection_id.size(),
                                "QUIC destination connection ID exceeds 20 bytes");
    validate_connection_id_size(header.source_connection_id.size(), "QUIC source connection ID exceeds 20 bytes");
    validate_packet_number_length(header.packet_number_length);
    if (static_cast<uint64_t>(header.token.size()) > quic_varint_max) {
        throw_protocol_error("QUIC Initial token exceeds varint limit");
    }
    const bool is_retry = header.type == quic_long_packet_type::retry;
    uint64_t length_field = 0;
    if (!is_retry) {
        const auto packet_number_length = static_cast<uint64_t>(header.packet_number_length);
        const auto payload = static_cast<uint64_t>(payload_length);
        if (payload > quic_varint_max - packet_number_length) {
            throw_protocol_error("QUIC long header length exceeds varint limit");
        }
        length_field = packet_number_length + payload;
    }
    byte_vector out;
    const auto first =
            static_cast<byte_t>(0x80 | (header.fixed_bit ? 0x40 : 0x00) | (static_cast<uint8_t>(header.type) << 4) |
                                (static_cast<uint8_t>(header.reserved_bits & 0x03) << 2) |
                                static_cast<uint8_t>(header.packet_number_length - 1));
    out.push_back(first);
    append_be32(out, header.version);
    out.push_back(static_cast<byte_t>(header.destination_connection_id.size()));
    append_vector(out, header.destination_connection_id);
    out.push_back(static_cast<byte_t>(header.source_connection_id.size()));
    append_vector(out, header.source_connection_id);
    if (header.type == quic_long_packet_type::initial) {
        quic_varint_encode(out, static_cast<uint64_t>(header.token.size()));
        append_vector(out, header.token);
    }
    if (is_retry) {
        append_vector(out, header.retry_token);
        if (header.retry_integrity_tag.empty()) {
            for (size_t i = 0; i < quic_retry_integrity_tag_size; ++i) {
                out.push_back(0);
            }
        } else {
            if (header.retry_integrity_tag.size() != quic_retry_integrity_tag_size) {
                throw_protocol_error("QUIC Retry integrity tag must be 16 bytes");
            }
            append_vector(out, header.retry_integrity_tag);
        }
    } else {
        quic_varint_encode(out, length_field);
        append_packet_number(out, header.packet_number, header.packet_number_length);
    }
    return out;
}

quic_long_header quic_decode_long_header(byte_cursor& cursor) {
    const byte_t first = read_byte_value(cursor, "QUIC long header truncated");
    if ((first & 0x80) == 0) {
        throw_protocol_error("QUIC packet does not have a long header");
    }
    quic_long_header header;
    header.fixed_bit = (first & 0x40) != 0;
    header.type = static_cast<quic_long_packet_type>((first >> 4) & 0x03);
    header.reserved_bits = static_cast<uint8_t>((first >> 2) & 0x03);
    header.packet_number_length = static_cast<size_t>(first & 0x03) + 1;
    header.version = read_be32_value(cursor, "QUIC long header version truncated");
    const size_t destination_connection_id_length = read_byte_value(cursor, "QUIC long header DCID length truncated");
    validate_connection_id_size(destination_connection_id_length, "QUIC destination connection ID exceeds 20 bytes");
    header.destination_connection_id =
            read_vector_value(cursor, destination_connection_id_length, "QUIC destination connection ID truncated");
    const size_t source_connection_id_length = read_byte_value(cursor, "QUIC long header SCID length truncated");
    validate_connection_id_size(source_connection_id_length, "QUIC source connection ID exceeds 20 bytes");
    header.source_connection_id =
            read_vector_value(cursor, source_connection_id_length, "QUIC source connection ID truncated");
    if (header.type == quic_long_packet_type::initial) {
        const uint64_t token_length = read_varint_value(cursor, "QUIC Initial token length truncated");
        if (token_length > cursor.remaining()) {
            throw_protocol_error("QUIC Initial token truncated");
        }
        header.token = read_vector_value(cursor, static_cast<size_t>(token_length), "QUIC Initial token truncated");
    }
    if (header.type == quic_long_packet_type::retry) {
        if (cursor.remaining() < quic_retry_integrity_tag_size) {
            throw_protocol_error("QUIC Retry packet is truncated");
        }
        const size_t retry_token_length = cursor.remaining() - quic_retry_integrity_tag_size;
        header.retry_token = read_vector_value(cursor, retry_token_length, "QUIC Retry token truncated");
        header.retry_integrity_tag =
                read_vector_value(cursor, quic_retry_integrity_tag_size, "QUIC Retry integrity tag truncated");
        return header;
    }
    header.length = read_varint_value(cursor, "QUIC long header length truncated");
    if (header.length < header.packet_number_length) {
        throw_protocol_error("QUIC long header length is smaller than packet number length");
    }
    if (cursor.remaining() < header.length) {
        throw_protocol_error("QUIC long header packet is truncated");
    }
    header.packet_number = read_packet_number_value(cursor, header.packet_number_length);
    return header;
}

byte_vector quic_encode_short_header(const quic_short_header& header) {
    validate_connection_id_size(header.destination_connection_id.size(),
                                "QUIC destination connection ID exceeds 20 bytes");
    validate_packet_number_length(header.packet_number_length);
    byte_vector out;
    const auto first = static_cast<byte_t>((header.fixed_bit ? 0x40 : 0x00) | (header.spin_bit ? 0x20 : 0x00) |
                                           (static_cast<uint8_t>(header.reserved_bits & 0x03) << 3) |
                                           (header.key_phase ? 0x04 : 0x00) |
                                           static_cast<uint8_t>(header.packet_number_length - 1));
    out.push_back(first);
    append_vector(out, header.destination_connection_id);
    append_packet_number(out, header.packet_number, header.packet_number_length);
    return out;
}

quic_short_header quic_decode_short_header(byte_cursor& cursor, size_t destination_connection_id_length) {
    validate_connection_id_size(destination_connection_id_length, "QUIC destination connection ID exceeds 20 bytes");
    const byte_t first = read_byte_value(cursor, "QUIC short header truncated");
    if ((first & 0x80) != 0) {
        throw_protocol_error("QUIC packet does not have a short header");
    }
    quic_short_header header;
    header.fixed_bit = (first & 0x40) != 0;
    header.spin_bit = (first & 0x20) != 0;
    header.reserved_bits = static_cast<uint8_t>((first >> 3) & 0x03);
    header.key_phase = (first & 0x04) != 0;
    header.packet_number_length = static_cast<size_t>(first & 0x03) + 1;
    header.destination_connection_id =
            read_vector_value(cursor, destination_connection_id_length, "QUIC destination connection ID truncated");
    header.packet_number = read_packet_number_value(cursor, header.packet_number_length);
    return header;
}

void quic_encode_frame(byte_vector& out, const quic_frame& frame) {
    switch (frame.type) {
        case quic_frame_type::padding: {
            if (frame.padding_count == 0) {
                throw_protocol_error("QUIC PADDING frame count must not be zero");
            }
            const auto count = static_cast<size_t>(frame.padding_count);
            if (static_cast<uint64_t>(count) != frame.padding_count) {
                throw_protocol_error("QUIC PADDING frame count is too large");
            }
            out.reserve(out.size() + count);
            out.insert(out.end(), count, static_cast<byte_t>(0));
            break;
        }
        case quic_frame_type::ping:
            out.push_back(0x01);
            break;
        case quic_frame_type::ack:
        case quic_frame_type::ack_ecn:
            encode_ack_frame(out, frame);
            break;
        case quic_frame_type::reset_stream:
            out.push_back(0x04);
            quic_varint_encode(out, frame.stream_id);
            quic_varint_encode(out, frame.application_error_code);
            quic_varint_encode(out, frame.final_size.bytes());
            break;
        case quic_frame_type::stop_sending:
            out.push_back(0x05);
            quic_varint_encode(out, frame.stream_id);
            quic_varint_encode(out, frame.application_error_code);
            break;
        case quic_frame_type::crypto:
            out.push_back(0x06);
            quic_varint_encode(out, frame.offset.bytes());
            quic_varint_encode(out, static_cast<uint64_t>(frame.data.size()));
            append_vector(out, frame.data);
            break;
        case quic_frame_type::new_token:
            out.push_back(0x07);
            quic_varint_encode(out, static_cast<uint64_t>(frame.data.size()));
            append_vector(out, frame.data);
            break;
        case quic_frame_type::stream:
            encode_stream_frame(out, frame);
            break;
        case quic_frame_type::max_data:
            out.push_back(0x10);
            quic_varint_encode(out, frame.maximum_data);
            break;
        case quic_frame_type::max_stream_data:
            out.push_back(0x11);
            quic_varint_encode(out, frame.stream_id);
            quic_varint_encode(out, frame.maximum_stream_data);
            break;
        case quic_frame_type::max_streams_bidi:
            out.push_back(0x12);
            quic_varint_encode(out, frame.maximum_streams);
            break;
        case quic_frame_type::max_streams_uni:
            out.push_back(0x13);
            quic_varint_encode(out, frame.maximum_streams);
            break;
        case quic_frame_type::data_blocked:
            out.push_back(0x14);
            quic_varint_encode(out, frame.data_limit);
            break;
        case quic_frame_type::stream_data_blocked:
            out.push_back(0x15);
            quic_varint_encode(out, frame.stream_id);
            quic_varint_encode(out, frame.stream_data_limit);
            break;
        case quic_frame_type::streams_blocked_bidi:
            out.push_back(0x16);
            quic_varint_encode(out, frame.streams_limit);
            break;
        case quic_frame_type::streams_blocked_uni:
            out.push_back(0x17);
            quic_varint_encode(out, frame.streams_limit);
            break;
        case quic_frame_type::new_connection_id:
            if (frame.retire_prior_to > frame.sequence_number) {
                throw_protocol_error("QUIC NEW_CONNECTION_ID retire_prior_to exceeds sequence number");
            }
            if (frame.connection_id.empty() || frame.connection_id.size() > quic_max_connection_id_length) {
                throw_protocol_error("QUIC NEW_CONNECTION_ID connection ID must be in 1..20 bytes");
            }
            if (frame.stateless_reset_token.size() != quic_stateless_reset_token_size) {
                throw_protocol_error("QUIC NEW_CONNECTION_ID stateless reset token must be 16 bytes");
            }
            out.push_back(0x18);
            quic_varint_encode(out, frame.sequence_number);
            quic_varint_encode(out, frame.retire_prior_to);
            out.push_back(static_cast<byte_t>(frame.connection_id.size()));
            append_vector(out, frame.connection_id);
            append_vector(out, frame.stateless_reset_token);
            break;
        case quic_frame_type::retire_connection_id:
            out.push_back(0x19);
            quic_varint_encode(out, frame.sequence_number);
            break;
        case quic_frame_type::path_challenge:
        case quic_frame_type::path_response:
            if (frame.data.size() != 8) {
                throw_protocol_error("QUIC path validation frame payload must be 8 bytes");
            }
            out.push_back(frame.type == quic_frame_type::path_challenge ? 0x1a : 0x1b);
            append_vector(out, frame.data);
            break;
        case quic_frame_type::connection_close_transport:
            out.push_back(0x1c);
            quic_varint_encode(out, frame.error_code);
            quic_varint_encode(out, frame.closing_frame_type);
            quic_varint_encode(out, static_cast<uint64_t>(frame.reason_phrase.size()));
            append_vector(out, frame.reason_phrase);
            break;
        case quic_frame_type::connection_close_application:
            out.push_back(0x1d);
            quic_varint_encode(out, frame.error_code);
            quic_varint_encode(out, static_cast<uint64_t>(frame.reason_phrase.size()));
            append_vector(out, frame.reason_phrase);
            break;
        case quic_frame_type::handshake_done:
            out.push_back(0x1e);
            break;
        case quic_frame_type::datagram:
            out.push_back(0x30);
            append_vector(out, frame.data);
            break;
        case quic_frame_type::datagram_with_length:
            out.push_back(0x31);
            quic_varint_encode(out, static_cast<uint64_t>(frame.data.size()));
            append_vector(out, frame.data);
            break;
        case quic_frame_type::unknown:
            quic_varint_encode(out, frame.raw_type);
            append_vector(out, frame.data);
            break;
        default:
            throw_protocol_error("QUIC frame type cannot be encoded");
    }
}

byte_vector quic_encode_frame(const quic_frame& frame) {
    byte_vector out;
    quic_encode_frame(out, frame);
    return out;
}

quic_frame quic_decode_frame(byte_cursor& cursor) {
    const uint64_t raw_type = read_varint_value(cursor, "QUIC frame type truncated");
    if (raw_type == 0x00) {
        quic_frame frame;
        frame.type = quic_frame_type::padding;
        frame.raw_type = raw_type;
        frame.padding_count = 1;
        while (!cursor.exhausted()) {
            const auto next = cursor.peek_byte();
            if (!next || *next != 0x00) {
                break;
            }
            cursor.skip(1);
            ++frame.padding_count;
        }
        return frame;
    }
    if (raw_type >= 0x08 && raw_type <= 0x0F) {
        return decode_stream_frame(raw_type, cursor);
    }
    switch (raw_type) {
        case 0x01: {
            quic_frame frame;
            frame.type = quic_frame_type::ping;
            frame.raw_type = raw_type;
            return frame;
        }
        case 0x02:
        case 0x03:
            return decode_ack_frame(raw_type, cursor);
        case 0x04: {
            quic_frame frame;
            frame.type = quic_frame_type::reset_stream;
            frame.raw_type = raw_type;
            frame.stream_id = read_varint_value(cursor, "QUIC RESET_STREAM stream ID truncated");
            frame.application_error_code = read_varint_value(cursor, "QUIC RESET_STREAM error code truncated");
            frame.final_size = byte_size{read_varint_value(cursor, "QUIC RESET_STREAM final size truncated")};
            return frame;
        }
        case 0x05: {
            quic_frame frame;
            frame.type = quic_frame_type::stop_sending;
            frame.raw_type = raw_type;
            frame.stream_id = read_varint_value(cursor, "QUIC STOP_SENDING stream ID truncated");
            frame.application_error_code = read_varint_value(cursor, "QUIC STOP_SENDING error code truncated");
            return frame;
        }
        case 0x06: {
            quic_frame frame;
            frame.type = quic_frame_type::crypto;
            frame.raw_type = raw_type;
            frame.offset = byte_size{read_varint_value(cursor, "QUIC CRYPTO offset truncated")};
            frame.data = read_length_prefixed_value(cursor, "QUIC CRYPTO data truncated");
            return frame;
        }
        case 0x07: {
            quic_frame frame;
            frame.type = quic_frame_type::new_token;
            frame.raw_type = raw_type;
            frame.data = read_length_prefixed_value(cursor, "QUIC NEW_TOKEN token truncated");
            return frame;
        }
        case 0x10: {
            quic_frame frame;
            frame.type = quic_frame_type::max_data;
            frame.raw_type = raw_type;
            frame.maximum_data = read_varint_value(cursor, "QUIC MAX_DATA value truncated");
            return frame;
        }
        case 0x11: {
            quic_frame frame;
            frame.type = quic_frame_type::max_stream_data;
            frame.raw_type = raw_type;
            frame.stream_id = read_varint_value(cursor, "QUIC MAX_STREAM_DATA stream ID truncated");
            frame.maximum_stream_data = read_varint_value(cursor, "QUIC MAX_STREAM_DATA value truncated");
            return frame;
        }
        case 0x12:
        case 0x13: {
            quic_frame frame;
            frame.type = raw_type == 0x12 ? quic_frame_type::max_streams_bidi : quic_frame_type::max_streams_uni;
            frame.raw_type = raw_type;
            frame.maximum_streams = read_varint_value(cursor, "QUIC MAX_STREAMS value truncated");
            return frame;
        }
        case 0x14: {
            quic_frame frame;
            frame.type = quic_frame_type::data_blocked;
            frame.raw_type = raw_type;
            frame.data_limit = read_varint_value(cursor, "QUIC DATA_BLOCKED limit truncated");
            return frame;
        }
        case 0x15: {
            quic_frame frame;
            frame.type = quic_frame_type::stream_data_blocked;
            frame.raw_type = raw_type;
            frame.stream_id = read_varint_value(cursor, "QUIC STREAM_DATA_BLOCKED stream ID truncated");
            frame.stream_data_limit = read_varint_value(cursor, "QUIC STREAM_DATA_BLOCKED limit truncated");
            return frame;
        }
        case 0x16:
        case 0x17: {
            quic_frame frame;
            frame.type =
                    raw_type == 0x16 ? quic_frame_type::streams_blocked_bidi : quic_frame_type::streams_blocked_uni;
            frame.raw_type = raw_type;
            frame.streams_limit = read_varint_value(cursor, "QUIC STREAMS_BLOCKED limit truncated");
            return frame;
        }
        case 0x18: {
            quic_frame frame;
            frame.type = quic_frame_type::new_connection_id;
            frame.raw_type = raw_type;
            frame.sequence_number = read_varint_value(cursor, "QUIC NEW_CONNECTION_ID sequence number truncated");
            frame.retire_prior_to = read_varint_value(cursor, "QUIC NEW_CONNECTION_ID retire_prior_to truncated");
            if (frame.retire_prior_to > frame.sequence_number) {
                throw_protocol_error("QUIC NEW_CONNECTION_ID retire_prior_to exceeds sequence number");
            }
            const size_t connection_id_length =
                    read_byte_value(cursor, "QUIC NEW_CONNECTION_ID connection ID length truncated");
            if (connection_id_length < 1 || connection_id_length > quic_max_connection_id_length) {
                throw_protocol_error("QUIC NEW_CONNECTION_ID connection ID length must be in 1..20");
            }
            frame.connection_id =
                    read_vector_value(cursor, connection_id_length, "QUIC NEW_CONNECTION_ID connection ID truncated");
            frame.stateless_reset_token = read_vector_value(cursor, quic_stateless_reset_token_size,
                                                            "QUIC NEW_CONNECTION_ID stateless reset token truncated");
            return frame;
        }
        case 0x19: {
            quic_frame frame;
            frame.type = quic_frame_type::retire_connection_id;
            frame.raw_type = raw_type;
            frame.sequence_number = read_varint_value(cursor, "QUIC RETIRE_CONNECTION_ID sequence number truncated");
            return frame;
        }
        case 0x1a:
        case 0x1b: {
            quic_frame frame;
            frame.type = raw_type == 0x1a ? quic_frame_type::path_challenge : quic_frame_type::path_response;
            frame.raw_type = raw_type;
            frame.data = read_vector_value(cursor, 8, "QUIC path validation payload truncated");
            return frame;
        }
        case 0x1c: {
            quic_frame frame;
            frame.type = quic_frame_type::connection_close_transport;
            frame.raw_type = raw_type;
            frame.error_code = read_varint_value(cursor, "QUIC CONNECTION_CLOSE error code truncated");
            frame.closing_frame_type = read_varint_value(cursor, "QUIC CONNECTION_CLOSE frame type truncated");
            frame.reason_phrase = read_length_prefixed_value(cursor, "QUIC CONNECTION_CLOSE reason truncated");
            return frame;
        }
        case 0x1d: {
            quic_frame frame;
            frame.type = quic_frame_type::connection_close_application;
            frame.raw_type = raw_type;
            frame.error_code = read_varint_value(cursor, "QUIC CONNECTION_CLOSE error code truncated");
            frame.reason_phrase = read_length_prefixed_value(cursor, "QUIC CONNECTION_CLOSE reason truncated");
            return frame;
        }
        case 0x1e: {
            quic_frame frame;
            frame.type = quic_frame_type::handshake_done;
            frame.raw_type = raw_type;
            return frame;
        }
        case 0x30: {
            quic_frame frame;
            frame.type = quic_frame_type::datagram;
            frame.raw_type = raw_type;
            frame.data = read_remaining_value(cursor);
            return frame;
        }
        case 0x31: {
            quic_frame frame;
            frame.type = quic_frame_type::datagram_with_length;
            frame.raw_type = raw_type;
            frame.data = read_length_prefixed_value(cursor, "QUIC DATAGRAM length truncated");
            return frame;
        }
        default: {
            quic_frame frame;
            frame.type = quic_frame_type::unknown;
            frame.raw_type = raw_type;
            frame.data = read_remaining_value(cursor);
            return frame;
        }
    }
}

vector<quic_frame> quic_decode_frames(const_byte_view payload) {
    vector<quic_frame> frames;
    byte_cursor cursor(payload);
    while (!cursor.exhausted()) {
        frames.push_back(quic_decode_frame(cursor));
    }
    return frames;
}

string_view quic_frame_type_name(quic_frame_type type) noexcept {
    switch (type) {
        case quic_frame_type::padding:
            return "PADDING";
        case quic_frame_type::ping:
            return "PING";
        case quic_frame_type::ack:
            return "ACK";
        case quic_frame_type::ack_ecn:
            return "ACK_ECN";
        case quic_frame_type::reset_stream:
            return "RESET_STREAM";
        case quic_frame_type::stop_sending:
            return "STOP_SENDING";
        case quic_frame_type::crypto:
            return "CRYPTO";
        case quic_frame_type::new_token:
            return "NEW_TOKEN";
        case quic_frame_type::stream:
            return "STREAM";
        case quic_frame_type::max_data:
            return "MAX_DATA";
        case quic_frame_type::max_stream_data:
            return "MAX_STREAM_DATA";
        case quic_frame_type::max_streams_bidi:
            return "MAX_STREAMS_BIDI";
        case quic_frame_type::max_streams_uni:
            return "MAX_STREAMS_UNI";
        case quic_frame_type::data_blocked:
            return "DATA_BLOCKED";
        case quic_frame_type::stream_data_blocked:
            return "STREAM_DATA_BLOCKED";
        case quic_frame_type::streams_blocked_bidi:
            return "STREAMS_BLOCKED_BIDI";
        case quic_frame_type::streams_blocked_uni:
            return "STREAMS_BLOCKED_UNI";
        case quic_frame_type::new_connection_id:
            return "NEW_CONNECTION_ID";
        case quic_frame_type::retire_connection_id:
            return "RETIRE_CONNECTION_ID";
        case quic_frame_type::path_challenge:
            return "PATH_CHALLENGE";
        case quic_frame_type::path_response:
            return "PATH_RESPONSE";
        case quic_frame_type::connection_close_transport:
            return "CONNECTION_CLOSE_TRANSPORT";
        case quic_frame_type::connection_close_application:
            return "CONNECTION_CLOSE_APPLICATION";
        case quic_frame_type::handshake_done:
            return "HANDSHAKE_DONE";
        case quic_frame_type::datagram:
            return "DATAGRAM";
        case quic_frame_type::datagram_with_length:
            return "DATAGRAM_LEN";
        default:
            return "UNKNOWN";
    }
}

byte_vector quic_encode_transport_parameters(const quic_transport_parameters& parameters) {
    validate_connection_id_size(parameters.original_destination_connection_id.size(),
                                "QUIC original_destination_connection_id exceeds 20 bytes");
    validate_connection_id_size(parameters.initial_source_connection_id.size(),
                                "QUIC initial_source_connection_id exceeds 20 bytes");
    validate_connection_id_size(parameters.retry_source_connection_id.size(),
                                "QUIC retry_source_connection_id exceeds 20 bytes");
    if (parameters.max_udp_payload_size < quic_min_initial_udp_payload_size) {
        throw_protocol_error("QUIC max_udp_payload_size must be at least 1200");
    }
    if (parameters.ack_delay_exponent > quic_max_ack_delay_exponent) {
        throw_protocol_error("QUIC ack_delay_exponent must not exceed 20");
    }
    if (parameters.max_ack_delay >= quic_max_ack_delay) {
        throw_protocol_error("QUIC max_ack_delay must be less than 16384");
    }
    if (parameters.active_connection_id_limit < quic_default_active_connection_id_limit) {
        throw_protocol_error("QUIC active_connection_id_limit must be at least 2");
    }
    if (parameters.initial_max_streams_bidi > quic_max_stream_count ||
        parameters.initial_max_streams_uni > quic_max_stream_count) {
        throw_protocol_error("QUIC initial_max_streams must not exceed 2^60");
    }
    if (!parameters.stateless_reset_token.empty() &&
        parameters.stateless_reset_token.size() != quic_stateless_reset_token_size) {
        throw_protocol_error("QUIC stateless_reset_token must be 16 bytes");
    }
    byte_vector out;
    if (!parameters.original_destination_connection_id.empty()) {
        append_transport_parameter(out, 0x00,
                                   const_byte_view(parameters.original_destination_connection_id.data(),
                                                   parameters.original_destination_connection_id.size()));
    }
    if (parameters.max_idle_timeout.count() != 0) {
        append_transport_parameter_varint(out, 0x01, parameters.max_idle_timeout.count());
    }
    if (!parameters.stateless_reset_token.empty()) {
        append_transport_parameter(
                out, 0x02,
                const_byte_view(parameters.stateless_reset_token.data(), parameters.stateless_reset_token.size()));
    }
    if (parameters.max_udp_payload_size != quic_default_max_udp_payload_size) {
        append_transport_parameter_varint(out, 0x03, parameters.max_udp_payload_size);
    }
    if (parameters.initial_max_data != 0) {
        append_transport_parameter_varint(out, 0x04, parameters.initial_max_data);
    }
    if (parameters.initial_max_stream_data_bidi_local != 0) {
        append_transport_parameter_varint(out, 0x05, parameters.initial_max_stream_data_bidi_local);
    }
    if (parameters.initial_max_stream_data_bidi_remote != 0) {
        append_transport_parameter_varint(out, 0x06, parameters.initial_max_stream_data_bidi_remote);
    }
    if (parameters.initial_max_stream_data_uni != 0) {
        append_transport_parameter_varint(out, 0x07, parameters.initial_max_stream_data_uni);
    }
    if (parameters.initial_max_streams_bidi != 0) {
        append_transport_parameter_varint(out, 0x08, parameters.initial_max_streams_bidi);
    }
    if (parameters.initial_max_streams_uni != 0) {
        append_transport_parameter_varint(out, 0x09, parameters.initial_max_streams_uni);
    }
    if (parameters.ack_delay_exponent != quic_default_ack_delay_exponent) {
        append_transport_parameter_varint(out, 0x0a, parameters.ack_delay_exponent);
    }
    if (parameters.max_ack_delay != quic_default_max_ack_delay) {
        append_transport_parameter_varint(out, 0x0b, parameters.max_ack_delay.count());
    }
    if (parameters.disable_active_migration) {
        append_transport_parameter(out, 0x0c, const_byte_view());
    }
    if (parameters.has_preferred_address) {
        const byte_vector encoded = encode_preferred_address(parameters.preferred_address);
        append_transport_parameter(out, 0x0d, const_byte_view(encoded.data(), encoded.size()));
    }
    if (parameters.active_connection_id_limit != quic_default_active_connection_id_limit) {
        append_transport_parameter_varint(out, 0x0e, parameters.active_connection_id_limit);
    }
    if (!parameters.initial_source_connection_id.empty()) {
        append_transport_parameter(out, 0x0f,
                                   const_byte_view(parameters.initial_source_connection_id.data(),
                                                   parameters.initial_source_connection_id.size()));
    }
    if (!parameters.retry_source_connection_id.empty()) {
        append_transport_parameter(out, 0x10,
                                   const_byte_view(parameters.retry_source_connection_id.data(),
                                                   parameters.retry_source_connection_id.size()));
    }
    vector<uint64_t> extension_ids;
    for (size_t i = 0; i < parameters.extensions.size(); ++i) {
        const quic_transport_parameter_extension& extension = parameters.extensions[i];
        if (extension.id <= 0x10) {
            throw_protocol_error("QUIC transport parameter extension uses a reserved identifier");
        }
        for (size_t j = 0; j < extension_ids.size(); ++j) {
            if (extension_ids[j] == extension.id) {
                throw_protocol_error("QUIC transport parameter extension identifier is duplicated");
            }
        }
        extension_ids.push_back(extension.id);
        append_transport_parameter(out, extension.id, const_byte_view(extension.value.data(), extension.value.size()));
    }
    return out;
}

quic_transport_parameters quic_decode_transport_parameters(const_byte_view data) {
    quic_transport_parameters parameters;
    byte_cursor cursor(data);
    bool seen_known[0x11] = {};
    vector<uint64_t> seen_extensions;
    while (!cursor.exhausted()) {
        const uint64_t id = read_varint_value(cursor, "QUIC transport parameter identifier truncated");
        if (id <= 0x10) {
            if (seen_known[id]) {
                throw_protocol_error("QUIC transport parameter is duplicated");
            }
            seen_known[id] = true;
        } else {
            for (size_t i = 0; i < seen_extensions.size(); ++i) {
                if (seen_extensions[i] == id) {
                    throw_protocol_error("QUIC transport parameter is duplicated");
                }
            }
            seen_extensions.push_back(id);
        }
        const uint64_t length = read_varint_value(cursor, "QUIC transport parameter length truncated");
        if (length > cursor.remaining()) {
            throw_protocol_error("QUIC transport parameter value truncated");
        }
        const_byte_view value =
                read_view_value(cursor, static_cast<size_t>(length), "QUIC transport parameter value truncated");
        switch (id) {
            case 0x00:
                validate_connection_id_size(value.size(), "QUIC original_destination_connection_id exceeds 20 bytes");
                parameters.original_destination_connection_id.reserve(value.size());
                for (size_t i = 0; i < value.size(); ++i) {
                    parameters.original_destination_connection_id.push_back(value[i]);
                }
                break;
            case 0x01:
                parameters.max_idle_timeout =
                        decode_parameter_varint(value, "QUIC max_idle_timeout is not a valid varint");
                break;
            case 0x02:
                if (value.size() != quic_stateless_reset_token_size) {
                    throw_protocol_error("QUIC stateless_reset_token must be 16 bytes");
                }
                parameters.stateless_reset_token.reserve(quic_stateless_reset_token_size);
                for (size_t i = 0; i < quic_stateless_reset_token_size; ++i) {
                    parameters.stateless_reset_token.push_back(value[i]);
                }
                break;
            case 0x03:
                parameters.max_udp_payload_size =
                        decode_parameter_varint(value, "QUIC max_udp_payload_size is not a valid varint");
                if (parameters.max_udp_payload_size < quic_min_initial_udp_payload_size) {
                    throw_protocol_error("QUIC max_udp_payload_size must be at least 1200");
                }
                break;
            case 0x04:
                parameters.initial_max_data =
                        decode_parameter_varint(value, "QUIC initial_max_data is not a valid varint");
                break;
            case 0x05:
                parameters.initial_max_stream_data_bidi_local =
                        decode_parameter_varint(value, "QUIC initial_max_stream_data_bidi_local is not a valid varint");
                break;
            case 0x06:
                parameters.initial_max_stream_data_bidi_remote = decode_parameter_varint(
                        value, "QUIC initial_max_stream_data_bidi_remote is not a valid varint");
                break;
            case 0x07:
                parameters.initial_max_stream_data_uni =
                        decode_parameter_varint(value, "QUIC initial_max_stream_data_uni is not a valid varint");
                break;
            case 0x08:
                parameters.initial_max_streams_bidi =
                        decode_parameter_varint(value, "QUIC initial_max_streams_bidi is not a valid varint");
                if (parameters.initial_max_streams_bidi > quic_max_stream_count) {
                    throw_protocol_error("QUIC initial_max_streams_bidi must not exceed 2^60");
                }
                break;
            case 0x09:
                parameters.initial_max_streams_uni =
                        decode_parameter_varint(value, "QUIC initial_max_streams_uni is not a valid varint");
                if (parameters.initial_max_streams_uni > quic_max_stream_count) {
                    throw_protocol_error("QUIC initial_max_streams_uni must not exceed 2^60");
                }
                break;
            case 0x0a:
                parameters.ack_delay_exponent =
                        decode_parameter_varint(value, "QUIC ack_delay_exponent is not a valid varint");
                if (parameters.ack_delay_exponent > quic_max_ack_delay_exponent) {
                    throw_protocol_error("QUIC ack_delay_exponent must not exceed 20");
                }
                break;
            case 0x0b:
                parameters.max_ack_delay = decode_parameter_varint(value, "QUIC max_ack_delay is not a valid varint");
                if (parameters.max_ack_delay >= quic_max_ack_delay) {
                    throw_protocol_error("QUIC max_ack_delay must be less than 16384");
                }
                break;
            case 0x0c:
                if (!value.empty()) {
                    throw_protocol_error("QUIC disable_active_migration must be zero length");
                }
                parameters.disable_active_migration = true;
                break;
            case 0x0d:
                parameters.preferred_address = decode_preferred_address(value);
                parameters.has_preferred_address = true;
                break;
            case 0x0e:
                parameters.active_connection_id_limit =
                        decode_parameter_varint(value, "QUIC active_connection_id_limit is not a valid varint");
                if (parameters.active_connection_id_limit < quic_default_active_connection_id_limit) {
                    throw_protocol_error("QUIC active_connection_id_limit must be at least 2");
                }
                break;
            case 0x0f:
                validate_connection_id_size(value.size(), "QUIC initial_source_connection_id exceeds 20 bytes");
                parameters.initial_source_connection_id.reserve(value.size());
                for (size_t i = 0; i < value.size(); ++i) {
                    parameters.initial_source_connection_id.push_back(value[i]);
                }
                break;
            case 0x10:
                validate_connection_id_size(value.size(), "QUIC retry_source_connection_id exceeds 20 bytes");
                parameters.retry_source_connection_id.reserve(value.size());
                for (size_t i = 0; i < value.size(); ++i) {
                    parameters.retry_source_connection_id.push_back(value[i]);
                }
                break;
            default: {
                quic_transport_parameter_extension extension;
                extension.id = id;
                extension.value.reserve(value.size());
                for (size_t i = 0; i < value.size(); ++i) {
                    extension.value.push_back(value[i]);
                }
                parameters.extensions.push_back(extension);
                break;
            }
        }
    }
    return parameters;
}

byte_vector quic_encode_version_negotiation(const quic_version_negotiation_packet& packet) {
    validate_connection_id_size(packet.destination_connection_id.size(),
                                "QUIC Version Negotiation destination connection ID exceeds 20 bytes");
    validate_connection_id_size(packet.source_connection_id.size(),
                                "QUIC Version Negotiation source connection ID exceeds 20 bytes");
    if (packet.supported_versions.empty()) {
        throw_protocol_error("QUIC Version Negotiation requires at least one version");
    }
    byte_vector output;
    output.push_back(0x80);
    append_be32(output, quic_version_negotiation);
    output.push_back(static_cast<byte_t>(packet.destination_connection_id.size()));
    output.insert(output.end(), packet.destination_connection_id.begin(), packet.destination_connection_id.end());
    output.push_back(static_cast<byte_t>(packet.source_connection_id.size()));
    output.insert(output.end(), packet.source_connection_id.begin(), packet.source_connection_id.end());
    for (const uint32_t version: packet.supported_versions) {
        if (version == 0) {
            throw_protocol_error("QUIC Version Negotiation must not advertise version 0");
        }
        append_be32(output, version);
    }
    return output;
}

quic_version_negotiation_packet quic_decode_version_negotiation(const_byte_view data) {
    byte_cursor cursor(data.data(), data.size());
    const auto first = cursor.try_read_byte();
    if (!first || (*first & 0x80U) == 0) {
        throw_protocol_error("QUIC Version Negotiation has invalid first byte");
    }
    const uint32_t version = read_be32_value(cursor, "QUIC Version Negotiation version truncated");
    if (version != quic_version_negotiation) {
        throw_protocol_error("QUIC Version Negotiation version must be zero");
    }
    const auto read_cid = [&cursor](const char* message) {
        const auto length = cursor.try_read_byte();
        if (!length || *length > quic_max_connection_id_length || static_cast<size_t>(*length) > cursor.remaining()) {
            throw_protocol_error(message);
        }
        byte_vector cid;
        cid.reserve(*length);
        for (size_t i = 0; i < static_cast<size_t>(*length); ++i) {
            cid.push_back(*cursor.try_read_byte());
        }
        return cid;
    };
    quic_version_negotiation_packet packet;
    packet.destination_connection_id = read_cid("QUIC Version Negotiation destination connection ID truncated");
    packet.source_connection_id = read_cid("QUIC Version Negotiation source connection ID truncated");
    if (cursor.remaining() == 0 || cursor.remaining() % 4 != 0) {
        throw_protocol_error("QUIC Version Negotiation supported versions are truncated");
    }
    while (cursor.remaining() > 0) {
        const uint32_t supported = read_be32_value(cursor, "QUIC Version Negotiation supported version truncated");
        if (supported == 0) {
            throw_protocol_error("QUIC Version Negotiation must not contain version 0");
        }
        packet.supported_versions.push_back(supported);
    }
    return packet;
}

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
