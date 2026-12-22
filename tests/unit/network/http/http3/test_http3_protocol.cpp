#include "../../../../../src/network/http/http3/http3_peer_control.hpp"
#include <NeForce/network/http/http3/http3_protocol.hpp>
#include <gtest/gtest.h>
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

    string_view wire_view(const byte_vector& data) {
        return string_view(reinterpret_cast<const char*>(data.data()), data.size());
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
    EXPECT_EQ(frame, (byte_vector{0x04, 0x0e, 0x01, 0x50, 0x00, 0x06, 0x80, 0x01, 0x00, 0x00, 0x07, 0x10, 0x08, 0x01,
                                  0x33, 0x01}));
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
    quic_varint_encode(payload, 0);
    quic_varint_encode(payload, http3_settings_qpack_max_table_capacity);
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
    quic_varint_encode(payload, 2);

    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(
            string_view(reinterpret_cast<const char*>(payload.data()), payload.size()), settings, error));
    EXPECT_EQ(error, http3_error::settings_error);
}

TEST(Http3SettingsTest, TruncatedSettingValueIsFrameError) {
    const char payload[] = {0x01};
    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(string_view(payload, sizeof(payload)), settings, error));
    EXPECT_EQ(error, http3_error::frame_error);
}

TEST(Http3SettingsTest, ReservedSettingsAreRejected) {
    for (const char id: {0x00, 0x02, 0x03, 0x04, 0x05}) {
        const char payload[] = {id, 0};
        http3_settings settings;
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(http3_frame_codec::decode_settings(string_view(payload, sizeof(payload)), settings, error));
        EXPECT_EQ(error, http3_error::settings_error);
    }
}

TEST(Http3SettingsTest, UnknownSettingWithNonMinimalValueIsIgnored) {
    const char payload[] = {0x21, 0x40, 0x01, 0x07, 0x0a};
    http3_settings settings;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(http3_frame_codec::decode_settings(string_view(payload, sizeof(payload)), settings, error));
    EXPECT_EQ(settings.qpack_blocked_streams, 10u);
    EXPECT_EQ(error, http3_error::no_error);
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

TEST(Http3MessageTest, MissingAuthorityIsRejected) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({{":method", "GET"}, {":scheme", "https"}, {":path", "/"}}, 0);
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
    ASSERT_TRUE(codec.decode_response_head(
            0, string_view(reinterpret_cast<const char*>(section.field_section.data()), section.field_section.size()),
            head, error));
    EXPECT_EQ(head.status, 204u);
    EXPECT_FALSE(codec.decode_request_head(0, wire_view(section.field_section), head, error));
    EXPECT_EQ(error, http3_error::message_error);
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

TEST(Http3StreamTest, TrailersAreDispatchedWithRequest) {
    http3_session session;
    http3_message_codec codec;
    const auto request = codec.encode_request(0, make_request("/submit"), "payload", true);
    const auto trailers = codec.encoder().encode(vector<qpack_field>{{"x-checksum", "ok"}}, 0);
    const auto encoded_trailers = http3_frame_codec::encode(
            http3_frame_type::headers,
            string_view(reinterpret_cast<const char*>(trailers.field_section.data()), trailers.field_section.size()));
    bool called = false;
    session.on_request = [&](uint64_t, const http3_request_head& head, string_view body) {
        called = true;
        EXPECT_EQ(head.path, "/submit");
        EXPECT_EQ(body, "payload");
        ASSERT_EQ(head.trailers.size(), 1u);
        EXPECT_EQ(head.trailers.front().name, "x-checksum");
        EXPECT_EQ(head.trailers.front().value, "ok");
    };
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, request.stream_data.data(), request.stream_data.size(), false, false, error));
    EXPECT_FALSE(called);
    EXPECT_TRUE(session.feed_stream(0, encoded_trailers.data(), encoded_trailers.size(), true, false, error));
    EXPECT_TRUE(called);
}

TEST(Http3StreamTest, TruncatedRequestIsNotDispatched) {
    http3_session session;
    http3_message_codec codec;
    const auto request = codec.encode_request(0, make_request("/submit"), "payload", true);
    bool called = false;
    session.on_request = [&](uint64_t, const http3_request_head&, string_view) { called = true; };
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(
            session.feed_stream(0, request.stream_data.data(), request.stream_data.size() - 1, true, false, error));
    EXPECT_EQ(error, http3_error::request_incomplete);
    EXPECT_FALSE(called);
}

TEST(Http3StreamTest, BufferedRequestBudgetRejectsOversizedInput) {
    http3_session session;
    const byte_vector oversized(11 * 1024 * 1024, 0);
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(session.feed_stream(0, oversized.data(), oversized.size(), false, false, error));
    EXPECT_EQ(error, http3_error::excessive_load);
    EXPECT_TRUE(session.feed_stream(0, nullptr, 0, true, false, error));
    http3_message_codec codec;
    const auto request = codec.encode_request(4, make_request("/ok"), "", true);
    EXPECT_TRUE(session.feed_stream(4, request.stream_data.data(), request.stream_data.size(), true, false, error));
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
    const auto settings = http3_frame_codec::encode_settings({});
    EXPECT_FALSE(session.feed_stream(3, settings.data(), settings.size(), false, true, error));
    EXPECT_EQ(error, http3_error::frame_unexpected);
}

TEST(Http3StreamTest, UnexpectedFrameOnRequestStreamIsRejected) {
    http3_session session;
    const auto encoded = http3_frame_codec::encode_goaway(0);
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(session.feed_stream(0, encoded.data(), encoded.size(), false, false, error));
    EXPECT_EQ(error, http3_error::frame_unexpected);
}

