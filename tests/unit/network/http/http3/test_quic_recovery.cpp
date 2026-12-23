#include "../../../../../src/network/http/http3/quic_recovery.hpp"
#include <NeForce/network/http/http3/quic_protocol.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

TEST(QuicRecoveryTest, RttAndPtoTrackSamples) {
    quic_rtt_estimator rtt;
    rtt.update(100000);
    EXPECT_EQ(rtt.smoothed_rtt, milliseconds{100000});
    EXPECT_EQ(rtt.min_rtt, milliseconds{100000});
    rtt.update(120000);
    EXPECT_GT(rtt.smoothed_rtt, milliseconds{100000});
    EXPECT_LT(rtt.smoothed_rtt, milliseconds{120000});
    EXPECT_GE(rtt.pto(25000), rtt.smoothed_rtt);
}

TEST(QuicRecoveryTest, NewRenoGrowsAndCollapses) {
    quic_congestion_control cc;
    const uint64_t initial = cc.cwnd;
    ASSERT_TRUE(cc.on_packet_sent(1200));
    cc.on_packet_acked(1200);
    EXPECT_GT(cc.cwnd, initial);
    cc.on_packet_lost(1200);
    EXPECT_LT(cc.cwnd, initial);
    EXPECT_EQ(cc.ssthresh, cc.cwnd);
}

TEST(QuicRecoveryTest, LossDetectorFindsPacketThresholdLoss) {
    quic_loss_detector detector;
    detector.rtt.update(10000);
    for (uint64_t pn = 1; pn <= 5; ++pn) {
        quic_sent_packet packet;
        packet.packet_number = pn;
        packet.sent_time = 1000;
        packet.size = 1200;
        detector.on_packet_sent(packet);
    }
    uint64_t acked = 0;
    detector.on_ack(5, 12000, acked);
    EXPECT_EQ(acked, 6000u);
    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(13000, lost), 0u);
}

TEST(QuicRecoveryTest, LossDetectorUsesPacketOrder) {
    quic_loss_detector detector;
    detector.rtt.update(1000000);
    for (uint64_t pn = 1; pn <= 5; ++pn) {
        quic_sent_packet packet;
        packet.packet_number = pn;
        packet.sent_time = 0;
        packet.size = 1200;
        detector.on_packet_sent(packet);
    }
    uint64_t acked = 0;
    detector.on_ack(5, 1000, acked);
    EXPECT_EQ(detector.in_flight_packets(), 0u);
}

TEST(QuicRecoveryTest, TimeThresholdDoesNotDeclarePacketsAfterLargestAckLost) {
    quic_loss_detector detector;
    detector.rtt.update(10000);
    for (uint64_t pn = 8; pn <= 9; ++pn) {
        quic_sent_packet packet;
        packet.packet_number = pn;
        packet.sent_time = 0;
        packet.size = 1200;
        detector.on_packet_sent(packet);
    }
    uint64_t acked = 0;
    detector.on_ack(8, 10000, acked);
    EXPECT_EQ(acked, 1200u);
    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(20000, lost), 0u);
    EXPECT_TRUE(lost.empty());
    EXPECT_EQ(detector.in_flight_packets(), 1u);
}

