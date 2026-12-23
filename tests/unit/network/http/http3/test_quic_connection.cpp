#include "../../../../../src/network/http/http3/quic_connection.hpp"
#include <helper/bytes.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using neforce::test::text_bytes;
using namespace neforce::http;

namespace {
    quic_frame make_stream(const uint64_t id, const uint64_t offset, const string& data, const bool fin = false) {
        quic_frame frame;
        frame.type = quic_frame_type::stream;
        frame.stream_id = id;
        frame.offset = byte_size{offset};
        frame.has_offset = offset != 0;
        frame.has_length = true;
        frame.fin = fin;
        frame.data.assign(reinterpret_cast<const byte_t*>(data.data()),
                          reinterpret_cast<const byte_t*>(data.data()) + data.size());
        return frame;
    }

} // namespace


TEST(QuicConnectionTest, ClientAndServerAllocateRfcStreamIds) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;

    ASSERT_TRUE(client.open_stream(true, id, error));
    EXPECT_EQ(id, 0u);
    ASSERT_TRUE(client.open_stream(true, id, error));
    EXPECT_EQ(id, 4u);
    ASSERT_TRUE(client.open_stream(false, id, error));
    EXPECT_EQ(id, 2u);

    ASSERT_TRUE(server.open_stream(true, id, error));
    EXPECT_EQ(id, 1u);
    ASSERT_TRUE(server.open_stream(false, id, error));
    EXPECT_EQ(id, 3u);
}

TEST(QuicConnectionTest, OpenStreamHonorsMaxStreams) {
    quic_connection client(quic_endpoint_role::client, 1_KB, 1_KB, 1);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    EXPECT_FALSE(client.open_stream(true, id, error));
    EXPECT_EQ(error, quic_connection_error::stream_limit);

    ASSERT_TRUE(client.receive_max_streams(false, 2));
    ASSERT_TRUE(client.open_stream(false, id, error));
    EXPECT_EQ(id, 2u);
}

TEST(QuicConnectionTest, ReclaimClosedStreamsRefreshesMaxStreams) {
    quic_connection server(quic_endpoint_role::server, 1_KB, 1_KB, 1);
    quic_connection_error error = quic_connection_error::none;
    const byte_t dummy = 0;
    ASSERT_TRUE(server.receive_stream(make_stream(0, 0, "a", true), error));
    byte_vector unread;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(0, unread, fin, error));
    quic_frame frame;
    ASSERT_TRUE(server.send_stream(0, &dummy, 0, true, frame, error));
    EXPECT_EQ(server.open_stream_count(), 1u);
    uint64_t bidi_limit = 0;
    uint64_t uni_limit = 0;
    ASSERT_TRUE(server.reclaim_closed_streams(bidi_limit, uni_limit));
    EXPECT_EQ(bidi_limit, 2u);
    EXPECT_EQ(uni_limit, 0u);
    EXPECT_EQ(server.open_stream_count(), 0u);
    EXPECT_TRUE(server.is_reclaimed_bidirectional_stream(0));
    ASSERT_TRUE(server.receive_stream(make_stream(4, 0, "b", false), error));
    EXPECT_EQ(server.open_stream_count(), 1u);
}

TEST(QuicConnectionTest, ReclaimedLocalStreamIgnoresLateStreamFrames) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    quic_frame frame;
    const byte_t request = 'q';
    ASSERT_TRUE(client.send_stream(id, &request, 1, true, frame, error));
    ASSERT_TRUE(client.receive_stream(make_stream(0, 0, "a", true), error));
    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(client.read_stream(0, data, fin, error));
    uint64_t bidi_limit = 0;
    uint64_t uni_limit = 0;
    static_cast<void>(client.reclaim_closed_streams(bidi_limit, uni_limit));
    EXPECT_EQ(client.open_stream_count(), 0u);
    EXPECT_TRUE(client.is_reclaimed_bidirectional_stream(0));
    EXPECT_TRUE(client.receive_stream(make_stream(0, 0, "a", true), error));
    EXPECT_EQ(error, quic_connection_error::none);
    EXPECT_EQ(client.open_stream_count(), 0u);
}