TEST(Http3PeerControlTest, DecodesFragmentedStreamTypeSettingsAndGoaway) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_settings settings;
    settings.max_field_section_size = 1024;
    const auto settings_frame = http3_frame_codec::encode_settings(settings);
    const auto goaway = http3_frame_codec::encode_goaway(128);
    const byte_vector prefix{0x40, 0x00};
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(peer.feed(3, prefix.data(), 1, false, error));
    ASSERT_TRUE(peer.feed(3, prefix.data() + 1, 1, false, error));
    for (size_t i = 0; i < settings_frame.size(); ++i) {
        EXPECT_FALSE(peer.settings_received());
        ASSERT_TRUE(peer.feed(3, settings_frame.data() + i, 1, false, error));
    }
    EXPECT_TRUE(peer.settings_received());
    EXPECT_EQ(peer.settings().max_field_section_size, 1024u);
    for (size_t i = 0; i < goaway.size(); ++i) {
        EXPECT_FALSE(peer.goaway_id());
        ASSERT_TRUE(peer.feed(3, goaway.data() + i, 1, false, error));
    }
    ASSERT_TRUE(peer.goaway_id());
    EXPECT_EQ(*peer.goaway_id(), 128u);
    const auto lower = http3_frame_codec::encode_goaway(4);
    ASSERT_TRUE(peer.feed(3, lower.data(), lower.size(), false, error));
    EXPECT_EQ(*peer.goaway_id(), 4u);
    EXPECT_FALSE(peer.feed(3, goaway.data(), goaway.size(), false, error));
    EXPECT_EQ(error, http3_error::id_error);
}

TEST(Http3PeerControlTest, CriticalStreamsRejectDuplicatesFinAndReset) {
    for (const byte_t stream_type: {byte_t{0}, byte_t{2}, byte_t{3}}) {
        neforce::http::inner::http3_peer_control duplicate(false);
        neforce::http::inner::http3_peer_control finished(false);
        neforce::http::inner::http3_peer_control reset(false);
        http3_error error = http3_error::no_error;
        ASSERT_TRUE(duplicate.feed(3, &stream_type, 1, false, error));
        EXPECT_FALSE(duplicate.feed(7, &stream_type, 1, false, error));
        EXPECT_EQ(error, http3_error::stream_creation_error);
        EXPECT_FALSE(finished.feed(3, &stream_type, 1, true, error));
        EXPECT_EQ(error, http3_error::closed_critical_stream);
        ASSERT_TRUE(reset.feed(3, &stream_type, 1, false, error));
        EXPECT_FALSE(reset.reset_stream(3, error));
        EXPECT_EQ(error, http3_error::closed_critical_stream);
    }
}

TEST(Http3PeerControlTest, OverlongControlFrameIsExcessiveLoad) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const byte_vector overlong{0x07, 0xc0, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00};
    EXPECT_FALSE(peer.feed(3, overlong.data(), overlong.size(), false, error));
    EXPECT_EQ(error, http3_error::excessive_load);
}

TEST(Http3PeerControlTest, EncoderStreamClosedInsideInstructionIsClosedCriticalStream) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t encoder_type = 2;
    ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
    const byte_t prefix = 0x3f;
    ASSERT_TRUE(peer.feed(3, &prefix, 1, false, error));
    EXPECT_FALSE(peer.feed(3, nullptr, 0, true, error));
    EXPECT_EQ(error, http3_error::closed_critical_stream);
}

TEST(Http3PeerControlTest, StaticQpackAcceptsZeroCapacityAndCancellation) {
    neforce::http::inner::http3_peer_control peer(false);
    const byte_vector encoder{0x02, 0x20};
    const byte_vector decoder{0x03, 0x7f, 0x01};
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(peer.feed(3, encoder.data(), encoder.size(), false, error));
    ASSERT_TRUE(peer.feed(7, decoder.data(), 2, false, error));
    ASSERT_TRUE(peer.feed(7, decoder.data() + 2, 1, false, error));
}

TEST(Http3PeerControlTest, StaticQpackRejectsInstructionsThatRequireDynamicState) {
    for (const byte_t instruction: {byte_t{0x21}, byte_t{0x40}}) {
        neforce::http::inner::http3_peer_control peer(false);
        const byte_vector encoder{0x02, instruction};
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(peer.feed(3, encoder.data(), encoder.size(), false, error));
        EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
    }
    for (const byte_t instruction: {byte_t{0x01}, byte_t{0x80}}) {
        neforce::http::inner::http3_peer_control peer(false);
        const byte_vector decoder{0x03, instruction};
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(peer.feed(3, decoder.data(), decoder.size(), false, error));
        EXPECT_EQ(error, http3_error::qpack_decoder_stream_error);
    }
}

TEST(Http3MessageTest, ValidatesContentLengthAndResponsePseudoFields) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto valid = encoder.encode({{":status", "200"}, {"content-length", "3, 3"}, {"content-length", "03"}}, 0);
    ASSERT_TRUE(codec.decode_response_head(0, wire_view(valid.field_section), head, error));
    ASSERT_TRUE(head.content_length);
    EXPECT_EQ(*head.content_length, 3u);

    const vector<vector<qpack_field>> invalid{
            {{":status", "200"}, {":method", "GET"}},
            {{":status", "200"}, {":status", "204"}},
            {{":status", "0200"}},
            {{":status", "204"}, {"content-length", "0"}},
            {{":status", "200"}, {"content-length", "3, 4"}},
            {{":status", "200"}, {"content-length", "3,"}},
            {{":status", "200"}, {"content-length", "18446744073709551616"}},
    };
    for (const auto& fields: invalid) {
        const auto section = encoder.encode(fields, 0);
        EXPECT_FALSE(codec.decode_response_head(0, wire_view(section.field_section), head, error));
        EXPECT_EQ(error, http3_error::message_error);
    }
}

TEST(Http3MessageTest, ValidatesTrailerNamesAndValues) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    vector<qpack_field> trailers;
    http3_error error = http3_error::no_error;
    const auto valid = encoder.encode({{"x-checksum", "ok"}}, 0);
    ASSERT_TRUE(codec.decode_trailers(0, wire_view(valid.field_section), trailers, error));
    ASSERT_EQ(trailers.size(), 1u);
    EXPECT_EQ(trailers.front().name, "x-checksum");
    for (const qpack_field& field: vector<qpack_field>{
                 {":status", "200"}, {"content-length", "3"}, {"connection", "close"}, {"x-checksum", " ok"}}) {
        const auto section = encoder.encode({field}, 0);
        EXPECT_FALSE(codec.decode_trailers(0, wire_view(section.field_section), trailers, error));
        EXPECT_EQ(error, http3_error::message_error);
    }
}

