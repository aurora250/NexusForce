#include <NeForce/network/icmp/icmp_socket.hpp>
#include <helper/network_helpers.hpp>
#include <helper/async.hpp>
#include <helper/icmp_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/select.h>
#    include <unistd.h>
#endif
using namespace neforce;
using namespace neforce::icmp;
using neforce::test::ipv4_packet;
#ifdef NEFORCE_PLATFORM_POSIX
using neforce::test::icmp_udp_channel;
using neforce::test::make_echo_reply_packet;
#endif

class IcmpSocketTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IcmpSocketTest, DefaultConstructor) {
    icmp_socket sock;
    EXPECT_FALSE(sock.is_open());
}

TEST_F(IcmpSocketTest, PingInvalidIpThrows) {
    icmp_socket sock;
    ip_address invalid;
    EXPECT_THROW(ignore = sock.ping(invalid, milliseconds(100)), value_exception);
}

TEST_F(IcmpSocketTest, PingIpv6Throws) {
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    EXPECT_THROW(ignore = sock.ping(*ip, milliseconds(100)), value_exception);
}

TEST_F(IcmpSocketTest, TracerouteInvalidIpThrows) {
    icmp_socket sock;
    ip_address invalid;
    EXPECT_THROW(ignore = sock.traceroute(invalid), value_exception);
}

TEST_F(IcmpSocketTest, TracerouteIpv6Throws) {
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    EXPECT_THROW(ignore = sock.traceroute(*ip), value_exception);
}

TEST_F(IcmpSocketTest, OpenRequiresRoot) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    EXPECT_NO_THROW(sock.open());
    EXPECT_TRUE(sock.is_open());
}

TEST_F(IcmpSocketTest, PingLocalhost) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    auto result = sock.ping(dest, milliseconds(500));
    EXPECT_TRUE(result.success);
    EXPECT_GE(result.rtt.count(), 0);
}