TEST(QuicConnectionTest, BidirectionalStreamCarriesDataAndFin) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));

    quic_frame frame;
    const string request = "hello";
    ASSERT_TRUE(client.send_stream(id, text_bytes((request).view()).data(), request.size(), true, frame, error));
    EXPECT_EQ(frame.offset, 0_B);
    EXPECT_TRUE(frame.fin);
    ASSERT_TRUE(server.receive_stream(frame, error));

    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(id, data, fin, error));
    EXPECT_EQ(string(reinterpret_cast<const char*>(data.data()), data.size()), "hello");
    EXPECT_TRUE(fin);
    EXPECT_EQ(server.find_stream(id)->state, quic_stream_state::half_closed_remote);

    const string response = "world";
    ASSERT_TRUE(server.send_stream(id, text_bytes((response).view()).data(), response.size(), true, frame, error));
    ASSERT_TRUE(client.receive_stream(frame, error));
    data.clear();
    ASSERT_TRUE(client.read_stream(id, data, fin, error));
    EXPECT_EQ(string(reinterpret_cast<const char*>(data.data()), data.size()), "world");
    EXPECT_TRUE(fin);
    EXPECT_EQ(client.find_stream(id)->state, quic_stream_state::closed);
}

TEST(QuicConnectionTest, OutOfOrderSegmentsAreReassembled) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;

    quic_frame late = make_stream(0, 3, "def", true);
    ASSERT_TRUE(server.receive_stream(late, error));
    byte_vector data;
    bool fin = false;
    EXPECT_FALSE(server.read_stream(0, data, fin, error));

    quic_frame first = make_stream(0, 0, "abc", false);
    ASSERT_TRUE(server.receive_stream(first, error));
    ASSERT_TRUE(server.read_stream(0, data, fin, error));
    EXPECT_EQ(string(reinterpret_cast<const char*>(data.data()), data.size()), "abcdef");
    EXPECT_TRUE(fin);
}

TEST(QuicConnectionTest, StreamFlowControlIsEnforced) {
    quic_connection client(quic_endpoint_role::client, 1_KB, 4_B, 10);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    quic_frame frame;
    const string value = "12345";
    EXPECT_FALSE(client.send_stream(id, text_bytes((value).view()).data(), value.size(), false, frame, error));
    EXPECT_EQ(error, quic_connection_error::stream_flow_control);
}

TEST(QuicConnectionTest, ConnectionFlowControlIsEnforced) {
    quic_connection client(quic_endpoint_role::client, 8_B, 1_KB, 10);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    quic_frame frame;
    const string value = "123456789";
    EXPECT_FALSE(client.send_stream(id, text_bytes((value).view()).data(), value.size(), false, frame, error));
    EXPECT_EQ(error, quic_connection_error::connection_flow_control);
}

TEST(QuicConnectionTest, MaxDataAndMaxStreamDataRaiseLimits) {
    quic_connection client(quic_endpoint_role::client, 4_B, 4_B, 10);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    ASSERT_TRUE(client.receive_max_data(100_B));
    ASSERT_TRUE(client.receive_max_stream_data(id, 100_B, error));
    quic_frame frame;
    const string value = "1234567890";
    ASSERT_TRUE((client.send_stream(id, text_bytes((value).view()).data(), value.size(), false, frame, error)));
    EXPECT_EQ(frame.offset, 0_B);
}

TEST(QuicConnectionTest, ReceiveMaxDataIsMonotonic) {
    quic_connection client(quic_endpoint_role::client, 1_KB);
    EXPECT_TRUE(client.receive_max_data(4_KB));
    EXPECT_FALSE(client.receive_max_data(1_KB));
    EXPECT_EQ(client.max_data_remote(), 4_KB);
}

TEST(QuicConnectionTest, AckTrackerBoundsHistoryAndKeepsMostRecentPacket) {
    quic_ack_tracker tracker;
    for (uint64_t packet = 0; packet < 1024; packet += 2) {
        tracker.receive(packet);
    }
    EXPECT_EQ(tracker.largest_received(), 1022u);
    ASSERT_LE(tracker.ranges().size(), 64u);
    EXPECT_EQ(tracker.ranges().front().largest, 1022u);
    tracker.receive(1021);
    EXPECT_EQ(tracker.ranges().front().largest, 1022u);
    EXPECT_EQ(tracker.ranges().front().smallest, 1020u);
}

