#include "../../../../../src/network/http/http3/quic_recovery.hpp"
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