TEST(QuicRecoveryTest, PathValidationAndMigration) {
    quic_path_manager manager;
    const byte_t challenge[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    ASSERT_TRUE(manager.begin_validation(7, challenge));
    byte_t wrong[8] = {8, 7, 6, 5, 4, 3, 2, 1};
    EXPECT_FALSE(manager.on_path_response(7, wrong));
    EXPECT_EQ(manager.state(7), quic_path_state::failed);

    ASSERT_TRUE(manager.begin_validation(8, challenge));
    EXPECT_TRUE(manager.on_path_response(8, challenge));
    EXPECT_TRUE(manager.migrate(8));
    EXPECT_EQ(manager.active_path(), 8u);
    EXPECT_EQ(manager.state(8), quic_path_state::validated);
}

TEST(QuicRecoveryTest, RttAppliesAckDelayAndReportsUninitializedPto) {
    quic_rtt_estimator empty;
    EXPECT_FALSE(empty.initialized);
    EXPECT_EQ(empty.pto(milliseconds{25000}), milliseconds{25333});

    quic_rtt_estimator rtt;
    rtt.update(milliseconds{100000});
    rtt.update(milliseconds{120000}, milliseconds{50000});
    EXPECT_EQ(rtt.latest_rtt, milliseconds{120000});
    EXPECT_EQ(rtt.min_rtt, milliseconds{100000});
    EXPECT_EQ(rtt.smoothed_rtt, milliseconds{100000});
    rtt.update(milliseconds{50000}, milliseconds{60000});
    EXPECT_EQ(rtt.latest_rtt, milliseconds{50000});
    EXPECT_EQ(rtt.min_rtt, milliseconds{50000});
    EXPECT_LT(rtt.smoothed_rtt, milliseconds{100000});
    EXPECT_GE(rtt.pto(milliseconds{25000}), milliseconds{50000});
}

TEST(QuicRecoveryTest, CongestionControlRejectsOversizedSendAndHandlesRecovery) {
    quic_congestion_control cc;
    cc.cwnd = 1200;
    cc.bytes_in_flight = 0;
    EXPECT_FALSE(cc.on_packet_sent(1201));
    EXPECT_EQ(cc.bytes_in_flight, 0u);

    cc.cwnd = 10000;
    cc.ssthresh = 5000;
    cc.recovery_start_time = milliseconds{100};
    cc.in_recovery = true;
    cc.bytes_in_flight = 100;
    cc.on_packet_acked(500, milliseconds{50}, milliseconds{200});
    EXPECT_TRUE(cc.in_recovery);
    EXPECT_EQ(cc.bytes_in_flight, 0u);
    EXPECT_EQ(cc.cwnd, 10000u);

    cc.bytes_in_flight = 1000;
    cc.on_packet_acked(500, milliseconds{101}, milliseconds{200});
    EXPECT_FALSE(cc.in_recovery);
    EXPECT_EQ(cc.bytes_in_flight, 500u);
    EXPECT_EQ(cc.cwnd, 10060u);

    cc.in_recovery = true;
    cc.bytes_in_flight = 100;
    cc.on_packet_lost(50, milliseconds{300});
    EXPECT_TRUE(cc.in_recovery);
    EXPECT_EQ(cc.bytes_in_flight, 50u);

    cc.in_recovery = false;
    cc.on_packet_lost(10, milliseconds{400});
    EXPECT_TRUE(cc.in_recovery);
    EXPECT_EQ(cc.recovery_start_time, milliseconds{400});
    EXPECT_EQ(cc.bytes_in_flight, 40u);
    EXPECT_EQ(cc.ssthresh, 5030u);

    quic_congestion_control direct;
    direct.bytes_in_flight = 100;
    direct.on_packet_lost(10);
    EXPECT_TRUE(direct.in_recovery);
    direct.on_recovery_start();
    EXPECT_TRUE(direct.in_recovery);
}

TEST(QuicRecoveryTest, PathManagerRejectsUnknownAndUnvalidatedPaths) {
    quic_path_manager manager;
    const byte_t response[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    EXPECT_FALSE(manager.on_path_response(1, response));
    EXPECT_EQ(manager.state(1), quic_path_state::failed);
    EXPECT_FALSE(manager.migrate(1));

    const byte_t challenge[8] = {8, 7, 6, 5, 4, 3, 2, 1};
    ASSERT_TRUE(manager.begin_validation(2, challenge));
    EXPECT_FALSE(manager.migrate(2));
    EXPECT_TRUE(manager.on_path_response(2, challenge));
    EXPECT_TRUE(manager.migrate(2));
    EXPECT_FALSE(manager.on_path_response(2, challenge));
    EXPECT_EQ(manager.state(2), quic_path_state::validated);
    EXPECT_FALSE(manager.migrate(1));
}

TEST(QuicRecoveryTest, LossDetectorFindsTimeThresholdLoss) {
    quic_loss_detector detector;
    detector.rtt.update(milliseconds{10000});
    quic_sent_packet early;
    early.packet_number = 1;
    early.sent_time = milliseconds{0};
    early.size = 100;
    detector.on_packet_sent(early);
    quic_sent_packet latest;
    latest.packet_number = 5;
    latest.sent_time = milliseconds{500};
    latest.size = 200;
    detector.on_packet_sent(latest);

    vector<quic_ack_range> ranges;
    quic_ack_range ack_range;
    ack_range.smallest = 5;
    ack_range.largest = 5;
    ranges.push_back(ack_range);
    uint64_t acked = 0;
    detector.on_ack(ranges, milliseconds{1000}, milliseconds{100}, acked);
    EXPECT_EQ(acked, 200u);

    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(milliseconds{50000}, lost), 100u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 1u);
    EXPECT_EQ(detector.in_flight_packets(), 0u);
}

TEST(QuicRecoveryTest, CongestionControlAllowsSendingAvailableWindow) {
    quic_congestion_control cc;
    cc.cwnd = 1200;
    cc.bytes_in_flight = 0;
    EXPECT_TRUE(cc.on_packet_sent(1200));
    EXPECT_EQ(cc.bytes_in_flight, 1200u);
    EXPECT_EQ(cc.available(), 0u);
    EXPECT_FALSE(cc.on_packet_sent(1));

    cc.cwnd = 5000;
    cc.bytes_in_flight = 1000;
    EXPECT_EQ(cc.available(), 4000u);
    EXPECT_TRUE(cc.on_packet_sent(4000));
    EXPECT_EQ(cc.bytes_in_flight, 5000u);
}

TEST(QuicRecoveryTest, CongestionControlUsesCongestionAvoidanceAtThreshold) {
    quic_congestion_control cc;
    cc.cwnd = 10000;
    cc.ssthresh = 10000;
    cc.bytes_in_flight = 1000;
    cc.on_packet_acked(1000);
    EXPECT_EQ(cc.bytes_in_flight, 0u);
    EXPECT_EQ(cc.cwnd, 10120u);
}

TEST(QuicRecoveryTest, LossDetectorAppliesOrderThresholdAtEquality) {
    quic_loss_detector detector;
    quic_sent_packet acked;
    acked.packet_number = 5;
    acked.sent_time = milliseconds{0};
    acked.size = 100;
    detector.on_packet_sent(acked);
    uint64_t acked_bytes = 0;
    detector.on_ack(5, milliseconds{0}, acked_bytes);
    EXPECT_EQ(acked_bytes, 100u);

    quic_sent_packet retransmitted;
    retransmitted.packet_number = 5;
    retransmitted.sent_time = milliseconds{1000};
    retransmitted.size = 100;
    detector.on_packet_sent(retransmitted);
    detector.packet_threshold = 0;
    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(milliseconds{0}, lost), 100u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 5u);
    EXPECT_EQ(detector.in_flight_packets(), 0u);
}