TEST(QuicConnectionTest, AckTrackerMergesIntervals) {
    quic_connection client(quic_endpoint_role::client);
    client.on_packet_received(quic_packet_space::application, 5);
    client.on_packet_received(quic_packet_space::application, 3);
    client.on_packet_received(quic_packet_space::application, 4);
    client.on_packet_received(quic_packet_space::application, 7);
    client.on_packet_received(quic_packet_space::application, 5);

    const quic_frame ack = client.make_ack(quic_packet_space::application);
    EXPECT_EQ(ack.largest_acknowledged, 7u);
    ASSERT_EQ(ack.ack_ranges.size(), 2u);
    EXPECT_EQ(ack.ack_ranges[0].smallest, 7u);
    EXPECT_EQ(ack.ack_ranges[0].largest, 7u);
    EXPECT_EQ(ack.ack_ranges[1].smallest, 3u);
    EXPECT_EQ(ack.ack_ranges[1].largest, 5u);
}

TEST(QuicConnectionTest, SeparatePacketNumberSpaces) {
    quic_connection client(quic_endpoint_role::client);
    client.on_packet_received(quic_packet_space::initial, 1);
    client.on_packet_received(quic_packet_space::handshake, 9);
    EXPECT_EQ(client.make_ack(quic_packet_space::initial).largest_acknowledged, 1u);
    EXPECT_EQ(client.make_ack(quic_packet_space::handshake).largest_acknowledged, 9u);
    EXPECT_TRUE(client.make_ack(quic_packet_space::application).ack_ranges.empty());
}

TEST(QuicConnectionTest, ResetStreamHonorsFinalSize) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    quic_frame stream = make_stream(0, 0, "abc", false);
    ASSERT_TRUE(server.receive_stream(stream, error));

    quic_frame reset;
    reset.type = quic_frame_type::reset_stream;
    reset.stream_id = 0;
    reset.final_size = 2_B;
    EXPECT_FALSE(server.receive_reset_stream(reset, error));
    EXPECT_EQ(error, quic_connection_error::final_size);

    reset.final_size = 3_B;
    ASSERT_TRUE(server.receive_reset_stream(reset, error));
    EXPECT_TRUE(server.find_stream(0)->fin_received);
}

TEST(QuicConnectionTest, InvalidDirectionIsRejected) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    quic_frame frame = make_stream(3, 0, "x", false);
    EXPECT_FALSE(server.receive_stream(frame, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);
}

TEST(QuicConnectionTest, FinalSizeConflictIsRejected) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    ASSERT_TRUE((server.receive_stream(make_stream(0, 0, "abc", true), error)));
    EXPECT_FALSE((server.receive_stream(make_stream(0, 0, "abcd", false), error)));
    EXPECT_EQ(error, quic_connection_error::final_size);
}

TEST(QuicConnectionTest, OverlappingFragmentsChargeOnlyTheHighestOffset) {
    quic_connection server(quic_endpoint_role::server, 10_B, 10_B);
    quic_connection_error error = quic_connection_error::none;
    ASSERT_TRUE(server.receive_stream(make_stream(0, 7, "hij", true), error));
    ASSERT_TRUE(server.receive_stream(make_stream(0, 3, "de"), error));
    ASSERT_TRUE(server.receive_stream(make_stream(0, 4, "efgh"), error));
    ASSERT_TRUE(server.receive_stream(make_stream(0, 7, "hij", true), error));
    EXPECT_EQ(server.total_received(), 10_B);
    EXPECT_EQ(server.find_stream(0)->receive_offset, 0_B);
    EXPECT_FALSE(server.receive_stream(make_stream(4, 0, "x"), error));
    EXPECT_EQ(error, quic_connection_error::connection_flow_control);

    ASSERT_TRUE(server.receive_stream(make_stream(0, 0, "abcdefghi"), error));
    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(0, data, fin, error));
    EXPECT_EQ(data, text_bytes("abcdefghij"));
    EXPECT_TRUE(fin);
    EXPECT_TRUE(server.find_stream(0)->out_of_order_segments.empty());
    EXPECT_EQ(server.total_received(), 10_B);
}

