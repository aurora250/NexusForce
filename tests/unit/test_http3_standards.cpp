#include <gtest/gtest.h>
#include <NeForce/network/http/http3/http3_protocol.hpp>

using namespace neforce;
using namespace neforce::http;

namespace {
    http3_request_head make_request(const string& path = "/index") {
        http3_request_head head;
        head.method = "GET";
        head.scheme = "https";
        head.path = path;
        head.authority = "example.com";
        head.fields.push_back({"accept", "*/*"});
        return head;
    }

    string_view frame_payload(const http3_frame& frame) {
        return string_view(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
    }
} // namespace

TEST(Http3FrameTest, DataFrameRoundTrips) {
    const auto encoded = http3_frame_codec::encode_data("hello");
    byte_reader cursor(encoded.data(), encoded.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(http3_frame_codec::decode(cursor, frame, error));
    EXPECT_EQ(error, http3_error::no_error);
    EXPECT_EQ(frame.type, http3_frame_type::data);
    EXPECT_EQ(frame_payload(frame), "hello");
}

TEST(Http3FrameTest, GoawayAndMaxPushIdRoundTrip) {
    for (const auto& encoded: {http3_frame_codec::encode_goaway(123), http3_frame_codec::encode_max_push_id(7)}) {
        byte_reader cursor(encoded.data(), encoded.size());
        http3_frame frame;
        http3_error error = http3_error::no_error;
        ASSERT_TRUE(http3_frame_codec::decode(cursor, frame, error));
        EXPECT_GE(frame.payload.size(), 1u);
    }
}

TEST(Http3FrameTest, TruncatedFrameIsNotConsumed) {
    const auto encoded = http3_frame_codec::encode_data("payload");
    byte_reader cursor(encoded.data(), encoded.size() - 1);
    http3_frame frame;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode(cursor, frame, error));
}

TEST(Http3FrameTest, ReservedFrameTypeIsRejected) {
    byte_vector bytes = quic_varint_encode(0x02);
    quic_varint_encode(bytes, 0);
    byte_reader cursor(bytes.data(), bytes.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode(cursor, frame, error));
    EXPECT_EQ(error, http3_error::frame_unexpected);
}

TEST(Http3FrameTest, UnknownFrameTypeIsPreserved) {
    const byte_vector encoded = quic_varint_encode(0x21);
    byte_vector complete = encoded;
    quic_varint_encode(complete, 3);
    complete.push_back('x');
    complete.push_back('y');
    complete.push_back('z');

    byte_reader cursor(complete.data(), complete.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(http3_frame_codec::decode(cursor, frame, error));
    EXPECT_EQ(static_cast<uint64_t>(frame.type), 0x21u);
    EXPECT_EQ(frame_payload(frame), "xyz");
}

TEST(Http3SettingsTest, SettingsRoundTrip) {
    http3_settings settings;
    settings.qpack_max_table_capacity = 4096;
    settings.max_field_section_size = 65536;
    settings.qpack_blocked_streams = 16;
    settings.enable_connect_protocol = true;
    settings.h3_datagram = true;

    const auto frame = http3_frame_codec::encode_settings(settings);
    byte_reader cursor(frame.data(), frame.size());
    http3_frame decoded_frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(http3_frame_codec::decode(cursor, decoded_frame, error));
    EXPECT_EQ(decoded_frame.type, http3_frame_type::settings);

    http3_settings decoded;
    ASSERT_TRUE(http3_frame_codec::decode_settings(frame_payload(decoded_frame), decoded, error));
    EXPECT_EQ(decoded.qpack_max_table_capacity, 4096u);
    EXPECT_EQ(decoded.max_field_section_size, 65536u);
    EXPECT_EQ(decoded.qpack_blocked_streams, 16u);
    EXPECT_TRUE(decoded.enable_connect_protocol);
    EXPECT_TRUE(decoded.h3_datagram);
}

TEST(Http3SettingsTest, DuplicateSettingIsRejected) {
    byte_vector payload;
    quic_varint_encode(payload, http3_settings_qpack_max_table_capacity);
    quic_varint_encode(payload, 1);
    quic_varint_encode(payload, 0);
    quic_varint_encode(payload, http3_settings_qpack_max_table_capacity);
    quic_varint_encode(payload, 1);
    quic_varint_encode(payload, 1);

    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(
            string_view(reinterpret_cast<const char*>(payload.data()), payload.size()), settings, error));
    EXPECT_EQ(error, http3_error::settings_error);
}

TEST(Http3SettingsTest, InvalidBooleanSettingIsRejected) {
    byte_vector payload;
    quic_varint_encode(payload, http3_settings_enable_connect_protocol);
    quic_varint_encode(payload, 1);
    quic_varint_encode(payload, 2);

    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(
            string_view(reinterpret_cast<const char*>(payload.data()), payload.size()), settings, error));
    EXPECT_EQ(error, http3_error::settings_error);
}

TEST(Http3MessageTest, RequestHeadRoundTripsThroughQpack) {
    http3_message_codec codec;
    const auto encoded = codec.encode_request(0, make_request("/hello"), "body", true);
    EXPECT_FALSE(encoded.stream_data.empty());

    http3_stream_assembler assembler;
    assembler.feed(encoded.stream_data.data(), encoded.stream_data.size());
    http3_frame headers;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(assembler.next(headers, error));
    EXPECT_EQ(headers.type, http3_frame_type::headers);

    http3_request_head decoded;
    ASSERT_TRUE(codec.decode_request_head(
            0, string_view(reinterpret_cast<const char*>(headers.payload.data()), headers.payload.size()), decoded,
            error));
    EXPECT_EQ(decoded.method, "GET");
    EXPECT_EQ(decoded.scheme, "https");
    EXPECT_EQ(decoded.path, "/hello");
    EXPECT_EQ(decoded.authority, "example.com");
    ASSERT_EQ(decoded.fields.size(), 1u);
    EXPECT_EQ(decoded.fields[0].name, "accept");
}

