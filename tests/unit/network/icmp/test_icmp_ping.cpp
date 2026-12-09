#include <NeForce/network/icmp/icmp_ping.hpp>
#include <NeForce/network/icmp/icmp_traceroute.hpp>
#include <gtest/gtest.h>
#include "../../../helper/async.hpp"
#include "../../../helper/utils.hpp"
using namespace neforce;
using namespace neforce::icmp;

namespace {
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
