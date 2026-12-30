#include <NeForce/network/icmp/icmp_socket.hpp>
#include <NeForce/network/icmp/icmp_message.hpp>
#include <helper/network_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::icmp;
using neforce::test::ipv4_packet;

TEST(IcmpMessageTest, ChecksumRoundTrip) {
    byte_vector data{0x08, 0x00, 0x00, 0x00, 0x12, 0x34, 0x56, 0x78, 0xAA};
    endian::write_be16(data.data() + 2, internet_checksum(memory_view<const byte_t>(data.data(), data.size())));
    EXPECT_EQ(internet_checksum(memory_view<const byte_t>(data.data(), data.size())), 0);
}

TEST(IcmpMessageTest, EchoRoundTripAndOddPayload) {
    const byte_t payload[] = {1, 2, 3, 4, 5};
    const auto message = icmp_message::make_echo_request(0x1234, 0x5678, memory_view<const byte_t>(payload, 5));
    ASSERT_TRUE(message.is_valid());
    EXPECT_EQ(message.type(), icmp_type::echo_request);
    EXPECT_EQ(message.code(), 0);
    EXPECT_TRUE(message.verify_checksum());
    const auto echo = message.echo();
    ASSERT_TRUE(echo.has_value());
    EXPECT_EQ(echo->identifier, 0x1234);
    EXPECT_EQ(echo->sequence, 0x5678);
    EXPECT_EQ(echo->data.size(), 5u);
    EXPECT_EQ(echo->data[4], 5);
}

TEST(IcmpMessageTest, RejectsShortAndBadChecksum) {
    const byte_t short_data[] = {8, 0, 0, 0};
    EXPECT_THROW(ignore = icmp_message::parse(memory_view<const byte_t>(short_data, sizeof(short_data))),
                 icmp_exception);

    auto raw = icmp_message::make_echo_request(1, 2).serialize();
    raw[2] ^= 0xFF;
    const auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    EXPECT_FALSE(message.is_valid());
    EXPECT_FALSE(message.verify_checksum());
}

TEST(IcmpMessageTest, RejectsNonZeroEchoCode) {
    auto raw = icmp_message::make_echo_request(1, 2).serialize();
    raw[1] = 1;
    auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    message.update_checksum();
    EXPECT_FALSE(message.is_valid());
}

TEST(IcmpMessageTest, ErrorMessagesRoundTrip) {
    byte_vector original(28, byte_t{0});
    original[0] = 0x45;
    original[9] = 1;
    original[12] = 127;
    original[15] = 1;
    original[16] = 127;
    original[19] = 1;
    original[20] = static_cast<byte_t>(icmp_type::echo_request);
    original[21] = 0;
    original[24] = 0;
    original[25] = 1;
    original[26] = 0;
    original[27] = 1;

    const auto unreachable = icmp_message::make_destination_unreachable(
            3, memory_view<const byte_t>(original.data(), original.size()), 1400);
    ASSERT_TRUE(unreachable.is_valid());
    const auto unreachable_data = unreachable.destination_unreachable();
    ASSERT_TRUE(unreachable_data.has_value());
    EXPECT_EQ(unreachable_data->code, 3);
    EXPECT_EQ(unreachable_data->next_hop_mtu, 1400);
    EXPECT_EQ(unreachable_data->original_datagram.size(), 28u);

    const auto time_exceeded =
            icmp_message::make_time_exceeded(0, memory_view<const byte_t>(original.data(), original.size()));
    ASSERT_TRUE(time_exceeded.is_valid());
    const auto time_data = time_exceeded.time_exceeded();
    ASSERT_TRUE(time_data.has_value());
    EXPECT_EQ(time_data->code, 0);
    EXPECT_EQ(time_data->original_datagram.size(), 28u);

    const auto parameter =
            icmp_message::make_parameter_problem(0, 12, memory_view<const byte_t>(original.data(), original.size()));
    ASSERT_TRUE(parameter.is_valid());
    const auto parameter_data = parameter.parameter_problem();
    ASSERT_TRUE(parameter_data.has_value());
    EXPECT_EQ(parameter_data->pointer, 12);

    const auto gateway = ip_address::parse("192.0.2.1", ports::undef);
    ASSERT_TRUE(gateway.has_value());
    const auto redirect =
            icmp_message::make_redirect(1, *gateway, memory_view<const byte_t>(original.data(), original.size()));
    ASSERT_TRUE(redirect.is_valid());
    const auto redirect_data = redirect.redirect();
    ASSERT_TRUE(redirect_data.has_value());
    EXPECT_TRUE(redirect_data->gateway.is_ipv4());
}

