#include <gtest/gtest.h>
#include <NeForce/core/string/string.hpp>
#include <NeForce/network/http/http3/quic_connection.hpp>
using namespace neforce;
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

    byte_vector bytes_of(const string& value) {
        return byte_vector(reinterpret_cast<const byte_t*>(value.data()),
                           reinterpret_cast<const byte_t*>(value.data()) + value.size());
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

TEST(QuicConnectionTest, BidirectionalStreamCarriesDataAndFin) {
    quic_connection client(quic_endpoint_role::client);
    quic_connection server(quic_endpoint_role::server);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));

    quic_frame frame;
    const string request = "hello";
    ASSERT_TRUE(client.send_stream(id, bytes_of(request).data(), request.size(), true, frame, error));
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
    ASSERT_TRUE(server.send_stream(id, bytes_of(response).data(), response.size(), true, frame, error));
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
    EXPECT_FALSE(client.send_stream(id, bytes_of(value).data(), value.size(), false, frame, error));
    EXPECT_EQ(error, quic_connection_error::stream_flow_control);
}

TEST(QuicConnectionTest, ConnectionFlowControlIsEnforced) {
    quic_connection client(quic_endpoint_role::client, 8_B, 1_KB, 10);
    quic_connection_error error = quic_connection_error::none;
    uint64_t id = 0;
    ASSERT_TRUE(client.open_stream(true, id, error));
    quic_frame frame;
    const string value = "123456789";
    EXPECT_FALSE(client.send_stream(id, bytes_of(value).data(), value.size(), false, frame, error));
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
    ASSERT_TRUE((client.send_stream(id, bytes_of(value).data(), value.size(), false, frame, error)));
    EXPECT_EQ(frame.offset, 0_B);
}

TEST(QuicConnectionTest, ReceiveMaxDataIsMonotonic) {
    quic_connection client(quic_endpoint_role::client, 1_KB);
    EXPECT_TRUE(client.receive_max_data(4_KB));
    EXPECT_FALSE(client.receive_max_data(1_KB));
    EXPECT_EQ(client.max_data_remote(), 4_KB);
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