TEST(Http3StreamTest, RequestLengthMismatchDoesNotDispatchAndDoesNotPoisonOtherStreams) {
    http3_session session;
    http3_message_codec codec;
    auto head = make_request();
    head.fields.push_back({"content-length", "3"});
    vector<uint64_t> dispatched;
    session.on_request = [&](uint64_t id, const http3_request_head&, string_view) { dispatched.push_back(id); };
    http3_error error = http3_error::no_error;
    const auto too_long = codec.encode_request(0, head, "four");
    EXPECT_FALSE(session.feed_stream(0, too_long.stream_data.data(), too_long.stream_data.size(), false, false, error));
    EXPECT_EQ(error, http3_error::message_error);
    EXPECT_TRUE(session.reset_peer_stream(0, error));
    const auto too_short = codec.encode_request(4, head, "ab");
    ASSERT_TRUE(
            session.feed_stream(4, too_short.stream_data.data(), too_short.stream_data.size(), false, false, error));
    EXPECT_FALSE(session.feed_stream(4, nullptr, 0, true, false, error));
    EXPECT_EQ(error, http3_error::message_error);
    EXPECT_TRUE(dispatched.empty());
    const auto exact = codec.encode_request(8, head, "abc");
    ASSERT_TRUE(session.feed_stream(8, exact.stream_data.data(), exact.stream_data.size(), true, false, error));
    ASSERT_EQ(dispatched.size(), 1u);
    EXPECT_EQ(dispatched.front(), 8u);
}

TEST(Http3MessageTest, QpackDecodeErrorsMapToDecompressionFailure) {
    http3_message_codec codec;
    http3_error error = http3_error::no_error;
    const char truncated_section[] = {0x00};
    http3_request_head head;
    EXPECT_FALSE(codec.decode_request_head(0, string_view(truncated_section, sizeof(truncated_section)), head, error));
    EXPECT_EQ(error, http3_error::qpack_decompression_failed);

    error = http3_error::no_error;
    vector<qpack_field> trailers;
    EXPECT_FALSE(codec.decode_trailers(0, string_view(truncated_section, sizeof(truncated_section)), trailers, error));
    EXPECT_EQ(error, http3_error::qpack_decompression_failed);

    byte_vector invalid_instruction;
    qpack_encode_integer(99, 6, 0xC0, invalid_instruction);
    invalid_instruction.push_back(0x00);
    EXPECT_FALSE(codec.feed_encoder_stream(invalid_instruction.data(), invalid_instruction.size(), error));
    EXPECT_EQ(error, http3_error::qpack_decompression_failed);

    byte_vector capacity_instruction;
    qpack_encode_integer(1, 5, 0x20, capacity_instruction);
    EXPECT_FALSE(codec.feed_encoder_stream(capacity_instruction.data(), capacity_instruction.size(), error));
    EXPECT_EQ(error, http3_error::qpack_decompression_failed);
}

