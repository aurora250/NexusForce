#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/network/icmp/icmp_ping.hpp>
#include <NeForce/network/icmp/icmp_traceroute.hpp>
#include <NeForce/network/util/ip_address.hpp>
#include "../helper/async.hpp"
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::icmp;

namespace {
    bool has_root() {
#ifdef NEFORCE_PLATFORM_POSIX
        return process::privilege_level::privileged == process::get_privilege_level();
#else
        return true;
#endif
    }

    ip_address loopback4() { return ip_address::loopback(ports::undef, ip_family::inet4); }

    byte_vector ipv4_packet(const icmp_message& message, const uint16_t fragment = 0, const byte_t source_last = 1,
                            const byte_t destination_last = 1) {
        const size_t total = 20 + message.raw().size();
        byte_vector packet(total, byte_t{0});
        packet[0] = 0x45;
        endian::write_be16(packet.data() + 2, static_cast<uint16_t>(total));
        endian::write_be16(packet.data() + 4, 0x1234);
        endian::write_be16(packet.data() + 6, fragment);
        packet[8] = 64;
        packet[9] = 1;
        packet[12] = 127;
        packet[15] = source_last;
        packet[16] = 127;
        packet[19] = destination_last;
        const uint16_t header_checksum = internet_checksum(memory_view<const byte_t>(packet.data(), 20));
        endian::write_be16(packet.data() + 10, header_checksum);
        memory_copy(packet.data() + 20, message.raw().data(), message.raw().size());
        return packet;
    }
} // namespace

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

TEST(IcmpPingTest, LoopbackStatisticsAndTraceroute) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket socket;
    socket.open();
    const auto loopback = loopback4();

    ping_options options;
    options.count = 3;
    options.interval = milliseconds(1);
    options.timeout = milliseconds(500);
    options.payload_size = 16;
    icmp_ping engine(socket);
    const auto report = engine.run(loopback, options);
    EXPECT_EQ(report.replies.size(), 3u);
    EXPECT_EQ(report.statistics.sent, 3u);
    EXPECT_EQ(report.statistics.received, 3u);
    EXPECT_EQ(report.statistics.loss_percent, 0.0);
    EXPECT_LE(report.statistics.min_rtt.count(), report.statistics.max_rtt.count());

    traceroute_options trace_options;
    trace_options.max_hops = 3;
    trace_options.probes_per_hop = 2;
    trace_options.probe_timeout = milliseconds(500);
    trace_options.interval = milliseconds(1);
    icmp_traceroute tracer(socket);
    const auto trace = tracer.run(loopback, trace_options);
    ASSERT_FALSE(trace.hops.empty());
    EXPECT_TRUE(trace.reached);
    EXPECT_TRUE(trace.hops.back().reached);
}

TEST(IcmpPingTest, AsyncRunLoopback) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket socket;
    socket.open();
    ping_options options;
    options.count = 2;
    options.interval = milliseconds(1);
    options.timeout = milliseconds(500);
    icmp_ping engine(socket);
    const auto outcome = test::run(ioc, engine.async_run(loopback4(), options), seconds(3));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->replies.size(), 2u);
    EXPECT_EQ(outcome->statistics.received, 2u);
}

TEST(IcmpPingTest, AsyncTracerouteLoopback) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket socket;
    socket.open();
    traceroute_options options;
    options.max_hops = 3;
    options.probes_per_hop = 2;
    options.probe_timeout = milliseconds(500);
    options.interval = milliseconds(1);
    icmp_traceroute tracer(socket);
    const auto outcome = test::run(ioc, tracer.async_run(loopback4(), options), seconds(3));
    ASSERT_TRUE(outcome);
    ASSERT_FALSE(outcome->hops.empty());
    EXPECT_TRUE(outcome->reached);
}

TEST(IcmpPingTest, ValidatesBounds) {
    icmp_socket socket;
    EXPECT_THROW(socket.set_default_ttl(0), value_exception);
    EXPECT_THROW(ignore = socket.ping(loopback4(), milliseconds(100), 0, nullptr, 1), value_exception);
    EXPECT_THROW(ignore = socket.ping(loopback4(), milliseconds(100), 0, "data", 65508), value_exception);

    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    socket.open();
    ping_options ping_config;
    ping_config.timeout = milliseconds(0);
    EXPECT_THROW(ignore = socket.ping(loopback4(), ping_config), value_exception);
    ping_config.timeout = milliseconds(100);
    ping_config.payload_size = 65508;
    EXPECT_THROW(ignore = socket.ping(loopback4(), ping_config), value_exception);

    traceroute_options trace_config;
    trace_config.max_hops = 0;
    EXPECT_THROW(ignore = socket.traceroute(loopback4(), trace_config), value_exception);
    trace_config.max_hops = 256;
    EXPECT_THROW(ignore = socket.traceroute(loopback4(), trace_config), value_exception);
    trace_config.max_hops = 1;
    trace_config.probes_per_hop = 0;
    EXPECT_THROW(ignore = socket.traceroute(loopback4(), trace_config), value_exception);
    trace_config.probes_per_hop = 257;
    EXPECT_THROW(ignore = socket.traceroute(loopback4(), trace_config), value_exception);

    ping_options zero_count;
    zero_count.count = 0;
    icmp_ping engine(socket);
    EXPECT_THROW(ignore = engine.run(loopback4(), zero_count), value_exception);
}