TEST(IcmpMessageTest, TimestampAndAddressMaskRoundTrip) {
    const auto request = icmp_message::make_timestamp_request(7, 9, 123);
    ASSERT_TRUE(request.is_valid());
    const auto timestamp = request.timestamp();
    ASSERT_TRUE(timestamp.has_value());
    EXPECT_EQ(timestamp->identifier, 7);
    EXPECT_EQ(timestamp->sequence, 9);
    EXPECT_EQ(timestamp->originate, 123u);

    const auto reply = icmp_message::make_timestamp_reply(7, 9, 123, 456, 789);
    ASSERT_TRUE(reply.is_valid());
    const auto reply_data = reply.timestamp();
    ASSERT_TRUE(reply_data.has_value());
    EXPECT_EQ(reply_data->receive, 456u);
    EXPECT_EQ(reply_data->transmit, 789u);

    const auto mask = icmp_message::make_address_mask(icmp_type::address_mask_reply, 1, 2, 0xFFFFFF00U);
    ASSERT_TRUE(mask.is_valid());
    const auto mask_data = mask.address_mask();
    ASSERT_TRUE(mask_data.has_value());
    EXPECT_EQ(mask_data->mask, 0xFFFFFF00U);
}

TEST(IcmpMessageTest, Rfc4884ExtensionParsing) {
    byte_vector original(128, byte_t{0});
    auto raw = icmp_message::make_time_exceeded(0, memory_view<const byte_t>(original.data(), original.size()))
                       .serialize();
    raw[5] = 32;
    const size_t extension_offset = 8 + 128;
    raw.resize(extension_offset + 12, byte_t{0});
    raw[extension_offset] = 0x20;
    endian::write_be16(raw.data() + extension_offset + 4, 8);
    raw[extension_offset + 6] = 1;
    raw[extension_offset + 7] = 2;
    raw[extension_offset + 8] = 0xDE;
    raw[extension_offset + 9] = 0xAD;
    raw[extension_offset + 10] = 0xBE;
    raw[extension_offset + 11] = 0xEF;
    auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    message.update_checksum();
    ASSERT_TRUE(message.is_valid());
    EXPECT_EQ(message.original_datagram().size(), 128u);
    const auto extension = message.extension();
    ASSERT_TRUE(extension.has_value());
    EXPECT_EQ(extension->version, 2);
    EXPECT_TRUE(extension->valid_checksum);
    ASSERT_EQ(extension->objects.size(), 1u);
    EXPECT_EQ(extension->objects[0].class_num, 1);
    EXPECT_EQ(extension->objects[0].c_type, 2);
    EXPECT_EQ(extension->objects[0].payload.size(), 4u);
    EXPECT_EQ(extension->objects[0].payload[0], 0xDE);

    raw[extension_offset + 4] = 0;
    raw[extension_offset + 5] = 3;
    const auto invalid = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    EXPECT_FALSE(invalid.extension().has_value());
    EXPECT_FALSE(invalid.is_valid());

    raw[extension_offset + 4] = 0;
    raw[extension_offset + 5] = 8;
    endian::write_be16(raw.data() + extension_offset + 2, 0xFFFF);
    auto bad_extension_checksum = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    bad_extension_checksum.update_checksum();
    EXPECT_FALSE(bad_extension_checksum.is_valid());
}