TEST(Http3MessageTest, RejectsMalformedPseudoFieldsAndFieldValues) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto expect_message_error = [&](const vector<qpack_field>& fields, const bool response) {
        const auto section = encoder.encode(fields, 0);
        error = http3_error::no_error;
        const string_view payload(reinterpret_cast<const char*>(section.field_section.data()),
                                  section.field_section.size());
        const bool decoded = response ? codec.decode_response_head(0, payload, head, error)
                                      : codec.decode_request_head(0, payload, head, error);
        EXPECT_FALSE(decoded);
        EXPECT_EQ(error, http3_error::message_error);
    };

    const vector<vector<qpack_field>> request_invalid{
            {{":method", "GET"}, {":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}},
            {{":method", "GET"}, {":scheme", "https"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":path", "/"}, {":authority", "a"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {":authority", "a"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {":unknown", "x"}},
            {{":method", "GET"},
             {":scheme", "https"},
             {":path", "/"},
             {":authority", "a"},
             {"x-regular", "1"},
             {":path", "/"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"x-a", "\x01"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"te", "gzip"}},
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"content-length", "x"}},
            {{":method", "GE T"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}},
    };
    for (const auto& fields: request_invalid) {
        expect_message_error(fields, false);
    }

    const vector<vector<qpack_field>> response_invalid{
            {{":status", "abc"}},
            {{":status", "099"}},
            {{":status", "600"}},
            {{":status", "101"}},
            {{":status", "200"}, {"te", "trailers"}},
    };
    for (const auto& fields: response_invalid) {
        expect_message_error(fields, true);
    }
}

TEST(Http3StreamTest, PendingFrameLengthHandlesPartialHeaders) {
    http3_stream_assembler assembler;
    EXPECT_FALSE(assembler.pending_frame_length().has_value());
    const auto encoded = http3_frame_codec::encode_data("abc");
    ASSERT_GE(encoded.size(), 3u);
    assembler.feed(encoded.data(), 1);
    EXPECT_FALSE(assembler.pending_frame_length().has_value());
    assembler.feed(encoded.data() + 1, 1);
    const auto pending = assembler.pending_frame_length();
    ASSERT_TRUE(pending.has_value());
    EXPECT_EQ(*pending, 3u);
    assembler.feed(encoded.data() + 2, encoded.size() - 2);
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(assembler.next(frame, error));
    EXPECT_EQ(frame_payload(frame), "abc");
    assembler.clear();
    EXPECT_EQ(assembler.buffered_bytes(), 0u);
}

TEST(Http3PeerControlTest, IgnoresUnknownStreamsAndRejectsPushStreams) {
    for (const bool local_is_server: {false, true}) {
        neforce::http::inner::http3_peer_control peer(local_is_server);
        http3_error error = http3_error::no_error;
        const byte_t push_type = 0x01;
        EXPECT_FALSE(peer.feed(3, &push_type, 1, false, error));
        EXPECT_EQ(error, local_is_server ? http3_error::stream_creation_error : http3_error::id_error);
    }

    neforce::http::inner::http3_peer_control peer(true);
    http3_error error = http3_error::no_error;
    const byte_t unknown_type = 0x21;
    ASSERT_TRUE(peer.feed(11, &unknown_type, 1, false, error));
    ASSERT_TRUE(peer.feed(11, &unknown_type, 1, false, error));
    ASSERT_TRUE(peer.feed(11, nullptr, 0, true, error));
}

TEST(Http3PeerControlTest, AcceptsUnknownControlFramesAndRejectsMalformedPayloads) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const auto settings = http3_frame_codec::encode_settings({});
    ASSERT_TRUE(peer.feed(3, settings.data(), settings.size(), false, error));

    const auto unknown = http3_frame_codec::encode(static_cast<http3_frame_type>(0x21), string_view("xyz", 3));
    ASSERT_TRUE(peer.feed(3, unknown.data(), unknown.size(), false, error));

    const auto malformed = http3_frame_codec::encode(http3_frame_type::goaway, string_view());
    EXPECT_FALSE(peer.feed(3, malformed.data(), malformed.size(), false, error));
    EXPECT_EQ(error, http3_error::frame_error);

    neforce::http::inner::http3_peer_control trailing(false);
    error = http3_error::no_error;
    ASSERT_TRUE(trailing.feed(3, &control_type, 1, false, error));
    ASSERT_TRUE(trailing.feed(3, settings.data(), settings.size(), false, error));
    byte_vector payload;
    quic_varint_encode(payload, 0);
    payload.push_back(0x00);
    const auto with_trailing = http3_frame_codec::encode(
            http3_frame_type::goaway, string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
    EXPECT_FALSE(trailing.feed(3, with_trailing.data(), with_trailing.size(), false, error));
    EXPECT_EQ(error, http3_error::frame_error);
}

TEST(Http3PeerControlTest, ValidatesGoawayAndMaxPushIdIdentifiers) {
    const auto start_control = [](neforce::http::inner::http3_peer_control& peer, const uint64_t stream_id) {
        http3_error error = http3_error::no_error;
        const byte_t control_type = 0;
        EXPECT_TRUE(peer.feed(stream_id, &control_type, 1, false, error));
        const auto settings = http3_frame_codec::encode_settings({});
        EXPECT_TRUE(peer.feed(stream_id, settings.data(), settings.size(), false, error));
    };

    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        start_control(peer, 3);
        const auto goaway = http3_frame_codec::encode_goaway(5);
        EXPECT_FALSE(peer.feed(3, goaway.data(), goaway.size(), false, error));
        EXPECT_EQ(error, http3_error::id_error);
    }
    {
        neforce::http::inner::http3_peer_control peer(true);
        http3_error error = http3_error::no_error;
        start_control(peer, 3);
        const auto larger = http3_frame_codec::encode_max_push_id(5);
        ASSERT_TRUE(peer.feed(3, larger.data(), larger.size(), false, error));
        const auto smaller = http3_frame_codec::encode_max_push_id(3);
        EXPECT_FALSE(peer.feed(3, smaller.data(), smaller.size(), false, error));
        EXPECT_EQ(error, http3_error::id_error);
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        start_control(peer, 3);
        const auto max_push_id = http3_frame_codec::encode_max_push_id(0);
        EXPECT_FALSE(peer.feed(3, max_push_id.data(), max_push_id.size(), false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        neforce::http::inner::http3_peer_control peer(true);
        http3_error error = http3_error::no_error;
        start_control(peer, 3);
        auto make_cancel = [](const uint64_t push_id) {
            byte_vector payload;
            quic_varint_encode(payload, push_id);
            return http3_frame_codec::encode(
                    http3_frame_type::cancel_push,
                    string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
        };
        const auto before_max = make_cancel(0);
        EXPECT_FALSE(peer.feed(3, before_max.data(), before_max.size(), false, error));
        EXPECT_EQ(error, http3_error::id_error);
        const auto max_push_id = http3_frame_codec::encode_max_push_id(5);
        ASSERT_TRUE(peer.feed(3, max_push_id.data(), max_push_id.size(), false, error));
        const auto too_large = make_cancel(6);
        EXPECT_FALSE(peer.feed(3, too_large.data(), too_large.size(), false, error));
        EXPECT_EQ(error, http3_error::id_error);
        const auto accepted = make_cancel(3);
        ASSERT_TRUE(peer.feed(3, accepted.data(), accepted.size(), false, error));
    }
}

TEST(Http3PeerControlTest, LimitsUnidentifiedStreamsAndCleansUpFragments) {
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t partial_prefix = 0xC0;
        for (uint64_t id = 0; id < 1024; ++id) {
            ASSERT_TRUE(peer.feed(id, &partial_prefix, 1, false, error));
        }
        EXPECT_FALSE(peer.feed(1024, &partial_prefix, 1, false, error));
        EXPECT_EQ(error, http3_error::excessive_load);
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t first_byte = 0xC0;
        const byte_t second_byte = 0x00;
        ASSERT_TRUE(peer.feed(5, &first_byte, 1, false, error));
        ASSERT_TRUE(peer.feed(5, &second_byte, 1, true, error));
        EXPECT_EQ(error, http3_error::no_error);
    }
}

TEST(Http3PeerControlTest, ResetClearsIgnoredAndFragmentState) {
    const auto accept_control_after_reset = [](neforce::http::inner::http3_peer_control& peer, const uint64_t stream_id,
                                               const bool ignored) {
        http3_error error = http3_error::no_error;
        if (ignored) {
            const byte_t unknown_type = 0x21;
            ASSERT_TRUE(peer.feed(stream_id, &unknown_type, 1, false, error));
        } else {
            const byte_t partial_prefix = 0xC0;
            ASSERT_TRUE(peer.feed(stream_id, &partial_prefix, 1, false, error));
        }
        ASSERT_TRUE(peer.reset_stream(stream_id, error));
        const byte_t control_type = 0;
        ASSERT_TRUE(peer.feed(stream_id, &control_type, 1, false, error));
        const auto settings = http3_frame_codec::encode_settings({});
        ASSERT_TRUE(peer.feed(stream_id, settings.data(), settings.size(), false, error));
        EXPECT_TRUE(peer.settings_received());
    };

    {
        neforce::http::inner::http3_peer_control peer(false);
        accept_control_after_reset(peer, 11, true);
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        accept_control_after_reset(peer, 13, false);
    }
}

TEST(Http3PeerControlTest, EncoderStreamRejectsNonZeroAndOversizedInstructions) {
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t encoder_type = 0x02;
        ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
        const byte_vector oversized(17, 0x20);
        EXPECT_FALSE(peer.feed(3, oversized.data(), oversized.size(), false, error));
        EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t encoder_type = 0x02;
        ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
        const byte_vector nonzero = byte_vector{0x3F, 0x00};
        EXPECT_FALSE(peer.feed(3, nonzero.data(), nonzero.size(), false, error));
        EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
    }
}

TEST(Http3PeerControlTest, ControlStreamEnforcesBufferLimit) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const byte_vector oversized(64 * 1024 + 1, 0x00);
    EXPECT_FALSE(peer.feed(3, oversized.data(), oversized.size(), false, error));
    EXPECT_EQ(error, http3_error::excessive_load);
}