TEST(QuicConnectionTest, CreditReplenishesOnlyNewlyConsumedContiguousBytes) {
    quic_connection server(quic_endpoint_role::server, 6_B, 6_B);
    quic_connection_error error = quic_connection_error::none;
    quic_frame connection_credit;
    quic_frame stream_credit;
    ASSERT_TRUE(server.receive_stream(make_stream(0, 3, "def"), error));
    EXPECT_FALSE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));
    EXPECT_FALSE(server.extend_receive_credit(4, 1_B, connection_credit, stream_credit));
    ASSERT_TRUE(server.receive_stream(make_stream(0, 0, "abc"), error));
    EXPECT_FALSE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));

    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(0, data, fin, error));
    ASSERT_TRUE(server.extend_receive_credit(0, 2_B, connection_credit, stream_credit));
    EXPECT_EQ(connection_credit.type, quic_frame_type::max_data);
    EXPECT_EQ(connection_credit.maximum_data, 8u);
    EXPECT_EQ(stream_credit.type, quic_frame_type::max_stream_data);
    EXPECT_EQ(stream_credit.stream_id, 0u);
    EXPECT_EQ(stream_credit.maximum_stream_data, 8u);
    EXPECT_FALSE(server.extend_receive_credit(0, 5_B, connection_credit, stream_credit));
    EXPECT_EQ(server.max_data_local(), 8_B);
    ASSERT_TRUE(server.extend_receive_credit(0, 4_B, connection_credit, stream_credit));
    EXPECT_EQ(connection_credit.maximum_data, 12u);
    EXPECT_EQ(stream_credit.maximum_stream_data, 12u);

    ASSERT_TRUE(server.receive_stream(make_stream(0, 1, "bcdef"), error));
    EXPECT_FALSE(server.read_stream(0, data, fin, error));
    EXPECT_FALSE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));
    EXPECT_FALSE(server.extend_receive_credit(0, 0_B, connection_credit, stream_credit));
    ASSERT_TRUE(server.receive_stream(make_stream(0, 5, "fghijkl", true), error));
    ASSERT_TRUE(server.read_stream(0, data, fin, error));
    EXPECT_EQ(data, text_bytes("ghijkl"));
    EXPECT_TRUE(fin);
    ASSERT_TRUE(server.extend_receive_credit(0, 6_B, connection_credit, stream_credit));
    EXPECT_EQ(server.total_received(), 12_B);
    EXPECT_EQ(connection_credit.maximum_data, 18u);
    EXPECT_EQ(stream_credit.maximum_stream_data, 18u);
}

TEST(QuicConnectionTest, CreditSaturatesEachWindowIndependently) {
    quic_connection server(quic_endpoint_role::server, byte_size{quic_varint_max - 1}, byte_size{quic_varint_max - 3});
    quic_connection_error error = quic_connection_error::none;
    ASSERT_TRUE(server.receive_stream(make_stream(0, 0, "abcd"), error));
    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(0, data, fin, error));

    quic_frame connection_credit;
    quic_frame stream_credit;
    ASSERT_TRUE(server.extend_receive_credit(0, 2_B, connection_credit, stream_credit));
    EXPECT_EQ(connection_credit.maximum_data, quic_varint_max);
    EXPECT_EQ(stream_credit.maximum_stream_data, quic_varint_max - 1);
    ASSERT_TRUE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));
    EXPECT_EQ(connection_credit.type, quic_frame_type::padding);
    EXPECT_EQ(stream_credit.maximum_stream_data, quic_varint_max);
    EXPECT_FALSE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));
    EXPECT_EQ(server.find_stream(0)->receive_consumed_, 4_B);
}

TEST(QuicConnectionTest, FinUsesHighestOffsetAndIsDeliveredOnce) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    ASSERT_TRUE(server.receive_stream(make_stream(2, 3, "def"), error));
    EXPECT_FALSE(server.receive_stream(make_stream(2, 2, "", true), error));
    EXPECT_EQ(error, quic_connection_error::final_size);
    ASSERT_TRUE(server.receive_stream(make_stream(2, 6, "", true), error));
    EXPECT_FALSE(server.receive_stream(make_stream(2, 7, "", true), error));
    EXPECT_EQ(error, quic_connection_error::final_size);
    ASSERT_TRUE(server.receive_stream(make_stream(2, 0, "abc"), error));

    byte_vector data;
    bool fin = false;
    ASSERT_TRUE(server.read_stream(2, data, fin, error));
    EXPECT_EQ(data, text_bytes("abcdef"));
    EXPECT_TRUE(fin);
    ASSERT_TRUE(server.receive_stream(make_stream(2, 6, "", true), error));
    EXPECT_FALSE(server.read_stream(2, data, fin, error));
    EXPECT_FALSE(fin);
    EXPECT_EQ(server.total_received(), 6_B);
}