TEST_F(IcmpSocketTest, AsyncPingInvalidIpDeliversError) {
    reactor ioc;
    icmp_socket sock;
    ip_address invalid;
    const auto outcome = ::test::run(ioc, sock.async_ping(invalid, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingIpv6DeliversError) {
    reactor ioc;
    icmp_socket sock;
    auto ip = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ip.has_value());
    const auto outcome = ::test::run(ioc, sock.async_ping(*ip, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingUnopenedSocketDeliversError) {
    reactor ioc;
    icmp_socket sock;
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto outcome = ::test::run(ioc, sock.async_ping(dest, milliseconds(100)));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
}

TEST_F(IcmpSocketTest, AsyncPingLoopbackSucceeds) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto outcome = ::test::run(ioc, sock.async_ping(dest, milliseconds(1000)), seconds(3));
    ASSERT_TRUE(outcome);
    EXPECT_TRUE(outcome->success);
    EXPECT_GE(outcome->rtt.count(), 0);
}

TEST_F(IcmpSocketTest, AsyncPingTimeoutReportsUnsuccessful) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    reactor ioc;
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::parse("192.0.2.1", ports::undef);
    ASSERT_TRUE(dest.has_value());
    const auto outcome = ::test::run(ioc, sock.async_ping(*dest, milliseconds(200)), seconds(3));
    ASSERT_TRUE(outcome);
    EXPECT_FALSE(outcome->success);
}

TEST_F(IcmpSocketTest, ChecksumProducesValidResult) {
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket sock;
    sock.open();
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    char payload[] = "checksum-test";
    auto result = sock.ping(dest, milliseconds(500), 0, payload, sizeof(payload));
    EXPECT_TRUE(result.success);
    EXPECT_GT(result.reply_size, 0u);
}

TEST_F(IcmpSocketTest, NonRootStateAndValidation) {
    icmp_socket sock;
    EXPECT_EQ(sock.default_ttl(), 64);
    EXPECT_EQ(sock.default_tos(), 0);
    sock.set_default_ttl(1);
    EXPECT_EQ(sock.default_ttl(), 1);
    sock.set_default_ttl(255);
    EXPECT_EQ(sock.default_ttl(), 255);
    EXPECT_THROW(sock.set_default_ttl(0), value_exception);
    sock.set_default_tos(0x10);
    EXPECT_EQ(sock.default_tos(), 0x10);

    EXPECT_THROW(sock.open(ip_family::inet6), value_exception);
    EXPECT_THROW(sock.open(ip_family::undef), value_exception);

    ip_address invalid;
    EXPECT_THROW(sock.bind_source(invalid), value_exception);
    auto ipv6 = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_THROW(sock.bind_source(*ipv6), value_exception);
    auto ipv4 = ip_address::loopback(ports::undef, ip_family::inet4);
    EXPECT_NO_THROW(sock.bind_source(ipv4));
    EXPECT_NO_THROW(sock.bind_source(ipv4));
    EXPECT_NO_THROW(sock.clear_source());

    const auto message = icmp_message::make_echo_request(1, 2);
    EXPECT_THROW(sock.send(message, ipv4), value_exception);
    EXPECT_THROW(ignore = sock.receive(ipv4, 1, 2, milliseconds(10)), value_exception);
    EXPECT_THROW(ignore = sock.ping(ipv4, milliseconds(10)), value_exception);
    EXPECT_THROW(ignore = sock.traceroute(ipv4), value_exception);

    EXPECT_THROW(ignore = sock.ping(ipv4, milliseconds(10), 0, nullptr, 1), value_exception);
    byte_vector too_large(65508, byte_t{0});
    EXPECT_THROW(ignore = sock.ping(ipv4, milliseconds(10), 0, too_large.data(), too_large.size()), value_exception);
    EXPECT_THROW(ignore = sock.ping(ipv4, milliseconds(0)), value_exception);

    icmp_socket moved(move(sock));
    EXPECT_EQ(moved.default_ttl(), 255);
    EXPECT_EQ(moved.default_tos(), 0x10);
    icmp_socket target;
    target = move(moved);
    EXPECT_EQ(target.default_ttl(), 255);
    EXPECT_FALSE(target.is_open());
}

TEST_F(IcmpSocketTest, ConditionalRawOpenValidation) {
    icmp_socket sock;
    try {
        sock.open();
    } catch (const socket_exception&) {
        EXPECT_FALSE(sock.is_open());
        return;
    }
    ASSERT_TRUE(sock.is_open());
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    ip_address invalid;
    EXPECT_THROW(sock.send(icmp_message::make_echo_request(1, 2), invalid), value_exception);
    EXPECT_THROW(sock.send(icmp_message::make_echo_request(1, 2), dest, 0, 0), value_exception);
    byte_vector bad_raw(8, byte_t{0});
    auto invalid_message = icmp_message::parse(memory_view<const byte_t>(bad_raw.data(), bad_raw.size()));
    EXPECT_THROW(sock.send(invalid_message, dest), value_exception);
    EXPECT_FALSE(sock.receive(dest, 1, 2, milliseconds(0)).has_value());
    EXPECT_NO_THROW(sock.bind_source(dest));
    sock.clear_source();
    sock.set_nonblocking(true);
    EXPECT_TRUE(sock.is_nonblocking());
    sock.close();
}

TEST_F(IcmpSocketTest, AcceptsResponseErrorMatchesAndBranches) {
    const auto target = ip_address::parse("127.0.0.1", ports::undef);
    ASSERT_TRUE(target.has_value());
    const auto request = icmp_message::make_echo_request(11, 12);
    const auto original = neforce::test::ipv4_packet(request);

    const auto parameter =
            icmp_message::make_parameter_problem(0, 12, memory_view<const byte_t>(original.data(), original.size()));
    const auto outer = neforce::test::ipv4_packet(parameter, 0, 2, 1);
    const auto parsed = icmp_packet::parse(memory_view<const byte_t>(outer.data(), outer.size()));
    EXPECT_TRUE(icmp_socket::accepts_response(parsed, *target, 11, 12));
    EXPECT_FALSE(icmp_socket::accepts_response(parsed, *target, 11, 12, false));

    auto bad_ip_checksum = outer;
    bad_ip_checksum[10] ^= 0xFF;
    const auto bad_packet =
            icmp_packet::parse(memory_view<const byte_t>(bad_ip_checksum.data(), bad_ip_checksum.size()));
    EXPECT_FALSE(icmp_socket::accepts_response(bad_packet, *target, 11, 12));

    const auto reply = icmp_message::make_echo_reply(11, 12);
    const auto reply_bytes = neforce::test::ipv4_packet(reply);
    const auto reply_packet = icmp_packet::parse(memory_view<const byte_t>(reply_bytes.data(), reply_bytes.size()));
    icmp_packet invalid_source = reply_packet;
    invalid_source.source = ip_address{};
    EXPECT_FALSE(icmp_socket::accepts_response(invalid_source, *target, 11, 12));
    EXPECT_FALSE(icmp_socket::accepts_response(reply_packet, ip_address{}, 11, 12));
    const auto ipv6 = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_FALSE(icmp_socket::accepts_response(reply_packet, *ipv6, 11, 12));

    const auto time_exceeded =
            icmp_message::make_time_exceeded(0, memory_view<const byte_t>(original.data(), original.size()));
    const auto time_outer = neforce::test::ipv4_packet(time_exceeded, 0, 2, 1);
    const auto time_packet = icmp_packet::parse(memory_view<const byte_t>(time_outer.data(), time_outer.size()));
    EXPECT_FALSE(icmp_socket::accepts_response(time_packet, *target, 11, 12, false));
}

TEST_F(IcmpSocketTest, EmbeddedEchoMatchingBranchCoverage) {
    const auto target = ip_address::parse("127.0.0.1", ports::undef);
    ASSERT_TRUE(target.has_value());
    const auto request = icmp_message::make_echo_request(21, 22);
    const auto valid_original = neforce::test::ipv4_packet(request);

    auto check_original = [&](const byte_vector& original) {
        byte_vector raw(8 + original.size(), byte_t{0});
        raw[0] = static_cast<byte_t>(icmp_type::time_exceeded);
        memory_copy(raw.data() + 8, original.data(), original.size());
        auto inner = icmp_message::parse(memory_view<const byte_t>(raw.data(), raw.size()));
        inner.update_checksum();
        const auto outer = neforce::test::ipv4_packet(inner, 0, 2, 1);
        const auto packet = icmp_packet::parse(memory_view<const byte_t>(outer.data(), outer.size()));
        return icmp_socket::accepts_response(packet, *target, 21, 22);
    };
    EXPECT_TRUE(check_original(valid_original));

    byte_vector short_original(27, byte_t{0});
    memory_copy(short_original.data(), valid_original.data(), 27);
    EXPECT_FALSE(check_original(short_original));

    auto wrong_version = valid_original;
    wrong_version[0] = 0x65;
    EXPECT_FALSE(check_original(wrong_version));

    auto small_ihl = valid_original;
    small_ihl[0] = 0x44;
    EXPECT_FALSE(check_original(small_ihl));

    auto large_ihl = valid_original;
    large_ihl[0] = 0x4F;
    EXPECT_FALSE(check_original(large_ihl));

    auto small_total = valid_original;
    endian::write_be16(small_total.data() + 2, 24);
    EXPECT_FALSE(check_original(small_total));

    auto fragment_offset = valid_original;
    endian::write_be16(fragment_offset.data() + 6, 0x0001);
    EXPECT_FALSE(check_original(fragment_offset));

    auto more_fragments = valid_original;
    endian::write_be16(more_fragments.data() + 6, 0x2000);
    EXPECT_FALSE(check_original(more_fragments));

    auto wrong_protocol = valid_original;
    wrong_protocol[9] = 6;
    EXPECT_FALSE(check_original(wrong_protocol));

    auto wrong_destination = valid_original;
    wrong_destination[19] = 2;
    EXPECT_FALSE(check_original(wrong_destination));

    auto wrong_inner_type = valid_original;
    wrong_inner_type[20] = static_cast<byte_t>(icmp_type::echo_reply);
    EXPECT_FALSE(check_original(wrong_inner_type));

    auto wrong_inner_code = valid_original;
    wrong_inner_code[21] = 1;
    EXPECT_FALSE(check_original(wrong_inner_code));

    auto wrong_identifier = valid_original;
    wrong_identifier[24] = 0;
    wrong_identifier[25] = 1;
    EXPECT_FALSE(check_original(wrong_identifier));

    auto wrong_sequence = valid_original;
    wrong_sequence[26] = 0;
    wrong_sequence[27] = 1;
    EXPECT_FALSE(check_original(wrong_sequence));
}

TEST_F(IcmpSocketTest, AsyncValidationWithoutRawSocket) {
    reactor ioc;
    icmp_socket sock;
    auto dest = ip_address::loopback(ports::undef, ip_family::inet4);
    const auto null_data = ::test::run(ioc, sock.async_ping(dest, milliseconds(100), 0, nullptr, 1));
    ASSERT_FALSE(null_data);
    EXPECT_TRUE(null_data.error());

    byte_vector oversized(65508, byte_t{0});
    const auto too_large =
            ::test::run(ioc, sock.async_ping(dest, milliseconds(100), 0, oversized.data(), oversized.size()));
    ASSERT_FALSE(too_large);
    EXPECT_TRUE(too_large.error());

    traceroute_options options;
    const auto route = ::test::run(ioc, sock.async_traceroute(dest, options));
    ASSERT_FALSE(route);
    EXPECT_TRUE(route.error());
}

TEST_F(IcmpSocketTest, InjectedDatagramSendAndReceive) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    const auto target = channel.target();
    const auto message = icmp_message::make_echo_request(7, 8);
    EXPECT_NO_THROW(socket.send(message, target));
    EXPECT_NO_THROW(socket.send(message, target, 32, 0x10));
    EXPECT_THROW(socket.send(message, ip_address{}), value_exception);
    EXPECT_THROW(socket.send(message, target, 0, 0), value_exception);
    byte_vector bad_raw(8, byte_t{0});
    const auto invalid_message = icmp_message::parse(memory_view<const byte_t>(bad_raw.data(), bad_raw.size()));
    EXPECT_THROW(socket.send(invalid_message, target), value_exception);

    byte_vector oversized_payload(65507, byte_t{0});
    const auto oversized_message = icmp_message::make_echo_request(
            7, 8, memory_view<const byte_t>(oversized_payload.data(), oversized_payload.size()));
    EXPECT_THROW(socket.send(oversized_message, target), socket_exception);

    const auto reply = icmp_message::make_echo_reply(7, 8);
    channel.send_packet(ipv4_packet(reply));
    const auto packet = socket.receive(target, 7, 8, milliseconds(100));
    ASSERT_TRUE(packet.has_value());
    EXPECT_EQ(packet->message.type(), icmp_type::echo_reply);

    channel.send_packet(ipv4_packet(icmp_message::make_echo_reply(7, 9)));
    channel.send_packet(ipv4_packet(reply));
    EXPECT_TRUE(socket.receive(target, 7, 8, milliseconds(100)).has_value());

    channel.send_packet(byte_vector(8, byte_t{0}));
    channel.send_packet(ipv4_packet(reply));
    EXPECT_TRUE(socket.receive(target, 7, 8, milliseconds(100)).has_value());

    EXPECT_FALSE(socket.receive(target, 7, 8, milliseconds(10)).has_value());
    EXPECT_FALSE(socket.receive(target, 7, 8, milliseconds(0)).has_value());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(IcmpSocketTest, InjectedTracerouteValidationAndPayload) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    const auto target = channel.target();
    auto ipv6 = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ipv6.has_value());

    traceroute_options options;
    options.max_hops = 1;
    options.probes_per_hop = 1;
    options.probe_timeout = milliseconds(10);
    options.interval = milliseconds(0);
    EXPECT_THROW(socket.traceroute(ip_address{}, options), value_exception);
    EXPECT_THROW(socket.traceroute(*ipv6, options), value_exception);
    options.max_hops = 0;
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.max_hops = 256;
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.max_hops = 1;
    options.probes_per_hop = 0;
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.probes_per_hop = 257;
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.probes_per_hop = 1;
    options.probe_timeout = milliseconds(0);
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.probe_timeout = milliseconds(10);
    options.interval = milliseconds(-1);
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.interval = milliseconds(0);
    options.payload_size = 65508;
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
    options.payload_size = 0;
    options.payload = byte_vector(65508, byte_t{0});
    EXPECT_THROW(socket.traceroute(target, options), value_exception);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(IcmpSocketTest, InjectedSocketDescriptorBoundaries) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto target = ip_address::loopback(ports::undef, ip_family::inet4);
    icmp_socket oversized(static_cast<native_socket_type>(FD_SETSIZE));
    EXPECT_THROW(ignore = oversized.receive(target, 1, 2, milliseconds(10)), value_exception);
    oversized.release();
    icmp_socket negative(static_cast<native_socket_type>(-2));
    EXPECT_THROW(ignore = negative.receive(target, 1, 2, milliseconds(10)), value_exception);
    negative.release();
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(IcmpSocketTest, InjectedClosedDescriptorErrors) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    const auto target = channel.target();
    const auto fd = socket.native_handle();
    ::close(fd);
    EXPECT_THROW(socket.send(icmp_message::make_echo_request(1, 2), target), socket_exception);
    EXPECT_THROW(ignore = socket.receive(target, 1, 2, milliseconds(10)), socket_exception);
    socket.release();
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(IcmpSocketTest, InjectedSourceBindAndLegacyTraceroute) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = neforce::test::make_unbound_icmp_socket();
    const auto source = ip_address::loopback(ports::undef, ip_family::inet4);
    EXPECT_NO_THROW(socket.bind_source(source));
    EXPECT_NO_THROW(socket.bind_source(source));
    ping_options ping_config;
    ping_config.source = source;
    ping_config.timeout = milliseconds(10);
    const auto result = socket.ping(channel.target(), ping_config);
    EXPECT_EQ(result.status, icmp_status::timeout);
    traceroute_options trace_config;
    trace_config.source = source;
    trace_config.max_hops = 1;
    trace_config.probes_per_hop = 1;
    trace_config.probe_timeout = milliseconds(10);
    trace_config.interval = milliseconds(0);
    const auto hops = socket.traceroute(channel.target(), trace_config);
    ASSERT_EQ(hops.size(), 1U);

    icmp_udp_channel legacy_channel;
    icmp_socket legacy_socket = legacy_channel.make_socket();
    legacy_channel.start([&legacy_channel](const icmp_message& request) {
        legacy_channel.send_packet(make_echo_reply_packet(request));
    });
    const auto legacy_hops = legacy_socket.traceroute(legacy_channel.target(), 1, milliseconds(100), 1);
    ASSERT_EQ(legacy_hops.size(), 1U);
    EXPECT_TRUE(legacy_hops[0].reached);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(IcmpSocketTest, OpenWithSourceAddress) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (!has_root()) {
        GTEST_SKIP() << "Root privileges required for raw ICMP socket";
    }
    icmp_socket socket;
    socket.bind_source(ip_address::loopback(ports::undef, ip_family::inet4));
    EXPECT_NO_THROW(socket.open());
    EXPECT_TRUE(socket.is_open());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}