TEST(Http3StreamTest, RejectsFramesOutOfOrder) {
    {
        http3_session session;
        http3_error error = http3_error::no_error;
        const auto data = http3_frame_codec::encode_data("x");
        EXPECT_FALSE(session.feed_stream(0, data.data(), data.size(), false, false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        http3_session session;
        http3_message_codec codec;
        http3_error error = http3_error::no_error;
        const auto request = codec.encode_request(0, make_request("/x"), "", false);
        ASSERT_TRUE(
                session.feed_stream(0, request.stream_data.data(), request.stream_data.size(), false, false, error));
        const auto trailers = codec.encoder().encode({{"x-trailer", "1"}}, 0);
        const auto trailer_frame = http3_frame_codec::encode(
                http3_frame_type::headers, string_view(reinterpret_cast<const char*>(trailers.field_section.data()),
                                                       trailers.field_section.size()));
        ASSERT_TRUE(session.feed_stream(0, trailer_frame.data(), trailer_frame.size(), false, false, error));
        EXPECT_FALSE(session.feed_stream(0, trailer_frame.data(), trailer_frame.size(), false, false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        http3_session session;
        http3_message_codec codec;
        http3_error error = http3_error::no_error;
        const auto request = codec.encode_request(4, make_request("/x"), "", false);
        ASSERT_TRUE(
                session.feed_stream(4, request.stream_data.data(), request.stream_data.size(), false, false, error));
        const auto trailers = codec.encoder().encode({{"x-trailer", "1"}}, 4);
        const auto trailer_frame = http3_frame_codec::encode(
                http3_frame_type::headers, string_view(reinterpret_cast<const char*>(trailers.field_section.data()),
                                                       trailers.field_section.size()));
        ASSERT_TRUE(session.feed_stream(4, trailer_frame.data(), trailer_frame.size(), false, false, error));
        const auto data = http3_frame_codec::encode_data("x");
        EXPECT_FALSE(session.feed_stream(4, data.data(), data.size(), false, false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        http3_session session;
        http3_error error = http3_error::no_error;
        const byte_t control_type = 0;
        ASSERT_TRUE(session.feed_stream(3, &control_type, 1, false, true, error));
        EXPECT_FALSE(session.reset_peer_stream(3, error));
        EXPECT_EQ(error, http3_error::closed_critical_stream);
    }
}

TEST(Http3StreamTest, RejectsOversizedHeaders) {
    http3_session session;
    http3_error error = http3_error::no_error;
    const string oversized(64 * 1024 + 1, 'x');
    const auto frame =
            http3_frame_codec::encode(http3_frame_type::headers, string_view(oversized.data(), oversized.size()));
    EXPECT_FALSE(session.feed_stream(0, frame.data(), frame.size(), false, false, error));
    EXPECT_EQ(error, http3_error::excessive_load);
}

TEST(Http3SettingsTest, TruncatedSettingIdentifierIsFrameError) {
    const char payload[] = {0x40};
    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(string_view(payload, sizeof(payload)), settings, error));
    EXPECT_EQ(error, http3_error::frame_error);
}

TEST(Http3SettingsTest, InvalidDatagramBooleanSettingIsRejected) {
    byte_vector payload;
    quic_varint_encode(payload, http3_settings_h3_datagram);
    quic_varint_encode(payload, 2);
    http3_settings settings;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(http3_frame_codec::decode_settings(
            string_view(reinterpret_cast<const char*>(payload.data()), payload.size()), settings, error));
    EXPECT_EQ(error, http3_error::settings_error);
}

TEST(Http3MessageTest, FeedEncoderStreamAcceptsZeroCapacityAndExposesQpackState) {
    http3_message_codec codec;
    http3_error error = http3_error::no_error;
    byte_vector capacity;
    qpack_encode_integer(0, 5, 0x20, capacity);
    ASSERT_TRUE(codec.feed_encoder_stream(capacity.data(), capacity.size(), error));
    EXPECT_EQ(error, http3_error::no_error);
    EXPECT_TRUE(codec.take_decoder_stream().empty());
    EXPECT_FALSE(codec.decoder().has_error());
    EXPECT_TRUE(codec.encoder().huffman_enabled());
}

TEST(Http3MessageTest, EncodeRequestSkipsEmptyComponentsAndPseudoFields) {
    http3_message_codec codec;
    http3_request_head head;
    head.method = "GET";
    head.fields.push_back({":path", "/ignored"});
    head.fields.push_back({"x-test", "1"});
    const auto encoded = codec.encode_request(0, head, "", true);
    http3_stream_assembler assembler;
    assembler.feed(encoded.stream_data.data(), encoded.stream_data.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(assembler.next(frame, error));
    EXPECT_EQ(frame.type, http3_frame_type::headers);

    qpack_decoder decoder(0_B, 0);
    qpack_error decode_error = qpack_error::none;
    vector<qpack_field> fields;
    ASSERT_TRUE(decoder.decode_field_section(0, reinterpret_cast<const byte_t*>(frame.payload.data()),
                                             frame.payload.size(), fields, decode_error));
    ASSERT_EQ(fields.size(), 2U);
    EXPECT_EQ(fields[0].name, ":method");
    EXPECT_EQ(fields[0].value, "GET");
    EXPECT_EQ(fields[1].name, "x-test");
    EXPECT_EQ(fields[1].value, "1");
}

TEST(Http3MessageTest, EncodeResponseSkipsSuppliedPseudoFields) {
    http3_message_codec codec;
    const vector<qpack_field> fields = {{":status", "500"}, {"x-ok", "1"}};
    const auto encoded = codec.encode_response(0, 201, fields, "", true);
    http3_stream_assembler assembler;
    assembler.feed(encoded.stream_data.data(), encoded.stream_data.size());
    http3_frame frame;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(assembler.next(frame, error));
    EXPECT_EQ(frame.type, http3_frame_type::headers);

    qpack_decoder decoder(0_B, 0);
    qpack_error decode_error = qpack_error::none;
    vector<qpack_field> decoded;
    ASSERT_TRUE(decoder.decode_field_section(0, reinterpret_cast<const byte_t*>(frame.payload.data()),
                                             frame.payload.size(), decoded, decode_error));
    ASSERT_EQ(decoded.size(), 2U);
    EXPECT_EQ(decoded[0].name, ":status");
    EXPECT_EQ(decoded[0].value, "201");
    EXPECT_EQ(decoded[1].name, "x-ok");
}

TEST(Http3MessageTest, RejectsEmptyFieldNameAndTrimmedFieldValue) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto decode_request = [&](const vector<qpack_field>& fields) {
        const auto section = encoder.encode(fields, 0);
        error = http3_error::no_error;
        return codec.decode_request_head(0, wire_view(section.field_section), head, error);
    };

    EXPECT_FALSE(decode_request({{"", "value"}}));
    EXPECT_EQ(error, http3_error::message_error);
    EXPECT_FALSE(decode_request(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"x-a", " v"}}));
    EXPECT_EQ(error, http3_error::message_error);
    EXPECT_FALSE(decode_request(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"te", "trailers, x"}}));
    EXPECT_EQ(error, http3_error::message_error);
    EXPECT_TRUE(decode_request(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"te", "trailers"}}));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3MessageTest, ValidatesConnectAndNonConnectPseudoComponents) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto expect_request = [&](const vector<qpack_field>& fields) {
        const auto section = encoder.encode(fields, 0);
        error = http3_error::no_error;
        const bool decoded = codec.decode_request_head(0, wire_view(section.field_section), head, error);
        EXPECT_FALSE(decoded);
        EXPECT_EQ(error, http3_error::message_error);
    };

    const auto valid = encoder.encode({{":method", "CONNECT"}, {":authority", "example.com"}}, 0);
    ASSERT_TRUE(codec.decode_request_head(0, wire_view(valid.field_section), head, error));
    EXPECT_EQ(head.method, "CONNECT");
    EXPECT_EQ(head.authority, "example.com");

    expect_request({{":method", "CONNECT"}});
    expect_request({{":method", "CONNECT"}, {":authority", ""}});
    expect_request({{":method", "CONNECT"}, {":authority", "example.com"}, {":scheme", "https"}});
    expect_request({{":method", "CONNECT"}, {":authority", "example.com"}, {":path", "/"}});
    expect_request({{":method", "GET"}, {":authority", ""}, {":scheme", "https"}, {":path", "/"}});
    expect_request({{":method", "GET"}, {":authority", "example.com"}, {":scheme", ""}, {":path", "/"}});
    expect_request({{":method", "GET"}, {":authority", "example.com"}, {":scheme", "https"}, {":path", ""}});
    expect_request({{":method", "GET"}, {":authority", "example.com"}, {":path", "/"}});
    expect_request({{":method", "GET"}, {":authority", "example.com"}, {":scheme", "https"}});
}