TEST(QuicConnectionTest, ResetChargesFinalSizeButDoesNotReplenishUnreadBytes) {
    quic_connection server(quic_endpoint_role::server, 8_B, 10_B);
    quic_connection_error error = quic_connection_error::none;
    ASSERT_TRUE(server.receive_stream(make_stream(0, 3, "def"), error));

    quic_frame reset;
    reset.type = quic_frame_type::reset_stream;
    reset.stream_id = 0;
    reset.final_size = 5_B;
    EXPECT_FALSE(server.receive_reset_stream(reset, error));
    EXPECT_EQ(error, quic_connection_error::final_size);
    reset.final_size = 11_B;
    EXPECT_FALSE(server.receive_reset_stream(reset, error));
    EXPECT_EQ(error, quic_connection_error::stream_flow_control);
    reset.final_size = 9_B;
    EXPECT_FALSE(server.receive_reset_stream(reset, error));
    EXPECT_EQ(error, quic_connection_error::connection_flow_control);
    EXPECT_EQ(server.total_received(), 6_B);
    reset.final_size = 8_B;
    ASSERT_TRUE(server.receive_reset_stream(reset, error));
    ASSERT_TRUE(server.receive_reset_stream(reset, error));
    EXPECT_EQ(server.total_received(), 8_B);
    EXPECT_FALSE(server.receive_stream(make_stream(4, 0, "x"), error));
    EXPECT_EQ(error, quic_connection_error::connection_flow_control);
    ASSERT_TRUE(server.receive_stream(make_stream(0, 0, "abcdefgh", true), error));
    byte_vector data;
    bool fin = false;
    EXPECT_FALSE(server.read_stream(0, data, fin, error));
    quic_frame connection_credit;
    quic_frame stream_credit;
    EXPECT_FALSE(server.extend_receive_credit(0, 1_B, connection_credit, stream_credit));
}

TEST(QuicConnectionTest, ReceiveRejectsUnencodableOffsetsAndOutOfRangeStreamIds) {
    quic_connection server(quic_endpoint_role::server, 1_KB, 1_KB, 2);
    quic_connection_error error = quic_connection_error::none;
    EXPECT_FALSE(server.receive_stream(make_stream(0, quic_varint_max, "x"), error));
    EXPECT_EQ(error, quic_connection_error::frame_error);
    EXPECT_FALSE(server.receive_stream(make_stream(quic_varint_max + 1, 0, "x"), error));
    EXPECT_EQ(error, quic_connection_error::frame_error);
    EXPECT_FALSE(server.receive_stream(make_stream(8, 0, "x"), error));
    EXPECT_EQ(error, quic_connection_error::stream_limit);
    EXPECT_EQ(server.open_stream_count(), 0u);
    EXPECT_EQ(server.total_received(), 0_B);
}

TEST(QuicConnectionTest, InitialPeerCreditReplacesDefaultsAndUsesPeerPerspective) {
    quic_connection client(quic_endpoint_role::client);
    quic_transport_parameters parameters;
    parameters.initial_max_data = 8_B;
    parameters.initial_max_stream_data_bidi_local = 4_B;
    parameters.initial_max_stream_data_bidi_remote = 3_B;
    parameters.initial_max_stream_data_uni = 2_B;
    parameters.initial_max_streams_bidi = 1_B;
    parameters.initial_max_streams_uni = 1_B;
    ASSERT_TRUE(client.set_initial_peer_credit(parameters));
    EXPECT_FALSE(client.set_initial_peer_credit(parameters));
    EXPECT_EQ(client.max_data_remote(), 8_B);
    EXPECT_EQ(client.max_data_local(), 1_MB);

    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    EXPECT_EQ(client.find_stream(id)->max_send_data, 3_B);
    EXPECT_FALSE(client.open_stream(true, id, error));
    ASSERT_TRUE(client.open_stream(false, id, error));
    EXPECT_EQ(client.find_stream(id)->max_send_data, 2_B);
    ASSERT_TRUE(client.receive_stream(make_stream(1, 0, "x"), error));
    EXPECT_EQ(client.find_stream(1)->max_send_data, 4_B);
    ASSERT_TRUE(client.receive_stream(make_stream(3, 0, "x"), error));
    EXPECT_EQ(client.find_stream(3)->max_send_data, 0_B);

    ASSERT_TRUE(client.receive_max_data(10_B));
    ASSERT_TRUE(client.receive_max_stream_data(1, 5_B, error));
    EXPECT_EQ(client.max_data_remote(), 10_B);
    EXPECT_EQ(client.find_stream(1)->max_send_data, 5_B);
}