TEST(IcmpPacketTest, ParsesIpv4AndRejectsFragments) {
    const auto echo = icmp_message::make_echo_request(1, 2);
    const auto packet_bytes = ipv4_packet(echo);
    const auto packet = icmp_packet::parse(memory_view<const byte_t>(packet_bytes.data(), packet_bytes.size()));
    EXPECT_TRUE(packet.valid_ip_checksum);
    EXPECT_EQ(packet.ttl, 64);
    EXPECT_NE(packet.source.to_string().find("127.0.0.1"), string::npos);
    EXPECT_NE(packet.destination.to_string().find("127.0.0.1"), string::npos);
    EXPECT_EQ(packet.message.type(), icmp_type::echo_request);

    const auto fragmented = ipv4_packet(echo, 0x2000);
    EXPECT_THROW(ignore = icmp_packet::parse(memory_view<const byte_t>(fragmented.data(), fragmented.size())),
                 icmp_exception);

    auto truncated = packet_bytes;
    endian::write_be16(truncated.data() + 2, 24);
    EXPECT_THROW(ignore = icmp_packet::parse(memory_view<const byte_t>(truncated.data(), truncated.size())),
                 icmp_exception);
}

TEST(IcmpPacketTest, ResponseMatchingRejectsWrongSourceAndBadCode) {
    const auto target = ip_address::parse("127.0.0.1", ports::undef);
    ASSERT_TRUE(target.has_value());
    const auto reply = icmp_message::make_echo_reply(7, 8);
    const auto matching = ipv4_packet(reply);
    const auto parsed = icmp_packet::parse(memory_view<const byte_t>(matching.data(), matching.size()));
    EXPECT_TRUE(icmp_socket::accepts_response(parsed, *target, 7, 8));
    EXPECT_FALSE(icmp_socket::accepts_response(parsed, *target, 7, 9));

    const auto wrong_source = ipv4_packet(reply, 0, 2, 1);
    const auto wrong_packet = icmp_packet::parse(memory_view<const byte_t>(wrong_source.data(), wrong_source.size()));
    EXPECT_FALSE(icmp_socket::accepts_response(wrong_packet, *target, 7, 8));

    auto bad_code = reply.serialize();
    bad_code[1] = 1;
    auto bad_message = icmp_message::parse(memory_view<const byte_t>(bad_code.data(), bad_code.size()));
    bad_message.update_checksum();
    const auto bad_packet_bytes = ipv4_packet(bad_message);
    const auto bad_packet =
            icmp_packet::parse(memory_view<const byte_t>(bad_packet_bytes.data(), bad_packet_bytes.size()));
    EXPECT_FALSE(icmp_socket::accepts_response(bad_packet, *target, 7, 8));
}

TEST(IcmpPacketTest, TimeExceededMatchesEmbeddedEcho) {
    const auto target = ip_address::parse("127.0.0.1", ports::undef);
    ASSERT_TRUE(target.has_value());
    const auto request = icmp_message::make_echo_request(11, 12);
    const auto original = ipv4_packet(request);
    const auto time_exceeded =
            icmp_message::make_time_exceeded(0, memory_view<const byte_t>(original.data(), original.size()));
    EXPECT_TRUE(time_exceeded.is_valid());
    const auto outer = ipv4_packet(time_exceeded, 0, 2, 1);
    const auto parsed = icmp_packet::parse(memory_view<const byte_t>(outer.data(), outer.size()));
    EXPECT_TRUE(icmp_socket::accepts_response(parsed, *target, 11, 12));

    auto wrong_original = original;
    wrong_original[19] = 2;
    const auto wrong_time_exceeded = icmp_message::make_time_exceeded(
            0, memory_view<const byte_t>(wrong_original.data(), wrong_original.size()));
    const auto wrong_outer = ipv4_packet(wrong_time_exceeded, 0, 2, 1);
    const auto wrong_parsed = icmp_packet::parse(memory_view<const byte_t>(wrong_outer.data(), wrong_outer.size()));
    EXPECT_FALSE(icmp_socket::accepts_response(wrong_parsed, *target, 11, 12));
}