TEST(Http3MessageTest, RejectsInvalidResponseStatusDigitsAndMissingStatus) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto expect_response = [&](const vector<qpack_field>& fields) {
        const auto section = encoder.encode(fields, 0);
        error = http3_error::no_error;
        const bool decoded = codec.decode_response_head(0, wire_view(section.field_section), head, error);
        EXPECT_FALSE(decoded);
        EXPECT_EQ(error, http3_error::message_error);
    };

    expect_response({{":status", ":00"}});
    expect_response({{":status", "2a0"}});
    expect_response({});
}

TEST(Http3MessageTest, ValidatesAdditionalTrailerNamesAndValues) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    vector<qpack_field> trailers;
    http3_error error = http3_error::no_error;
    for (const qpack_field& field:
         vector<qpack_field>{{"host", "example.com"}, {"te", "trailers"}, {"X-Test", "1"}, {"x-empty", ""}}) {
        const auto section = encoder.encode({field}, 0);
        error = http3_error::no_error;
        if (field.name == "x-empty") {
            ASSERT_TRUE(codec.decode_trailers(0, wire_view(section.field_section), trailers, error));
            ASSERT_EQ(trailers.size(), 1U);
            EXPECT_EQ(trailers.front().name, "x-empty");
        } else {
            EXPECT_FALSE(codec.decode_trailers(0, wire_view(section.field_section), trailers, error));
            EXPECT_EQ(error, http3_error::message_error);
        }
    }
}

TEST(Http3StreamTest, PendingFrameLengthRejectsTruncatedFrameType) {
    http3_stream_assembler assembler;
    const byte_t partial_type = 0x40;
    assembler.feed(&partial_type, 1);
    EXPECT_FALSE(assembler.pending_frame_length().has_value());
}

TEST(Http3PeerControlTest, RejectsInvalidSettingsAndControlStreamFrames) {
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t control_type = 0;
        ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
        const char payload[] = {0x00, 0x00};
        const auto frame = http3_frame_codec::encode(http3_frame_type::settings, string_view(payload, sizeof(payload)));
        EXPECT_FALSE(peer.feed(3, frame.data(), frame.size(), false, error));
        EXPECT_EQ(error, http3_error::settings_error);
        EXPECT_FALSE(peer.settings_received());
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t control_type = 0;
        ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
        const auto settings = http3_frame_codec::encode_settings({});
        ASSERT_TRUE(peer.feed(3, settings.data(), settings.size(), false, error));
        const auto reserved = http3_frame_codec::encode(static_cast<http3_frame_type>(0x02), string_view());
        EXPECT_FALSE(peer.feed(3, reserved.data(), reserved.size(), false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
}

TEST(Http3PeerControlTest, FinishesEmptyFragmentAndHandlesUnknownStreamTypes) {
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t partial_prefix = 0xC0;
        ASSERT_TRUE(peer.feed(5, &partial_prefix, 1, false, error));
        ASSERT_TRUE(peer.feed(5, nullptr, 0, true, error));
        EXPECT_EQ(error, http3_error::no_error);
        const byte_t control_type = 0;
        ASSERT_TRUE(peer.feed(5, &control_type, 1, false, error));
        const auto settings = http3_frame_codec::encode_settings({});
        ASSERT_TRUE(peer.feed(5, settings.data(), settings.size(), false, error));
        EXPECT_TRUE(peer.settings_received());
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t unknown_type = 0x21;
        ASSERT_TRUE(peer.feed(11, &unknown_type, 1, true, error));
        EXPECT_EQ(error, http3_error::no_error);
    }
}

TEST(Http3PeerControlTest, EncoderStreamRejectsInvalidFirstByteAndContinuation) {
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t encoder_type = 0x02;
        ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
        const byte_t invalid = 0x1F;
        EXPECT_FALSE(peer.feed(3, &invalid, 1, false, error));
        EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
    }
    {
        neforce::http::inner::http3_peer_control peer(false);
        http3_error error = http3_error::no_error;
        const byte_t encoder_type = 0x02;
        ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
        const byte_vector instruction{0x3F, 0x80, 0x00};
        EXPECT_FALSE(peer.feed(3, instruction.data(), instruction.size(), false, error));
        EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
    }
}