TEST(Http3MessageTest, MissingMethodIsRejected) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({{":scheme", "https"}, {":path", "/"}, {":authority", "a"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(codec.decode_request_head(
            0, string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()),
            head, error));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3MessageTest, UppercaseFieldIsRejected) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"X-Test", "1"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(codec.decode_request_head(
            0, string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()),
            head, error));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3MessageTest, ForbiddenConnectionHeaderIsRejected) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"connection", "close"}},
            0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(codec.decode_request_head(
            0, string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()),
            head, error));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3MessageTest, ResponseRoundTripsThroughQpack) {
    http3_message_codec codec;
    vector<qpack_field> fields;
    fields.push_back({"content-type", "text/plain"});
    const auto encoded = codec.encode_response(0, 200, fields, "ok", true);

    http3_stream_assembler assembler;
    assembler.feed(encoded.stream_data.data(), encoded.stream_data.size());
    http3_frame headers;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(assembler.next(headers, error));

    http3_request_head decoded;
    ASSERT_TRUE(codec.decode_response_head(
            0, string_view(reinterpret_cast<const char*>(headers.payload.data()), headers.payload.size()), decoded,
            error));
    EXPECT_EQ(decoded.status, 200u);
    ASSERT_EQ(decoded.fields.size(), 1u);
    EXPECT_EQ(decoded.fields[0].name, "content-type");
}

TEST(Http3MessageTest, ResponseStatusIsDecoded) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({{":status", "204"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(codec.decode_request_head(
            0, string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()),
            head, error));
    EXPECT_EQ(head.status, 204u);
}

TEST(Http3StreamTest, AssemblerHandlesSplitFrames) {
    auto first = http3_frame_codec::encode_data("abc");
    auto second = http3_frame_codec::encode_data("def");
    byte_vector bytes = first;
    bytes.insert(bytes.end(), second.begin(), second.end());

    http3_stream_assembler assembler;
    assembler.feed(bytes.data(), 2);
    http3_frame frame;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(assembler.next(frame, error));

    assembler.feed(bytes.data() + 2, bytes.size() - 2);
    ASSERT_TRUE(assembler.next(frame, error));
    EXPECT_EQ(frame_payload(frame), "abc");
    ASSERT_TRUE(assembler.next(frame, error));
    EXPECT_EQ(frame_payload(frame), "def");
    EXPECT_FALSE(assembler.next(frame, error));
}

TEST(Http3StreamTest, SessionDispatchesRequestAndBody) {
    http3_session session;
    uint64_t received_stream = 0;
    string received_path;
    string received_body;

    session.on_request = [&](const uint64_t stream_id, const http3_request_head& head, const string_view body) {
        received_stream = stream_id;
        received_path = head.path;
        received_body = string(body.data(), body.size());
    };

    http3_message_codec encoder;
    const auto encoded = encoder.encode_request(0, make_request("/submit"), "payload", true);
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, encoded.stream_data.data(), encoded.stream_data.size(), true, false, error));
    EXPECT_EQ(received_stream, 0u);
    EXPECT_EQ(received_path, "/submit");
    EXPECT_EQ(received_body, "payload");
}

TEST(Http3StreamTest, SessionParsesControlSettings) {
    http3_session session;
    bool settings_called = false;
    session.on_control = [&](const http3_frame_type type, const string_view) {
        if (type == http3_frame_type::settings) {
            settings_called = true;
        }
    };

    const auto control = session.make_control_stream();
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(3, control.data(), control.size(), false, true, error));
    EXPECT_TRUE(session.settings_received());
    EXPECT_TRUE(settings_called);
}

TEST(Http3StreamTest, ControlStreamRequiresSettingsFirst) {
    http3_session session;
    const auto goaway = http3_frame_codec::encode_goaway(0);
    byte_vector control;
    quic_varint_encode(control, static_cast<uint64_t>(http3_stream_type::control));
    control.insert(control.end(), goaway.begin(), goaway.end());

    http3_error error = http3_error::no_error;
    EXPECT_FALSE(session.feed_stream(3, control.data(), control.size(), true, true, error));
    EXPECT_EQ(error, http3_error::missing_settings);
}

TEST(Http3StreamTest, DataOnControlStreamIsRejected) {
    http3_session session;
    const auto control = session.make_control_stream();
    const auto data = http3_frame_codec::encode_data("x");
    byte_vector bytes = control;
    bytes.insert(bytes.end(), data.begin(), data.end());

    http3_error error = http3_error::no_error;
    EXPECT_FALSE(session.feed_stream(3, bytes.data(), bytes.size(), false, true, error));
    EXPECT_EQ(error, http3_error::frame_unexpected);
}

TEST(Http3StreamTest, DuplicateSettingsOnControlStreamIsRejected) {
    http3_session session;
    const auto control = session.make_control_stream();
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(3, control.data(), control.size(), false, true, error));
    EXPECT_FALSE(session.feed_stream(3, control.data(), control.size(), false, true, error));
    EXPECT_EQ(error, http3_error::settings_error);
}

TEST(Http3StreamTest, UnexpectedFrameOnRequestStreamIsRejected) {
    http3_session session;
    const auto encoded = http3_frame_codec::encode_goaway(0);
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(session.feed_stream(0, encoded.data(), encoded.size(), false, false, error));
    EXPECT_EQ(error, http3_error::frame_unexpected);
}