TEST(IcmpPacketTest, DestinationUnreachableMatchesEmbeddedEcho) {
    const auto target = ip_address::parse("127.0.0.1", ports::undef);
    ASSERT_TRUE(target.has_value());
    const auto request = icmp_message::make_echo_request(21, 22);
    const auto original = ipv4_packet(request);
    const auto unreachable =
            icmp_message::make_destination_unreachable(3, memory_view<const byte_t>(original.data(), original.size()));
    const auto outer = ipv4_packet(unreachable, 0, 2, 1);
    const auto parsed = icmp_packet::parse(memory_view<const byte_t>(outer.data(), outer.size()));
    EXPECT_TRUE(icmp_socket::accepts_response(parsed, *target, 21, 22));

    const auto bad_code =
            icmp_message::make_destination_unreachable(16, memory_view<const byte_t>(original.data(), original.size()));
    EXPECT_FALSE(bad_code.is_valid());
}

TEST(IcmpMessageTest, DefaultMessageAndParseBounds) {
    icmp_message empty;
    EXPECT_TRUE(empty.raw().empty());
    EXPECT_EQ(empty.code(), 0);
    EXPECT_EQ(empty.checksum(), 0);
    EXPECT_TRUE(empty.rest_of_header().empty());
    EXPECT_TRUE(empty.payload().empty());
    EXPECT_TRUE(empty.original_datagram().empty());
    EXPECT_FALSE(empty.has_extension());
    EXPECT_FALSE(empty.verify_checksum());
    EXPECT_FALSE(empty.is_valid());
    EXPECT_FALSE(empty.echo().has_value());
    EXPECT_FALSE(empty.destination_unreachable().has_value());
    EXPECT_FALSE(empty.redirect().has_value());
    EXPECT_FALSE(empty.time_exceeded().has_value());
    EXPECT_FALSE(empty.parameter_problem().has_value());
    EXPECT_FALSE(empty.timestamp().has_value());
    EXPECT_FALSE(empty.address_mask().has_value());
    EXPECT_TRUE(empty.extension().has_value() == false);
    empty.update_checksum();
    EXPECT_TRUE(empty.raw().empty());

    byte_vector short_raw(7, byte_t{0});
    EXPECT_THROW(ignore = icmp_message::parse(memory_view<const byte_t>(short_raw.data(), short_raw.size())),
                 icmp_exception);
    byte_vector huge(65516, byte_t{0});
    EXPECT_THROW(ignore = icmp_message::parse(memory_view<const byte_t>(huge.data(), huge.size())), icmp_exception);

    byte_vector minimal(8, byte_t{0});
    minimal[0] = static_cast<byte_t>(icmp_type::echo_request);
    auto minimal_message = icmp_message::parse(memory_view<const byte_t>(minimal.data(), minimal.size()));
    minimal_message.update_checksum();
    EXPECT_TRUE(minimal_message.is_valid());
    const auto minimal_echo = minimal_message.echo();
    ASSERT_TRUE(minimal_echo.has_value());
    EXPECT_TRUE(minimal_echo->data.empty());
    EXPECT_EQ(minimal_message.rest_of_header().size(), 4U);
    EXPECT_TRUE(minimal_message.payload().empty());
    EXPECT_FALSE(minimal_message.extension().has_value());

    byte_vector unknown(8, byte_t{0});
    unknown[0] = 0xFE;
    auto unknown_message = icmp_message::parse(memory_view<const byte_t>(unknown.data(), unknown.size()));
    unknown_message.update_checksum();
    EXPECT_FALSE(unknown_message.is_valid());
    EXPECT_TRUE(unknown_message.original_datagram().empty());
}