TEST(Http3StreamTest, SessionEncodesRequestAndExposesSettings) {
    http3_session session;
    bool called = false;
    session.on_request = [&](const uint64_t stream_id, const http3_request_head& head, const string_view body) {
        called = true;
        EXPECT_EQ(stream_id, 0U);
        EXPECT_EQ(head.path, "/session");
        EXPECT_EQ(body, "payload");
    };
    const auto encoded = session.encode_request(0, make_request("/session"), "payload");
    ASSERT_FALSE(encoded.stream_data.empty());
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, encoded.stream_data.data(), encoded.stream_data.size(), true, false, error));
    EXPECT_TRUE(called);
    EXPECT_EQ(session.settings().qpack_max_table_capacity, 0U);
    EXPECT_EQ(session.settings().qpack_blocked_streams, 0U);
}

TEST(Http3StreamTest, SessionRejectsMalformedRequestAndTrailers) {
    {
        http3_session session;
        qpack_encoder encoder(0_B, 0);
        const auto section = encoder.encode({{":scheme", "https"}}, 0);
        const auto frame = http3_frame_codec::encode(http3_frame_type::headers, wire_view(section.field_section));
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(session.feed_stream(0, frame.data(), frame.size(), false, false, error));
        EXPECT_EQ(error, http3_error::message_error);
        error = http3_error::no_error;
        EXPECT_TRUE(session.feed_stream(0, nullptr, 0, false, false, error));
        EXPECT_TRUE(session.feed_stream(0, nullptr, 0, true, false, error));
    }
    {
        http3_session session;
        http3_message_codec codec;
        const auto request = codec.encode_request(0, make_request("/x"), "", false);
        http3_error error = http3_error::no_error;
        ASSERT_TRUE(
                session.feed_stream(0, request.stream_data.data(), request.stream_data.size(), false, false, error));
        const auto trailers = codec.encoder().encode({{"content-length", "3"}}, 0);
        const auto frame = http3_frame_codec::encode(http3_frame_type::headers, wire_view(trailers.field_section));
        EXPECT_FALSE(session.feed_stream(0, frame.data(), frame.size(), true, false, error));
        EXPECT_EQ(error, http3_error::message_error);
    }
}