TEST(QuicRecoveryTest, PersistentCongestionCollapsesWindowToMinimum) {
    quic_congestion_control control;
    ASSERT_TRUE(control.on_packet_sent(1200));
    control.on_persistent_congestion(milliseconds{100});
    EXPECT_EQ(control.cwnd, 2u * control.max_datagram_size);
    EXPECT_FALSE(control.in_recovery);
}

TEST(QuicRecoveryTest, LossDetectorAppliesPacketThresholdAtEquality) {
    quic_loss_detector detector;
    quic_sent_packet acked;
    acked.packet_number = 5;
    acked.sent_time = milliseconds{0};
    acked.size = 100;
    detector.on_packet_sent(acked);
    quic_sent_packet pending;
    pending.packet_number = 2;
    pending.sent_time = milliseconds{1000};
    pending.size = 200;
    detector.on_packet_sent(pending);
    vector<quic_ack_range> ranges;
    quic_ack_range range;
    range.smallest = 5;
    range.largest = 5;
    ranges.push_back(range);
    uint64_t acked_bytes = 0;
    detector.on_ack(ranges, milliseconds{0}, milliseconds{0}, acked_bytes);
    EXPECT_EQ(acked_bytes, 100u);
    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(milliseconds{0}, lost), 200u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 2u);
    EXPECT_EQ(detector.in_flight_packets(), 0u);
}

TEST(QuicRecoveryTest, LossDetectorAppliesTimeThresholdAtLargestAcked) {
    quic_loss_detector detector;
    quic_sent_packet acked;
    acked.packet_number = 5;
    acked.sent_time = milliseconds{0};
    acked.size = 100;
    detector.on_packet_sent(acked);
    vector<quic_ack_range> ranges;
    quic_ack_range range;
    range.smallest = 5;
    range.largest = 5;
    ranges.push_back(range);
    uint64_t acked_bytes = 0;
    detector.on_ack(ranges, milliseconds{10000}, milliseconds{0}, acked_bytes);
    EXPECT_EQ(acked_bytes, 100u);

    quic_sent_packet retransmitted;
    retransmitted.packet_number = 5;
    retransmitted.sent_time = milliseconds{0};
    retransmitted.size = 300;
    detector.on_packet_sent(retransmitted);
    vector<quic_sent_packet> lost;
    EXPECT_EQ(detector.detect_lost(milliseconds{50000}, lost), 300u);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front().packet_number, 5u);
    EXPECT_EQ(detector.in_flight_packets(), 0u);
}