TEST(IcmpMessageTest, ConstructionParameterValidation) {
    byte_vector large_payload(65508, byte_t{0});
    EXPECT_THROW(ignore = icmp_message::make_echo_request(
                         1, 2, memory_view<const byte_t>(large_payload.data(), large_payload.size())),
                 icmp_exception);
    EXPECT_THROW(ignore = icmp_message::make_echo_reply(
                         1, 2, memory_view<const byte_t>(large_payload.data(), large_payload.size())),
                 icmp_exception);

    byte_vector too_short(27, byte_t{0});
    const memory_view<const byte_t> short_view(too_short.data(), too_short.size());
    EXPECT_THROW(ignore = icmp_message::make_destination_unreachable(3, short_view), icmp_exception);
    EXPECT_THROW(ignore = icmp_message::make_time_exceeded(0, short_view), icmp_exception);
    EXPECT_THROW(ignore = icmp_message::make_parameter_problem(0, 1, short_view), icmp_exception);

    byte_vector original(28, byte_t{0});
    const auto valid_gateway = ip_address::parse("192.0.2.1", ports::undef);
    ASSERT_TRUE(valid_gateway.has_value());
    ip_address invalid_gateway;
    EXPECT_THROW(ignore = icmp_message::make_redirect(1, invalid_gateway,
                                                      memory_view<const byte_t>(original.data(), original.size())),
                 icmp_exception);
    const auto ipv6_gateway = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ipv6_gateway.has_value());
    EXPECT_THROW(ignore = icmp_message::make_redirect(1, *ipv6_gateway,
                                                      memory_view<const byte_t>(original.data(), original.size())),
                 icmp_exception);
    EXPECT_NO_THROW(ignore = icmp_message::make_redirect(1, *valid_gateway,
                                                         memory_view<const byte_t>(original.data(), original.size())));

    EXPECT_THROW(ignore = icmp_message::make_address_mask(icmp_type::echo_request, 1, 2, 0xFFFFFF00U), icmp_exception);
    EXPECT_NO_THROW(ignore = icmp_message::make_address_mask(icmp_type::address_mask_request, 1, 2, 0xFFFFFF00U));
}

TEST(IcmpMessageTest, TypeValidationMatrix) {
    auto build_check = [](const uint8_t type, const uint8_t code, const size_t size) {
        byte_vector raw(size, byte_t{0});
        raw[0] = type;
        raw[1] = code;
        auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    };

    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::source_quench), 0, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::source_quench), 1, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::source_quench), 0, 8).is_valid());

    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::information_request), 0, 8).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::information_request), 1, 8).is_valid());
    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::information_reply), 0, 8).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::information_reply), 1, 8).is_valid());

    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::timestamp), 0, 20).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::timestamp), 1, 20).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::timestamp_reply), 0, 12).is_valid());
    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::timestamp_reply), 0, 20).is_valid());

    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::address_mask_request), 0, 12).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::address_mask_request), 1, 12).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::address_mask_reply), 0, 8).is_valid());
    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::address_mask_reply), 0, 12).is_valid());

    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::destination_unreachable), 15, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::destination_unreachable), 16, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::time_exceeded), 2, 36).is_valid());
    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::parameter_problem), 2, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::parameter_problem), 3, 36).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::redirect), 4, 40).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::redirect), 0, 39).is_valid());
    EXPECT_TRUE(build_check(static_cast<uint8_t>(icmp_type::redirect), 3, 40).is_valid());
    EXPECT_FALSE(build_check(static_cast<uint8_t>(icmp_type::router_advertisement), 0, 8).is_valid());

    const auto timestamp = icmp_message::make_timestamp_request(1, 2, 3);
    EXPECT_TRUE(timestamp.is_valid());
    EXPECT_FALSE(timestamp.destination_unreachable().has_value());
    EXPECT_FALSE(timestamp.redirect().has_value());
    EXPECT_FALSE(timestamp.time_exceeded().has_value());
    EXPECT_FALSE(timestamp.parameter_problem().has_value());
    EXPECT_FALSE(timestamp.address_mask().has_value());

    const auto mask = icmp_message::make_address_mask(icmp_type::address_mask_reply, 1, 2, 0xFFFFFF00U);
    EXPECT_FALSE(mask.echo().has_value());
    EXPECT_FALSE(mask.timestamp().has_value());
}