TEST(QuicConnectionTest, AckTrackerMakeAckReportsRanges) {
    quic_connection connection(quic_endpoint_role::client);
    connection.on_packet_received(quic_packet_space::initial, 3);
    const quic_frame ack = connection.make_ack(quic_packet_space::initial);
    EXPECT_EQ(ack.type, quic_frame_type::ack);
    EXPECT_EQ(ack.largest_acknowledged, 3u);
    ASSERT_EQ(ack.ack_ranges.size(), 1u);
    EXPECT_EQ(ack.ack_ranges[0].smallest, 3u);
    EXPECT_EQ(ack.ack_ranges[0].largest, 3u);
    EXPECT_TRUE(connection.make_ack(quic_packet_space::handshake).ack_ranges.empty());

    const quic_connection& readonly = connection;
    EXPECT_EQ(readonly.find_stream(9), nullptr);
}

TEST(QuicConnectionTest, RejectsUnknownAndWrongDirectionStreams) {
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    byte_vector data;
    bool fin = false;
    EXPECT_FALSE(server.read_stream(0, data, fin, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);

    quic_frame out;
    const byte_t value = 'x';
    EXPECT_FALSE(server.send_stream(0, &value, 1, false, out, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);

    uint64_t uni = 0;
    ASSERT_TRUE(server.open_stream(false, uni, error));
    EXPECT_EQ(uni, 3u);
    EXPECT_FALSE(server.receive_stream(make_stream(uni, 0, "x"), error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);

    ASSERT_TRUE(server.receive_stream(make_stream(2, 0, "x"), error));
    EXPECT_FALSE(server.send_stream(2, &value, 1, false, out, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);
}

TEST(QuicConnectionTest, RejectsSendAfterFinAndInvalidCreditUpdates) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    quic_frame frame;
    const byte_t value = 'x';
    ASSERT_TRUE(client.send_stream(id, &value, 1, true, frame, error));
    EXPECT_FALSE(client.send_stream(id, &value, 1, false, frame, error));
    EXPECT_EQ(error, quic_connection_error::stream_state);

    EXPECT_FALSE(client.receive_max_stream_data(99, 1_B, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);
    EXPECT_FALSE(client.receive_max_stream_data(id, 1_B, error));
    EXPECT_EQ(error, quic_connection_error::frame_error);
    EXPECT_FALSE(client.receive_max_streams(true, 5));
    EXPECT_TRUE(client.receive_max_streams(true, 100));
}

TEST(QuicConnectionTest, RejectsMalformedResetStreamAndLocallyInitiatedUniReset) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection_error error = quic_connection_error::none;
    quic_frame wrong;
    wrong.type = quic_frame_type::ping;
    EXPECT_FALSE(client.receive_reset_stream(wrong, error));
    EXPECT_EQ(error, quic_connection_error::frame_error);

    wrong.type = quic_frame_type::reset_stream;
    wrong.final_size = byte_size{1ULL << 62};
    EXPECT_FALSE(client.receive_reset_stream(wrong, error));
    EXPECT_EQ(error, quic_connection_error::frame_error);

    uint64_t uni = 0;
    ASSERT_TRUE(client.open_stream(false, uni, error));
    quic_frame reset;
    reset.type = quic_frame_type::reset_stream;
    reset.stream_id = uni;
    reset.final_size = 0_B;
    EXPECT_FALSE(client.receive_reset_stream(reset, error));
    EXPECT_EQ(error, quic_connection_error::invalid_stream);

    quic_connection limited(quic_endpoint_role::server, 1_KB, 1_KB, 0);
    quic_frame remote_reset;
    remote_reset.type = quic_frame_type::reset_stream;
    remote_reset.stream_id = 0;
    remote_reset.final_size = 0_B;
    EXPECT_FALSE(limited.receive_reset_stream(remote_reset, error));
    EXPECT_EQ(error, quic_connection_error::stream_limit);
}
