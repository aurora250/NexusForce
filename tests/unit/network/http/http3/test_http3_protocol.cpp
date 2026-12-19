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