TEST(IcmpMessageTest, ExtensionObjectValidation) {
    auto build = [](byte_vector raw) {
        auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    };
    auto time_raw = [](const size_t size) {
        byte_vector raw(size, byte_t{0});
        raw[0] = static_cast<byte_t>(icmp_type::time_exceeded);
        return raw;
    };

    byte_vector original(28, byte_t{0});
    const auto base = icmp_message::make_time_exceeded(0, memory_view<const byte_t>(original.data(), original.size()));
    EXPECT_TRUE(base.is_valid());
    EXPECT_FALSE(base.extension().has_value());
    EXPECT_FALSE(base.has_extension());

    {
        auto raw = time_raw(36);
        raw[5] = 8;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(18);
        raw[5] = 1;
        raw[12] = 0x20;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(20);
        raw[5] = 1;
        raw[12] = 0x21;
        raw[17] = 4;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(20);
        raw[5] = 1;
        raw[12] = 0x20;
        raw[17] = 0;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(21);
        raw[5] = 1;
        raw[12] = 0x20;
        raw[17] = 5;
        raw[18] = 1;
        raw[19] = 2;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(20);
        raw[5] = 1;
        raw[12] = 0x20;
        raw[17] = 8;
        auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = time_raw(36);
        raw[5] = 6;
        raw[32] = 0x20;
        auto message = build(move(raw));
        EXPECT_TRUE(message.is_valid());
        const auto extension = message.extension();
        ASSERT_TRUE(extension.has_value());
        EXPECT_EQ(extension->version, 2);
        EXPECT_TRUE(extension->valid_checksum);
        EXPECT_TRUE(extension->objects.empty());
    }
    {
        auto raw = time_raw(36);
        raw[5] = 1;
        raw[12] = 0x20;
        raw[17] = 20;
        raw[18] = 1;
        raw[19] = 2;
        for (size_t i = 20; i < 36; ++i) {
            raw[i] = static_cast<byte_t>(i);
        }
        auto message = build(move(raw));
        EXPECT_TRUE(message.is_valid());
        const auto extension = message.extension();
        ASSERT_TRUE(extension.has_value());
        EXPECT_EQ(extension->version, 2);
        EXPECT_TRUE(extension->valid_checksum);
        ASSERT_EQ(extension->objects.size(), 1U);
        EXPECT_EQ(extension->objects[0].length, 20);
        EXPECT_EQ(extension->objects[0].class_num, 1);
        EXPECT_EQ(extension->objects[0].c_type, 2);
        ASSERT_EQ(extension->objects[0].payload.size(), 16U);
        EXPECT_EQ(extension->objects[0].payload[0], byte_t(20));
        EXPECT_EQ(extension->objects[0].payload[15], byte_t(35));
    }
    {
        auto raw = time_raw(36);
        raw[5] = 1;
        raw[12] = 0x20;
        raw[17] = 20;
        raw[18] = 3;
        raw[19] = 4;
        for (size_t i = 20; i < 36; ++i) {
            raw[i] = static_cast<byte_t>(0xA0 + (i - 20));
        }
        byte_vector extension_bytes(raw.begin() + 12, raw.end());
        const auto checksum =
                internet_checksum(memory_view<const byte_t>(extension_bytes.data(), extension_bytes.size()));
        endian::write_be16(raw.data() + 14, checksum);
        auto message = build(move(raw));
        EXPECT_TRUE(message.is_valid());
        const auto extension = message.extension();
        ASSERT_TRUE(extension.has_value());
        EXPECT_TRUE(extension->valid_checksum);
        ASSERT_EQ(extension->objects.size(), 1U);
        EXPECT_EQ(extension->objects[0].payload.size(), 16U);
        EXPECT_EQ(extension->objects[0].payload[0], byte_t(0xA0));
    }
}

