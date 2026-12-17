#include <NeForce/network/icmp/icmp_ping.hpp>
#include <NeForce/network/icmp/icmp_traceroute.hpp>
#include <helper/async.hpp>
#include <helper/network_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::icmp;
using neforce::test::ipv4_packet;

namespace {
    ip_address loopback4() { return ip_address::loopback(ports::undef, ip_family::inet4); }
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
    const auto outcome = ::test::run(ioc, engine.async_run(loopback4(), options), seconds(3));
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
    const auto outcome = ::test::run(ioc, tracer.async_run(loopback4(), options), seconds(3));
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

TEST(IcmpPingTest, UnopenedSocketEngineDelegation) {
    icmp_socket socket;
    const auto loopback = loopback4();
    ping_options options;
    options.count = 1;
    options.timeout = milliseconds(100);
    icmp_ping engine(socket);
    EXPECT_THROW(ignore = engine.ping(loopback, options), value_exception);
    EXPECT_THROW(ignore = engine.run(loopback, options), value_exception);

    ping_options bad_payload;
    bad_payload.timeout = milliseconds(100);
    bad_payload.payload_size = 65508;
    EXPECT_THROW(ignore = engine.run(loopback, bad_payload), value_exception);

    traceroute_options trace_options;
    trace_options.max_hops = 1;
    trace_options.probes_per_hop = 1;
    trace_options.probe_timeout = milliseconds(100);
    icmp_traceroute tracer(socket);
    EXPECT_THROW(ignore = tracer.run(loopback, trace_options), value_exception);
}