TEST(Http3StreamTest, RejectsControlFramesAndReservedFramesOnRequestStreams) {
    const http3_frame_type types[] = {http3_frame_type::settings, http3_frame_type::goaway,
                                      http3_frame_type::max_push_id, http3_frame_type::cancel_push,
                                      http3_frame_type::push_promise};
    for (const http3_frame_type type: types) {
        http3_session session;
        http3_error error = http3_error::no_error;
        const auto frame = http3_frame_codec::encode(type, string_view());
        EXPECT_FALSE(session.feed_stream(0, frame.data(), frame.size(), false, false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        http3_session session;
        http3_error error = http3_error::no_error;
        const byte_vector reserved = {0x02, 0x00};
        EXPECT_FALSE(session.feed_stream(0, reserved.data(), reserved.size(), false, false, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
    {
        http3_session session;
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(session.feed_stream(12, nullptr, 0, true, false, error));
        EXPECT_EQ(error, http3_error::request_incomplete);
    }
}

TEST(Http3StreamTest, RejectsDataFrameLargerThanRequestBodyBudget) {
    http3_session session;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/large"}, {":authority", "example.com"}}, 0);
    const auto headers = http3_frame_codec::encode(http3_frame_type::headers, wire_view(section.field_section));
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, headers.data(), headers.size(), false, false, error));
    const string body(10 * 1024 * 1024 + 1, 'x');
    const auto data = http3_frame_codec::encode_data(string_view(body.data(), body.size()));
    EXPECT_FALSE(session.feed_stream(0, data.data(), data.size(), false, false, error));
    EXPECT_EQ(error, http3_error::excessive_load);
}

TEST(Http3FrameTest, AllReservedFrameTypesAreRejected) {
    for (const uint64_t type: {0x02ULL, 0x06ULL, 0x08ULL, 0x09ULL}) {
        byte_vector encoded;
        quic_varint_encode(encoded, type);
        quic_varint_encode(encoded, 0);
        byte_reader cursor(encoded.data(), encoded.size());
        http3_frame frame;
        http3_error error = http3_error::no_error;
        EXPECT_FALSE(http3_frame_codec::decode(cursor, frame, error));
        EXPECT_EQ(error, http3_error::frame_unexpected);
    }
}

TEST(Http3MessageTest, RejectsAllForbiddenConnectionHeadersAndDelValue) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    const auto decode = [&](const qpack_field& field) {
        vector<qpack_field> fields{
                {":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, field};
        const auto section = encoder.encode(fields, 0);
        error = http3_error::no_error;
        return codec.decode_request_head(0, wire_view(section.field_section), head, error);
    };

    for (const char* name: {"connection", "keep-alive", "proxy-connection", "transfer-encoding", "upgrade"}) {
        qpack_field field;
        field.name = name;
        field.value = "x";
        EXPECT_FALSE(decode(field));
        EXPECT_EQ(error, http3_error::message_error);
    }
    qpack_field del;
    del.name = "x-del";
    del.value.push_back(static_cast<char>(0x7f));
    EXPECT_FALSE(decode(del));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3MessageTest, RejectsSingleUppercaseAFieldName) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"A", "1"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(codec.decode_request_head(0, wire_view(section.field_section), head, error));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3PeerControlTest, RepeatedGoawayIdentifierIsAccepted) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const auto settings = http3_frame_codec::encode_settings({});
    ASSERT_TRUE(peer.feed(3, settings.data(), settings.size(), false, error));
    const auto goaway = http3_frame_codec::encode_goaway(4);
    ASSERT_TRUE(peer.feed(3, goaway.data(), goaway.size(), false, error));
    ASSERT_TRUE(peer.feed(3, goaway.data(), goaway.size(), false, error));
    ASSERT_TRUE(peer.goaway_id().has_value());
    EXPECT_EQ(*peer.goaway_id(), 4u);
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3MessageTest, RejectsSingleUppercaseZFieldName) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"Z", "1"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    EXPECT_FALSE(codec.decode_request_head(0, wire_view(section.field_section), head, error));
    EXPECT_EQ(error, http3_error::message_error);
}

TEST(Http3MessageTest, AcceptsContentLengthMaxValue) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({{":status", "200"}, {"content-length", "18446744073709551615"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(codec.decode_response_head(0, wire_view(section.field_section), head, error));
    ASSERT_TRUE(head.content_length.has_value());
    EXPECT_EQ(*head.content_length, 18446744073709551615ULL);
}

TEST(Http3MessageTest, AcceptsBoundaryResponseStatusDigits) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    for (const char* status: {"299", "599"}) {
        const auto section = encoder.encode({{":status", status}}, 0);
        error = http3_error::no_error;
        ASSERT_TRUE(codec.decode_response_head(0, wire_view(section.field_section), head, error)) << status;
    }
    EXPECT_EQ(head.status, 599U);
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3PeerControlTest, CancelPushAtMaxPushIdIsAccepted) {
    neforce::http::inner::http3_peer_control peer(true);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const auto settings = http3_frame_codec::encode_settings({});
    ASSERT_TRUE(peer.feed(3, settings.data(), settings.size(), false, error));
    const auto max_push_id = http3_frame_codec::encode_max_push_id(5);
    ASSERT_TRUE(peer.feed(3, max_push_id.data(), max_push_id.size(), false, error));
    byte_vector payload;
    quic_varint_encode(payload, 5);
    const auto cancel = http3_frame_codec::encode(
            http3_frame_type::cancel_push, string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));
    ASSERT_TRUE(peer.feed(3, cancel.data(), cancel.size(), false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3PeerControlTest, EncoderStreamAcceptsExactlyMaximumPendingBytes) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t encoder_type = 0x02;
    ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
    const byte_vector zero_capacities(16, 0x20);
    ASSERT_TRUE(peer.feed(3, zero_capacities.data(), zero_capacities.size(), false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3StreamTest, RequestWireAndPendingBudgetsAcceptExactLimits) {
    constexpr size_t max_request_wire = 10 * 1024 * 1024 + 3 * 64 * 1024;
    constexpr size_t max_pending = 16 * 1024 * 1024;
    constexpr size_t fill_size = max_pending - max_request_wire;
    byte_vector fill(fill_size, 0x00);
    fill[1] = 0xBF;
    fill[2] = 0xFF;
    fill[3] = 0xFF;
    fill[4] = 0xFF;
    http3_session session;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, fill.data(), fill.size(), false, false, error));
    EXPECT_EQ(error, http3_error::no_error);

    byte_vector at_limit(max_request_wire, 0x00);
    at_limit[1] = 0xBF;
    at_limit[2] = 0xFF;
    at_limit[3] = 0xFF;
    at_limit[4] = 0xFF;
    ASSERT_TRUE(session.feed_stream(4, at_limit.data(), at_limit.size(), false, false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3StreamTest, AcceptsHeadersFrameAtFieldSectionLimit) {
    qpack_encoder encoder(0_B, 0);
    encoder.set_huffman_enabled(false);
    const string padding(65518, 'a');
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/"}, {":authority", "a"}, {"x-pad", padding}}, 0);
    ASSERT_EQ(section.field_section.size(), 64U * 1024U);
    const auto frame = http3_frame_codec::encode(http3_frame_type::headers, wire_view(section.field_section));
    http3_session session;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, frame.data(), frame.size(), false, false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3StreamTest, AcceptsDataFrameAtRequestBodyLimit) {
    http3_session session;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode(
            {{":method", "GET"}, {":scheme", "https"}, {":path", "/budget"}, {":authority", "example.com"}}, 0);
    const auto headers = http3_frame_codec::encode(http3_frame_type::headers, wire_view(section.field_section));
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(session.feed_stream(0, headers.data(), headers.size(), false, false, error));
    const string body(10 * 1024 * 1024, 'x');
    const auto data = http3_frame_codec::encode_data(string_view(body.data(), body.size()));
    ASSERT_TRUE(session.feed_stream(0, data.data(), data.size(), false, false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3MessageTest, AcceptsResponseStatusLowerBoundary) {
    http3_message_codec codec;
    qpack_encoder encoder(0_B, 0);
    const auto section = encoder.encode({{":status", "100"}}, 0);
    http3_request_head head;
    http3_error error = http3_error::no_error;
    ASSERT_TRUE(codec.decode_response_head(0, wire_view(section.field_section), head, error));
    EXPECT_EQ(head.status, 100U);
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3PeerControlTest, RepeatedMaxPushIdIsAccepted) {
    neforce::http::inner::http3_peer_control peer(true);
    http3_error error = http3_error::no_error;
    const byte_t control_type = 0;
    ASSERT_TRUE(peer.feed(3, &control_type, 1, false, error));
    const auto settings = http3_frame_codec::encode_settings({});
    ASSERT_TRUE(peer.feed(3, settings.data(), settings.size(), false, error));
    const auto max_push_id = http3_frame_codec::encode_max_push_id(5);
    ASSERT_TRUE(peer.feed(3, max_push_id.data(), max_push_id.size(), false, error));
    ASSERT_TRUE(peer.feed(3, max_push_id.data(), max_push_id.size(), false, error));
    EXPECT_EQ(error, http3_error::no_error);
}

TEST(Http3PeerControlTest, EncoderStreamBuffersIncompleteInstruction) {
    neforce::http::inner::http3_peer_control peer(false);
    http3_error error = http3_error::no_error;
    const byte_t encoder_type = 0x02;
    ASSERT_TRUE(peer.feed(3, &encoder_type, 1, false, error));
    const byte_vector zero_capacities(16, 0x20);
    ASSERT_TRUE(peer.feed(3, zero_capacities.data(), zero_capacities.size(), false, error));
    EXPECT_EQ(error, http3_error::no_error);
    const byte_t incomplete = 0x3F;
    ASSERT_TRUE(peer.feed(3, &incomplete, 1, false, error));
    EXPECT_EQ(error, http3_error::no_error);
    const byte_t continuation = 0x00;
    EXPECT_FALSE(peer.feed(3, &continuation, 1, false, error));
    EXPECT_EQ(error, http3_error::qpack_encoder_stream_error);
}