TEST(IcmpPacketTest, ParseValidationBranches) {
    const auto echo = icmp_message::make_echo_request(1, 2);
    const auto valid_bytes = ipv4_packet(echo);
    const auto parse = [](const byte_vector& data) {
        return icmp_packet::parse(memory_view<const byte_t>(data.data(), data.size()));
    };

    byte_vector short_packet(19, byte_t{0});
    EXPECT_THROW((void) parse(short_packet), icmp_exception);

    auto bad_version = valid_bytes;
    bad_version[0] = 0x65;
    EXPECT_THROW((void) parse(bad_version), icmp_exception);

    auto small_ihl = valid_bytes;
    small_ihl[0] = 0x44;
    EXPECT_THROW((void) parse(small_ihl), icmp_exception);

    auto header_too_large = valid_bytes;
    header_too_large[0] = 0x4F;
    EXPECT_THROW((void) parse(header_too_large), icmp_exception);

    auto total_too_small = valid_bytes;
    endian::write_be16(total_too_small.data() + 2, 24);
    EXPECT_THROW((void) parse(total_too_small), icmp_exception);

    auto total_too_large = valid_bytes;
    endian::write_be16(total_too_large.data() + 2, static_cast<uint16_t>(valid_bytes.size() + 4));
    EXPECT_THROW((void) parse(total_too_large), icmp_exception);

    auto fragment_offset = valid_bytes;
    endian::write_be16(fragment_offset.data() + 6, 0x0001);
    EXPECT_THROW((void) parse(fragment_offset), icmp_exception);

    auto wrong_protocol = valid_bytes;
    wrong_protocol[9] = 6;
    EXPECT_THROW((void) parse(wrong_protocol), icmp_exception);

    auto df_flag = valid_bytes;
    endian::write_be16(df_flag.data() + 6, 0x4000);
    df_flag[1] = 0x10;
    endian::write_be16(df_flag.data() + 4, 0x1234);
    endian::write_be16(df_flag.data() + 10, 0);
    endian::write_be16(df_flag.data() + 10, internet_checksum(memory_view<const byte_t>(df_flag.data(), 20)));
    const auto df_packet = parse(df_flag);
    EXPECT_TRUE(df_packet.dont_fragment);
    EXPECT_FALSE(df_packet.more_fragments);
    EXPECT_EQ(df_packet.tos, 0x10);
    EXPECT_EQ(df_packet.identification, 0x1234);
    EXPECT_TRUE(df_packet.valid_ip_checksum);

    auto bad_checksum = valid_bytes;
    bad_checksum[10] ^= 0xFF;
    const auto bad_ip_packet = parse(bad_checksum);
    EXPECT_FALSE(bad_ip_packet.valid_ip_checksum);
}

TEST(IcmpMessageTest, OriginalDatagramBoundsAndErrorAccessors) {
    const byte_t payload[] = {1, 2, 3};
    const auto echo = icmp_message::make_echo_request(1, 2, memory_view<const byte_t>(payload, 3));
    EXPECT_TRUE(echo.original_datagram().empty());
    EXPECT_FALSE(echo.payload().empty());
    EXPECT_NE(echo.checksum(), 0);
    const auto minimal = icmp_message::make_echo_request(1, 2);
    EXPECT_TRUE(minimal.payload().empty());

    const auto build = [](const icmp_type type, const size_t size) {
        byte_vector raw(size, byte_t{0});
        raw[0] = static_cast<byte_t>(type);
        auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    };

    const auto destination = build(icmp_type::destination_unreachable, 8);
    const auto destination_data = destination.destination_unreachable();
    ASSERT_TRUE(destination_data.has_value());
    EXPECT_TRUE(destination_data->original_datagram.empty());

    const auto redirect = build(icmp_type::redirect, 8);
    const auto redirect_data = redirect.redirect();
    ASSERT_TRUE(redirect_data.has_value());
    EXPECT_TRUE(redirect_data->original_datagram.empty());

    const auto time_exceeded = build(icmp_type::time_exceeded, 8);
    const auto time_data = time_exceeded.time_exceeded();
    ASSERT_TRUE(time_data.has_value());
    EXPECT_TRUE(time_data->original_datagram.empty());

    const auto parameter = build(icmp_type::parameter_problem, 8);
    const auto parameter_data = parameter.parameter_problem();
    ASSERT_TRUE(parameter_data.has_value());
    EXPECT_TRUE(parameter_data->original_datagram.empty());

    EXPECT_FALSE(build(icmp_type::timestamp, 8).timestamp().has_value());
    EXPECT_FALSE(build(icmp_type::address_mask_request, 8).address_mask().has_value());

    byte_vector oversized(36, byte_t{0});
    oversized[0] = static_cast<byte_t>(icmp_type::time_exceeded);
    oversized[5] = 255;
    auto oversized_message = icmp_message::parse(memory_view<const byte_t>(oversized.data(), oversized.size()));
    oversized_message.update_checksum();
    EXPECT_TRUE(oversized_message.original_datagram().empty());
}

