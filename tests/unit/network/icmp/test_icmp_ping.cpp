#include <NeForce/network/icmp/icmp_ping.hpp>
#include <NeForce/network/icmp/icmp_traceroute.hpp>
#include <helper/async.hpp>
#include <helper/icmp_helpers.hpp>
#include <helper/network_helpers.hpp>
#include <helper/utils.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::icmp;
using neforce::test::ipv4_packet;
#ifdef NEFORCE_PLATFORM_POSIX
using neforce::test::icmp_udp_channel;
using neforce::test::make_destination_unreachable_packet;
using neforce::test::make_echo_reply_packet;
using neforce::test::make_parameter_problem_packet;
using neforce::test::make_time_exceeded_packet;
#endif

namespace {
    ip_address loopback4() { return ip_address::loopback(ports::undef, ip_family::inet4); }

#ifdef NEFORCE_PLATFORM_POSIX
    vector<traceroute_hop> injected_traceroute_once(const int response) {
        icmp_udp_channel channel;
        icmp_socket socket = channel.make_socket();
        if (response != 3) {
            channel.start([&channel, response](const icmp_message& request) {
                if (response == 0) {
                    channel.send_packet(make_destination_unreachable_packet(request, 3));
                } else if (response == 1) {
                    channel.send_packet(make_parameter_problem_packet(request, 0, 12));
                } else if (response == 2) {
                    channel.send_packet(make_time_exceeded_packet(request, 1));
                }
            });
        }
        traceroute_options options;
        options.max_hops = 1;
        options.probes_per_hop = 1;
        options.probe_timeout = milliseconds(20);
        options.interval = milliseconds(0);
        options.payload = byte_vector{0x5A};
        return socket.traceroute(channel.target(), options);
    }
#endif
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

TEST(IcmpPingTest, InjectedTransportStatisticsAndErrorReplies) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    size_t stage = 0;
    channel.start([&channel, &stage](const icmp_message& request) {
        switch (stage++) {
            case 0:
                return;
            case 1:
                channel.send_packet(make_destination_unreachable_packet(request, 3));
                return;
            case 2:
                channel.send_packet(make_time_exceeded_packet(request, 0));
                return;
            case 3:
                channel.send_packet(make_time_exceeded_packet(request, 1));
                return;
            case 4:
                channel.send_packet(make_parameter_problem_packet(request, 0, 12));
                return;
            case 5:
                this_thread::sleep_for(milliseconds(30));
                break;
            case 6:
                break;
            case 7:
                this_thread::sleep_for(milliseconds(100));
                break;
            default:
                break;
        }
        channel.send_packet(make_echo_reply_packet(request));
    });
    ping_options options;
    options.count = 8;
    options.interval = milliseconds(1);
    options.timeout = milliseconds(300);
    options.payload = byte_vector{0x01, 0x02, 0x03};
    icmp_ping engine(socket);
    const auto report = engine.run(channel.target(), options);
    ASSERT_EQ(report.replies.size(), 8U);
    EXPECT_EQ(report.replies[0].status, icmp_status::timeout);
    EXPECT_EQ(report.replies[1].status, icmp_status::unreachable);
    EXPECT_EQ(report.replies[2].status, icmp_status::ttl_exceeded);
    EXPECT_EQ(report.replies[3].status, icmp_status::error);
    ASSERT_TRUE(report.replies[3].error.has_value());
    EXPECT_EQ(report.replies[3].error->message, "fragment reassembly time exceeded");
    EXPECT_EQ(report.replies[4].status, icmp_status::parameter_problem);
    EXPECT_TRUE(report.replies[5].success);
    EXPECT_TRUE(report.replies[6].success);
    EXPECT_TRUE(report.replies[7].success);
    EXPECT_EQ(report.statistics.sent, 8U);
    EXPECT_EQ(report.statistics.received, 3U);
    EXPECT_EQ(report.statistics.errors, 4U);
    milliseconds expected_min = report.replies[5].rtt;
    milliseconds expected_max = report.replies[5].rtt;
    for (size_t index = 6; index < report.replies.size(); ++index) {
        if (!report.replies[index].success) {
            continue;
        }
        if (report.replies[index].rtt < expected_min) {
            expected_min = report.replies[index].rtt;
        }
        if (report.replies[index].rtt > expected_max) {
            expected_max = report.replies[index].rtt;
        }
    }
    EXPECT_EQ(report.statistics.min_rtt, expected_min);
    EXPECT_EQ(report.statistics.max_rtt, expected_max);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, InjectedTransportAllTimeoutStatistics) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    ping_options options;
    options.count = 2;
    options.interval = milliseconds(0);
    options.timeout = milliseconds(10);
    icmp_ping engine(socket);
    const auto report = engine.run(channel.target(), options);
    ASSERT_EQ(report.replies.size(), 2U);
    EXPECT_EQ(report.statistics.received, 0U);
    EXPECT_EQ(report.statistics.avg_rtt.count(), 0);
    EXPECT_EQ(report.statistics.stddev_rtt, 0.0);
    EXPECT_EQ(report.statistics.loss_percent, 100.0);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, InjectedValidationAndPayload) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    ping_options options;
    options.timeout = milliseconds(10);
    EXPECT_THROW(ignore = socket.ping(ip_address{}, options), value_exception);
    auto ipv6 = ip_address::parse("::1", ports::undef);
    ASSERT_TRUE(ipv6.has_value());
    EXPECT_THROW(ignore = socket.ping(*ipv6, options), value_exception);
    options.ttl = 0;
    EXPECT_THROW(ignore = socket.ping(channel.target(), options), value_exception);
    options.ttl = 64;
    options.payload_size = 65508;
    EXPECT_THROW(ignore = socket.ping(channel.target(), options), value_exception);
    options.payload_size = 0;
    options.payload = byte_vector(65508, byte_t{0});
    EXPECT_THROW(ignore = socket.ping(channel.target(), options), value_exception);
    options.payload.clear();
    const char data[] = {'a', 'b'};
    const auto result = socket.ping(channel.target(), milliseconds(10), 9, data, sizeof(data));
    EXPECT_EQ(result.status, icmp_status::timeout);
    EXPECT_EQ(result.sequence, 9);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, InjectedAsyncPingPayloadAndSequence) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    channel.start([&channel](const icmp_message& request) { channel.send_packet(make_echo_reply_packet(request)); });
    reactor ioc;
    const char data[] = {'x', 'y'};
    const auto outcome = ::test::run(
            ioc, socket.async_ping(channel.target(), milliseconds(200), 11, data, sizeof(data)), seconds(2));
    ASSERT_TRUE(outcome);
    EXPECT_TRUE(outcome->success);
    EXPECT_EQ(outcome->sequence, 11);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, InjectedTracerouteMultiHopAndTimeout) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_udp_channel channel;
    icmp_socket socket = channel.make_socket();
    channel.start([&channel](const icmp_message& request) {
        const auto echo = request.echo();
        if (!echo.has_value()) {
            return;
        }
        const int ttl = static_cast<int>(echo->sequence >> 8U);
        const int probe = static_cast<int>(echo->sequence & 0xFFU);
        if (ttl == 1) {
            channel.send_packet(make_time_exceeded_packet(request, 0, 2));
        } else if (ttl == 2 && probe == 1) {
            channel.send_packet(make_echo_reply_packet(request));
        }
    });
    traceroute_options options;
    options.max_hops = 3;
    options.probes_per_hop = 2;
    options.probe_timeout = milliseconds(30);
    options.interval = milliseconds(1);
    options.payload_size = 4;
    const auto hops = socket.traceroute(channel.target(), options);
    ASSERT_EQ(hops.size(), 2U);
    ASSERT_EQ(hops[0].rtt.size(), 2U);
    EXPECT_TRUE(hops[0].address.is_valid());
    ASSERT_EQ(hops[1].rtt.size(), 2U);
    EXPECT_EQ(hops[1].rtt[0].count(), -1);
    EXPECT_TRUE(hops[1].reached);
    EXPECT_GE(hops[1].rtt[1].count(), 0);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, InjectedTracerouteErrorResponses) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto destination = injected_traceroute_once(0);
    ASSERT_EQ(destination.size(), 1U);
    EXPECT_TRUE(destination[0].unreachable);
    ASSERT_TRUE(destination[0].error.has_value());
    EXPECT_EQ(destination[0].error->type, icmp_type::destination_unreachable);

    const auto parameter = injected_traceroute_once(1);
    ASSERT_EQ(parameter.size(), 1U);
    EXPECT_FALSE(parameter[0].unreachable);
    ASSERT_TRUE(parameter[0].error.has_value());
    EXPECT_EQ(parameter[0].error->type, icmp_type::parameter_problem);

    const auto reassembly = injected_traceroute_once(2);
    ASSERT_EQ(reassembly.size(), 1U);
    EXPECT_FALSE(reassembly[0].unreachable);
    ASSERT_TRUE(reassembly[0].error.has_value());
    EXPECT_EQ(reassembly[0].error->type, icmp_type::time_exceeded);
    EXPECT_EQ(reassembly[0].error->message, "fragment reassembly time exceeded");

    const auto timeout = injected_traceroute_once(3);
    ASSERT_EQ(timeout.size(), 1U);
    EXPECT_FALSE(timeout[0].address.is_valid());
    EXPECT_EQ(timeout[0].rtt.size(), 1U);
    EXPECT_EQ(timeout[0].rtt[0].count(), -1);
    EXPECT_FALSE(timeout[0].reached);
    EXPECT_FALSE(timeout[0].error.has_value());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST(IcmpPingTest, AsyncTracerouteReportsUnopenedSocket) {
#ifdef NEFORCE_PLATFORM_POSIX
    icmp_socket socket;
    reactor ioc;
    traceroute_options options;
    options.max_hops = 1;
    options.probes_per_hop = 1;
    options.probe_timeout = milliseconds(10);
    icmp_traceroute tracer(socket);
    const auto outcome = ::test::run(ioc, tracer.async_run(loopback4(), options));
    ASSERT_FALSE(outcome);
    EXPECT_TRUE(outcome.error());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}