TEST(IcmpMessageTest, ExactPayloadAndDeclaredLengthBoundaries) {
    byte_vector payload(65507, byte_t{0xA5});
    const auto message =
            icmp_message::make_echo_request(1, 2, memory_view<const byte_t>(payload.data(), payload.size()));
    EXPECT_TRUE(message.is_valid());
    EXPECT_EQ(message.raw().size(), 65515U);
    const auto echo = message.echo();
    ASSERT_TRUE(echo.has_value());
    EXPECT_EQ(echo->data.size(), 65507U);

    const auto minimal = icmp_message::make_echo_request(1, 2);
    EXPECT_NE(minimal.checksum(), 0);

    byte_vector raw(36, byte_t{0});
    raw[0] = static_cast<byte_t>(icmp_type::time_exceeded);
    raw[5] = 7;
    auto declared = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
    declared.update_checksum();
    EXPECT_EQ(declared.original_datagram().size(), 28U);
}

TEST(IcmpMessageTest, ExtensionLayoutBoundaryMatrix) {
    const auto build = [](byte_vector raw) {
        auto message = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        message.update_checksum();
        return message;
    };
    const auto base = [](const size_t size) {
        byte_vector raw(size, byte_t{0});
        raw[0] = static_cast<byte_t>(icmp_type::time_exceeded);
        raw[5] = 6;
        raw[32] = 0x20;
        return raw;
    };

    {
        auto raw = base(38);
        EXPECT_FALSE(build(move(raw)).is_valid());
    }
    {
        auto raw = base(40);
        endian::write_be16(raw.data() + 36, 3);
        EXPECT_FALSE(build(move(raw)).is_valid());
    }
    {
        auto raw = base(40);
        endian::write_be16(raw.data() + 36, 5);
        EXPECT_FALSE(build(move(raw)).is_valid());
    }
    {
        auto raw = base(40);
        endian::write_be16(raw.data() + 36, 8);
        EXPECT_FALSE(build(move(raw)).is_valid());
    }
    {
        auto raw = base(40);
        endian::write_be16(raw.data() + 36, 4);
        raw[38] = 1;
        raw[39] = 2;
        const auto message = build(move(raw));
        EXPECT_TRUE(message.is_valid());
        const auto extension = message.extension();
        ASSERT_TRUE(extension.has_value());
        ASSERT_EQ(extension->objects.size(), 1U);
        EXPECT_TRUE(extension->objects[0].payload.empty());
    }
    {
        auto raw = base(36);
        raw[32] = 0x21;
        const auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = base(36);
        raw[32] = 0x30;
        const auto message = build(move(raw));
        EXPECT_FALSE(message.is_valid());
        EXPECT_FALSE(message.extension().has_value());
    }
    {
        auto raw = base(36);
        endian::write_be16(raw.data() + 34, 0xFFFF);
        const auto message = build(move(raw));
        const auto extension = message.extension();
        ASSERT_TRUE(extension.has_value());
        EXPECT_FALSE(extension->valid_checksum);
    }
}
