#include <gtest/gtest.h>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>

using namespace neforce;
using namespace neforce::http;

namespace {

    struct decoded_frame {
        http2_frame_type type{};
        http2_flag flags{0};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    uint32_t read_be32(const byte_vector& data, size_t offset) {
        return (static_cast<uint32_t>(data[offset]) << 24) | (static_cast<uint32_t>(data[offset + 1]) << 16) |
               (static_cast<uint32_t>(data[offset + 2]) << 8) | static_cast<uint32_t>(data[offset + 3]);
    }

    byte_vector to_bytes(string_view view) {
        byte_vector result;
        result.reserve(view.size());
        for (const char c: view) {
            result.push_back(static_cast<byte_t>(c));
        }
        return result;
    }

    byte_vector concat(const byte_vector& lhs, const byte_vector& rhs) {
        byte_vector result = lhs;
        result.insert(result.end(), rhs.begin(), rhs.end());
        return result;
    }

    vector<decoded_frame> split_frames(const byte_vector& bytes) {
        vector<decoded_frame> frames;
        size_t offset = 0;
        while (offset + 9 <= bytes.size()) {
            const uint32_t length = (static_cast<uint32_t>(bytes[offset]) << 16) |
                                    (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
                                    static_cast<uint32_t>(bytes[offset + 2]);
            if (offset + 9 + length > bytes.size()) {
                break;
            }
            decoded_frame frame;
            frame.type = static_cast<http2_frame_type>(bytes[offset + 3]);
            frame.flags = static_cast<http2_flag>(bytes[offset + 4]);
            frame.stream_id = (static_cast<uint32_t>(bytes[offset + 5] & 0x7F) << 24) |
                              (static_cast<uint32_t>(bytes[offset + 6]) << 16) |
                              (static_cast<uint32_t>(bytes[offset + 7]) << 8) |
                              static_cast<uint32_t>(bytes[offset + 8]);
            frame.payload.assign(bytes.begin() + static_cast<ptrdiff_t>(offset + 9),
                                 bytes.begin() + static_cast<ptrdiff_t>(offset + 9 + length));
            frames.push_back(move(frame));
            offset += 9 + length;
        }
        return frames;
    }

    byte_vector raw_frame_header(uint32_t length, http2_frame_type type, http2_flag flags, uint32_t stream_id) {
        byte_vector bytes(9);
        bytes[0] = static_cast<byte_t>((length >> 16) & 0xFF);
        bytes[1] = static_cast<byte_t>((length >> 8) & 0xFF);
        bytes[2] = static_cast<byte_t>(length & 0xFF);
        bytes[3] = static_cast<byte_t>(type);
        bytes[4] = static_cast<byte_t>(flags);
        bytes[5] = static_cast<byte_t>((stream_id >> 24) & 0x7F);
        bytes[6] = static_cast<byte_t>((stream_id >> 16) & 0xFF);
        bytes[7] = static_cast<byte_t>((stream_id >> 8) & 0xFF);
        bytes[8] = static_cast<byte_t>(stream_id & 0xFF);
        return bytes;
    }

    vector<http2_settings_entry> parse_settings(const byte_vector& payload) {
        vector<http2_settings_entry> entries;
        for (size_t offset = 0; offset + 6 <= payload.size(); offset += 6) {
            const uint16_t id = static_cast<uint16_t>((static_cast<uint16_t>(payload[offset]) << 8) |
                                                      static_cast<uint16_t>(payload[offset + 1]));
            const uint32_t value = read_be32(payload, offset + 2);
            entries.push_back({static_cast<http2_settings_id>(id), value});
        }
        return entries;
    }

    byte_vector handshake() {
        byte_vector bytes = to_bytes(http2_client_preface);
        http2_settings_frame settings;
        return concat(bytes, http2_framer::encode_settings_frame(settings));
    }

    byte_vector encode_headers_block(const vector<hpack_header_field>& headers) {
        hpack_encoder encoder(http2_default_header_table_size);
        return encoder.encode(headers);
    }

    byte_vector make_headers_frame(uint32_t stream_id, const vector<hpack_header_field>& headers, bool end_stream,
                                   bool end_headers = true) {
        http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = encode_headers_block(headers);
        frame.end_stream = end_stream;
        frame.end_headers = end_headers;
        return http2_framer::encode_headers_frame(frame);
    }

    byte_vector make_data_frame(uint32_t stream_id, string_view data, bool end_stream) {
        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = to_bytes(data);
        frame.end_stream = end_stream;
        return http2_framer::encode_data_frame(frame);
    }

    byte_vector make_settings(const vector<http2_settings_entry>& entries) {
        http2_settings_frame frame;
        frame.entries = entries;
        return http2_framer::encode_settings_frame(frame);
    }

    byte_vector make_window_update(uint32_t stream_id, byte_size increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http2_framer::encode_window_update_frame(frame);
    }

    vector<hpack_header_field> request_headers(string_view method = "GET", string_view path = "/") {
        vector<hpack_header_field> headers;
        headers.push_back({":method", string(method)});
        headers.push_back({":scheme", "https"});
        headers.push_back({":path", string(path)});
        headers.push_back({":authority", "example.com"});
        return headers;
    }

    struct connection_harness {
        reactor ctx;
        byte_vector output;
        shared_ptr<http2_connection> conn;

        connection_harness() {
            conn = make_shared<http2_connection>(ctx);
            conn->set_output_sink([this](const byte_t* data, size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() { conn->start(); }

        void feed(const byte_vector& bytes) { conn->process_input(bytes.data(), bytes.size()); }

        void feed_handshake() { feed(handshake()); }

        vector<decoded_frame> take_frames() {
            auto frames = split_frames(output);
            output.clear();
            return frames;
        }
    };

    bool find_goaway(const vector<decoded_frame>& frames, http2_error& code, uint32_t& last_stream_id) {
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::goaway) {
                if (frame.payload.size() >= 8) {
                    last_stream_id = read_be32(frame.payload, 0) & 0x7FFFFFFF;
                    code = static_cast<http2_error>(read_be32(frame.payload, 4));
                }
                return true;
            }
        }
        return false;
    }
} // namespace


TEST(Http2ConnectionStandards, PrefaceMustBeFollowedBySettings) {
    connection_harness harness;
    harness.start();
    harness.output.clear();

    byte_vector bytes = to_bytes(http2_client_preface);
    auto ping = raw_frame_header(8, http2_frame_type::ping, http2_flag::none, 0);
    ping.resize(17, 0);
    bytes.insert(bytes.end(), ping.begin(), ping.end());
    harness.feed(bytes);

    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, PrefaceFollowedBySettingsIsAccepted) {
    connection_harness harness;
    harness.start();
    harness.output.clear();
    harness.feed_handshake();

    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_FALSE(find_goaway(harness.take_frames(), code, last_stream_id));
}

TEST(Http2ConnectionStandards, SplitResponseHeadersKeepEndStreamOnHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers("GET", "/"), true));
    harness.take_frames();

    vector<hpack_header_field> response{{":status", "200"}, {"x-big", string(100000, 'b')}};
    harness.conn->send_response(1, response, {}, true);
    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 2u);
    EXPECT_EQ(frames.front().type, http2_frame_type::headers);
    EXPECT_NE(frames.front().flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_EQ(frames.back().type, http2_frame_type::continuation);
    EXPECT_NE(frames.back().flags & http2_flag::end_headers, http2_flag::none);
}

TEST(Http2ConnectionStandards, HeaderBlockLimitRejectsRequest) {
    connection_harness harness;
    harness.conn->set_max_header_block_size(64_B);
    harness.start();
    harness.feed_handshake();
    auto headers = request_headers("GET", "/");
    headers.push_back({"x-padding", string(512, 'p')});
    harness.feed(make_headers_frame(1, headers, true));
    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, RequestBodyLimitRejectsOversizedData) {
    connection_harness harness;
    harness.conn->set_max_request_body_size(4_B);
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers("POST", "/"), false));
    harness.take_frames();
    harness.feed(make_data_frame(1, "0123456789", true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.payload.size() >= 4) {
            const auto reset_code = static_cast<http2_error>(read_be32(frame.payload, 0));
            if (reset_code == http2_error::enhance_your_calm) {
                reset = true;
            }
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2FrameStandards, OversizedFrameRejected) {
    http2_framer framer;
    size_t callbacks = 0;
    const auto header = raw_frame_header(http2_max_frame_size.bytes() + 1, http2_frame_type::data, http2_flag::none, 1);
    framer.decode_frames(header.data(), header.size(),
                         [&](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) { ++callbacks; });
    EXPECT_TRUE(framer.has_error());
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
    EXPECT_EQ(callbacks, 0u);
}

TEST(Http2FrameStandards, MaxFrameSizeIsConfigurable) {
    http2_framer framer;
    framer.set_max_frame_size(32_KB);
    EXPECT_EQ(framer.max_frame_size(), 32_KB);

    http2_data_frame frame;
    frame.stream_id = 1;
    frame.data.assign(20000, 0x41);
    const auto encoded = http2_framer::encode_data_frame(frame);

    size_t received = 0;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t, const byte_t*, size_t len) {
                             if (type == http2_frame_type::data) {
                                 received = len;
                             }
                         });
    EXPECT_FALSE(framer.has_error());
    EXPECT_EQ(received, 20000u);
}

TEST(Http2FrameStandards, PingLengthMustBeEight) {
    http2_framer framer;
    auto bytes = raw_frame_header(6, http2_frame_type::ping, http2_flag::none, 0);
    bytes.resize(9 + 6, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
}

TEST(Http2FrameStandards, WindowUpdateLengthMustBeFour) {
    http2_framer framer;
    auto bytes = raw_frame_header(3, http2_frame_type::window_update, http2_flag::none, 1);
    bytes.resize(9 + 3, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
}

TEST(Http2FrameStandards, RstStreamLengthMustBeFour) {
    http2_framer framer;
    auto bytes = raw_frame_header(3, http2_frame_type::rst_stream, http2_flag::none, 1);
    bytes.resize(9 + 3, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
}

TEST(Http2FrameStandards, SettingsLengthMustBeMultipleOfSix) {
    http2_framer framer;
    auto bytes = raw_frame_header(5, http2_frame_type::settings, http2_flag::none, 0);
    bytes.resize(9 + 5, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
}

TEST(Http2FrameStandards, SettingsAckMustNotCarryPayload) {
    http2_framer framer;
    auto bytes = raw_frame_header(6, http2_frame_type::settings, http2_flag::ack, 0);
    bytes.resize(9 + 6, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::frame_size_error);
}

TEST(Http2FrameStandards, DataOnStreamZeroRejected) {
    http2_framer framer;
    auto bytes = raw_frame_header(0, http2_frame_type::data, http2_flag::none, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::protocol_error);
}

TEST(Http2FrameStandards, HeadersOnStreamZeroRejected) {
    http2_framer framer;
    auto bytes = raw_frame_header(0, http2_frame_type::headers, http2_flag::end_headers, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::protocol_error);
}

TEST(Http2FrameStandards, SettingsOnNonZeroStreamRejected) {
    http2_framer framer;
    auto bytes = raw_frame_header(0, http2_frame_type::settings, http2_flag::none, 1);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::protocol_error);
}

TEST(Http2FrameStandards, PingOnNonZeroStreamRejected) {
    http2_framer framer;
    auto bytes = raw_frame_header(8, http2_frame_type::ping, http2_flag::none, 1);
    bytes.resize(9 + 8, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::protocol_error);
}

TEST(Http2FrameStandards, GoawayOnNonZeroStreamRejected) {
    http2_framer framer;
    auto bytes = raw_frame_header(8, http2_frame_type::goaway, http2_flag::none, 1);
    bytes.resize(9 + 8, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_EQ(framer.error(), http2_error::protocol_error);
}

TEST(Http2FrameStandards, PartialFramesAreBuffered) {
    http2_framer framer;
    const auto encoded = make_data_frame(1, "payload", true);

    size_t callbacks = 0;
    const auto callback = [&](http2_frame_type type, http2_flag, uint32_t, const byte_t* payload, size_t len) {
        if (type == http2_frame_type::data) {
            ++callbacks;
            EXPECT_EQ(string(reinterpret_cast<const char*>(payload), len), "payload");
        }
    };

    framer.decode_frames(encoded.data(), 5, callback);
    EXPECT_EQ(callbacks, 0u);
    framer.decode_frames(encoded.data() + 5, encoded.size() - 5, callback);
    EXPECT_EQ(callbacks, 1u);
    EXPECT_FALSE(framer.has_error());
}

TEST(Http2FrameStandards, UnknownFrameTypeIsIgnored) {
    http2_framer framer;
    auto bytes = raw_frame_header(0, static_cast<http2_frame_type>(0xA), http2_flag::none, 0);
    framer.decode_frames(bytes.data(), bytes.size(),
                         [](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) {});
    EXPECT_FALSE(framer.has_error());
}

TEST(Http2PayloadStandards, PaddedHeadersAreStripped) {
    byte_vector payload;
    payload.push_back(3);
    for (const char c: string("abc")) {
        payload.push_back(static_cast<byte_t>(c));
    }
    payload.resize(payload.size() + 3, 0);

    http2_headers_payload parsed;
    http2_error error = http2_error::no_error;
    ASSERT_TRUE(http2_framer::parse_headers_payload(http2_flag::padded, payload.data(), payload.size(), parsed, error));
    EXPECT_EQ(parsed.pad_length, 3u);
    EXPECT_EQ(string(parsed.header_block.begin(), parsed.header_block.end()), "abc");
}

TEST(Http2PayloadStandards, PaddedHeadersPaddingTooLargeRejected) {
    byte_vector payload;
    payload.push_back(10);
    payload.push_back(0x82);

    http2_headers_payload parsed;
    http2_error error = http2_error::no_error;
    EXPECT_FALSE(
            http2_framer::parse_headers_payload(http2_flag::padded, payload.data(), payload.size(), parsed, error));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2PayloadStandards, PriorityFieldsAreParsed) {
    byte_vector payload;
    payload.push_back(2);
    payload.push_back(0x80);
    payload.push_back(0x00);
    payload.push_back(0x00);
    payload.push_back(5);
    payload.push_back(10);
    payload.push_back('x');
    payload.push_back('y');
    payload.resize(payload.size() + 2, 0);

    http2_headers_payload parsed;
    http2_error error = http2_error::no_error;
    ASSERT_TRUE(http2_framer::parse_headers_payload(http2_flag::padded | http2_flag::priority, payload.data(),
                                                    payload.size(), parsed, error));
    EXPECT_TRUE(parsed.has_priority);
    EXPECT_TRUE(parsed.priority.exclusive);
    EXPECT_EQ(parsed.priority.stream_dependency, 5u);
    EXPECT_EQ(parsed.priority.weight, 10u);
    EXPECT_EQ(parsed.pad_length, 2u);
    EXPECT_EQ(string(parsed.header_block.begin(), parsed.header_block.end()), "xy");
}

TEST(Http2PayloadStandards, PriorityFieldsMustBeFiveOctets) {
    byte_vector payload{'a', 'b', 'c'};
    http2_headers_payload parsed;
    http2_error error = http2_error::no_error;
    EXPECT_FALSE(
            http2_framer::parse_headers_payload(http2_flag::priority, payload.data(), payload.size(), parsed, error));
    EXPECT_EQ(error, http2_error::frame_size_error);
}

TEST(Http2PayloadStandards, PaddedDataIsStripped) {
    byte_vector payload;
    payload.push_back(2);
    for (const char c: string("body!")) {
        payload.push_back(static_cast<byte_t>(c));
    }
    payload.resize(payload.size() + 2, 0);

    byte_vector data;
    uint8_t pad_length = 0;
    http2_error error = http2_error::no_error;
    ASSERT_TRUE(http2_framer::parse_data_payload(http2_flag::padded, payload.data(), payload.size(), data, pad_length,
                                                 error));
    EXPECT_EQ(pad_length, 2u);
    EXPECT_EQ(string(data.begin(), data.end()), "body!");
}

TEST(HpackStandards, EncoderEmitsTableSizeUpdateFirst) {
    hpack_encoder encoder;
    encoder.set_max_table_size(byte_size{});
    const auto block = encoder.encode({{"x-test", "1"}});
    ASSERT_FALSE(block.empty());
    EXPECT_EQ(block[0], 0x20);
    EXPECT_EQ(encoder.max_table_size(), byte_size{});

    hpack_decoder decoder;
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    ASSERT_TRUE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::none);
    EXPECT_EQ(decoder.table_size(), 0u);
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].name, "x-test");
    EXPECT_EQ(fields[0].value, "1");
}

TEST(HpackStandards, TableSizeUpdateAboveSettingsRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0x3F, 0xE1, 0x3F};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::table_size_exceeded);
    EXPECT_TRUE(decoder.has_error());
}

TEST(HpackStandards, TableSizeUpdateAfterFieldRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0x82, 0x20};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::invalid_table_size_update);
}

TEST(HpackStandards, StaticIndexZeroRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0x80};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::invalid_index);
}

TEST(HpackStandards, DynamicIndexOutOfRangeRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0xBE};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::invalid_index);
}

TEST(HpackStandards, IntegerOverflowRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0xFF, 0x80, 0x80, 0x80, 0x80, 0x80};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::integer_overflow);
}

TEST(HpackStandards, HuffmanEosRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0x00, 0x84, 0xFF, 0xFF, 0xFF, 0xFF};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::huffman_eos);
}

TEST(HpackStandards, HuffmanInvalidPaddingRejected) {
    hpack_decoder decoder(4_KB);
    const byte_vector block{0x00, 0x81, 0x18};
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    EXPECT_FALSE(decoder.decode(block.data(), block.size(), fields, error));
    EXPECT_EQ(error, hpack_error::huffman_padding);
}

TEST(HpackStandards, ErrorStateCanBeReset) {
    hpack_decoder decoder(4_KB);
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    const byte_vector invalid{0x80};
    EXPECT_FALSE(decoder.decode(invalid.data(), invalid.size(), fields, error));
    EXPECT_TRUE(decoder.has_error());
    decoder.reset_error();
    EXPECT_FALSE(decoder.has_error());
}

TEST(HpackStandards, DynamicTableRoundTrip) {
    hpack_encoder encoder(4_KB);
    hpack_decoder decoder(4_KB);

    const vector<hpack_header_field> headers{{"x-custom", "value"}};
    const auto first = encoder.encode(headers);
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> fields;
    ASSERT_TRUE(decoder.decode(first.data(), first.size(), fields, error));
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].value, "value");

    const auto second = encoder.encode(headers);
    fields.clear();
    ASSERT_TRUE(decoder.decode(second.data(), second.size(), fields, error));
    ASSERT_EQ(fields.size(), 1u);
    EXPECT_EQ(fields[0].value, "value");
    EXPECT_EQ(decoder.table_size(), 1u);
}

TEST(Http2SettingsStandards, DefaultsAreValid) {
    http2_settings settings;
    const vector<http2_settings_entry> entries{
            {http2_settings_id::header_table_size, settings.header_table_size().bytes32()},
            {http2_settings_id::max_concurrent_streams, settings.max_concurrent_streams()},
            {http2_settings_id::initial_window_size, settings.initial_window_size().bytes32()},
            {http2_settings_id::max_frame_size, settings.max_frame_size().bytes32()}};
    EXPECT_EQ(http2_validate_settings(entries), http2_error::no_error);
}

TEST(Http2SettingsStandards, EnablePushAboveOneRejected) {
    EXPECT_EQ(http2_validate_settings({{http2_settings_id::enable_push, 2}}), http2_error::protocol_error);
}

TEST(Http2SettingsStandards, InitialWindowAboveMaxRejected) {
    EXPECT_EQ(http2_validate_settings({{http2_settings_id::initial_window_size, 0x80000000U}}),
              http2_error::flow_control_error);
}

TEST(Http2SettingsStandards, MaxFrameSizeOutOfRangeRejected) {
    EXPECT_EQ(http2_validate_settings({{http2_settings_id::max_frame_size, http2_min_max_frame_size.bytes() - 1}}),
              http2_error::protocol_error);
    EXPECT_EQ(http2_validate_settings({{http2_settings_id::max_frame_size, http2_max_max_frame_size.bytes() + 1}}),
              http2_error::protocol_error);
}

TEST(Http2SettingsStandards, UnknownSettingIsIgnored) {
    const vector<http2_settings_entry> entries{{static_cast<http2_settings_id>(0x99), 0xFFFFFFFFU}};
    EXPECT_EQ(http2_validate_settings(entries), http2_error::no_error);
}

TEST(Http2FlowControlStandards, ConsumeBeyondWindowRejected) {
    http2_flow_control control(100_B);
    EXPECT_FALSE(control.consume(1, 200_B));
    EXPECT_EQ(control.window(1), 100_B);
    EXPECT_EQ(control.connection_window(), 100_B);
}

TEST(Http2FlowControlStandards, ConsumeDoesNotWrap) {
    http2_flow_control control(100_B);
    EXPECT_TRUE(control.consume(1, 60_B));
    EXPECT_FALSE(control.consume(1, 41_B));
    EXPECT_EQ(control.window(1), 40_B);
    EXPECT_EQ(control.connection_window(), 40_B);
}

TEST(Http2FlowControlStandards, ZeroWindowUpdateRejected) {
    http2_flow_control control;
    EXPECT_FALSE(control.add_window(0, 0_B));
    EXPECT_FALSE(control.add_window(1, 0_B));
    EXPECT_EQ(control.connection_window(), http2_default_initial_window_size);
}

TEST(Http2FlowControlStandards, WindowUpdateOverflowRejected) {
    http2_flow_control control(100_B);
    EXPECT_TRUE(control.add_window(0, http2_max_window_size - 100));
    EXPECT_EQ(control.connection_window(), http2_max_window_size);
    EXPECT_FALSE(control.add_window(0, 1_B));
    EXPECT_EQ(control.connection_window(), http2_max_window_size);
}

TEST(Http2FlowControlStandards, ConnectionAndStreamWindowsAreIndependent) {
    http2_flow_control control(1000_B);
    EXPECT_TRUE(control.consume(1, 800_B));
    EXPECT_EQ(control.connection_window(), 200_B);
    EXPECT_EQ(control.window(1), 200_B);

    EXPECT_TRUE(control.consume(2, 200_B));
    EXPECT_EQ(control.connection_window(), 0_B);
    EXPECT_EQ(control.window(2), 800_B);
    EXPECT_FALSE(control.can_send(2, 1_B));

    EXPECT_TRUE(control.add_window(0, 100_B));
    EXPECT_TRUE(control.can_send(2, 100_B));
}

TEST(Http2FlowControlStandards, InitialWindowChangeAdjustsExistingStreams) {
    http2_flow_control control(65535_B);
    EXPECT_TRUE(control.consume(1, 1000_B));
    EXPECT_TRUE(control.set_initial_window(32_KB));
    EXPECT_EQ(control.window(1), 31768_B);
    EXPECT_EQ(control.window(3), 32_KB);
    EXPECT_EQ(control.connection_window(), 64535_B);
}

TEST(Http2FlowControlStandards, InitialWindowMayBecomeNegative) {
    http2_flow_control control(65535_B);
    EXPECT_TRUE(control.consume(1, 1000_B));
    EXPECT_TRUE(control.set_initial_window(500_B));
    EXPECT_EQ(control.window(1), 0_B);
    EXPECT_FALSE(control.can_send(1, 1_B));

    EXPECT_TRUE(control.add_window(1, 600_B));
    EXPECT_EQ(control.window(1), 100_B);
    EXPECT_TRUE(control.can_send(1, 100_B));
}

TEST(Http2FlowControlStandards, InitialWindowChangeOverflowRejected) {
    http2_flow_control control(1_B);
    EXPECT_TRUE(control.add_window(1, http2_max_window_size - 1));
    EXPECT_FALSE(control.set_initial_window(http2_max_window_size));
    EXPECT_EQ(control.window(1), http2_max_window_size);
}

TEST(Http2HeaderStandards, ValidRequestAccepted) {
    vector<hpack_header_field> headers = request_headers();
    headers.push_back({"content-length", "5"});

    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::ok);
    EXPECT_TRUE(info.has_content_length);
    EXPECT_EQ(info.content_length, 5u);
}

TEST(Http2HeaderStandards, MissingMethodRejected) {
    vector<hpack_header_field> headers{{":scheme", "https"}, {":path", "/"}};
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::missing_method);
}

TEST(Http2HeaderStandards, MissingSchemeRejected) {
    vector<hpack_header_field> headers{{":method", "GET"}, {":path", "/"}};
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::missing_scheme);
}

TEST(Http2HeaderStandards, MissingPathRejected) {
    vector<hpack_header_field> headers{{":method", "GET"}, {":scheme", "https"}};
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::missing_path);

    headers.push_back({":path", ""});
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::missing_path);
}

TEST(Http2HeaderStandards, ConnectRequiresAuthority) {
    vector<hpack_header_field> headers{{":method", "CONNECT"}};
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::missing_authority);

    headers.push_back({":authority", "example.com:443"});
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::ok);
}

TEST(Http2HeaderStandards, PseudoHeaderAfterRegularRejected) {
    vector<hpack_header_field> headers = request_headers();
    headers.push_back({"accept", "*/*"});
    headers.push_back({":authority", "example.com"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::pseudo_header_after_regular);
}

TEST(Http2HeaderStandards, DuplicatePseudoHeaderRejected) {
    vector<hpack_header_field> headers = request_headers();
    headers.insert(headers.begin(), {":method", "GET"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::duplicate_pseudo_header);
}

TEST(Http2HeaderStandards, UppercaseHeaderNameRejected) {
    vector<hpack_header_field> headers = request_headers();
    headers.push_back({"Accept", "*/*"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::uppercase_header_name);
}

TEST(Http2HeaderStandards, ConnectionSpecificHeadersRejected) {
    for (const string& name: {string("connection"), string("keep-alive"), string("proxy-connection"),
                              string("transfer-encoding"), string("upgrade")}) {
        vector<hpack_header_field> headers = request_headers();
        headers.push_back({name, "close"});
        http2_request_head_info info;
        EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::forbidden_connection_header);
    }
}

TEST(Http2HeaderStandards, InvalidContentLengthRejected) {
    for (const string& value: {string("abc"), string("-1"), string(""), string("1 2")}) {
        vector<hpack_header_field> headers = request_headers();
        headers.push_back({"content-length", value});
        http2_request_head_info info;
        EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::invalid_content_length);
    }
}

TEST(Http2StreamStandards, TrailersTransitionToHalfClosedRemote) {
    http2_stream stream(1);
    stream.on_receive_headers(false);
    EXPECT_EQ(stream.state(), http2_stream_state::open);
    stream.on_receive_headers(true);
    EXPECT_EQ(stream.state(), http2_stream_state::half_closed_remote);
}

TEST(Http2ConnectionStandards, ServerPrefaceIsSingleSettingsFrame) {
    connection_harness harness;
    harness.conn->local_settings().set(http2_settings_id::max_concurrent_streams, 42);
    harness.start();

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::settings);
    EXPECT_EQ(frames[0].stream_id, 0u);
    EXPECT_EQ(frames[0].payload.size() % 6, 0u);

    const auto entries = parse_settings(frames[0].payload);
    bool found = false;
    for (const auto& entry: entries) {
        if (entry.id == http2_settings_id::max_concurrent_streams) {
            found = true;
            EXPECT_EQ(entry.value, 42u);
        }
    }
    EXPECT_TRUE(found);

    harness.feed_handshake();
    const auto after_handshake = harness.take_frames();
    ASSERT_EQ(after_handshake.size(), 1u);
    EXPECT_EQ(after_handshake[0].type, http2_frame_type::settings);
    EXPECT_NE(after_handshake[0].flags & http2_flag::ack, http2_flag::none);
    EXPECT_TRUE(after_handshake[0].payload.empty());
}

TEST(Http2ConnectionStandards, FirstFrameMustBeSettings) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(to_bytes(http2_client_preface));

    http2_ping_frame ping;
    ping.opaque_data = 0x0102030405060708ULL;
    harness.feed(http2_framer::encode_ping_frame(ping));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ReceiveWindowViolationSendsGoaway) {
    connection_harness harness;
    harness.conn->local_settings().set(http2_settings_id::initial_window_size, 100);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const string oversized(200, 'x');
    harness.feed(make_headers_frame(1, request_headers("POST", "/upload"), false));
    harness.feed(make_data_frame(1, oversized.view(), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
    EXPECT_EQ(last_stream_id, 1u);
}

TEST(Http2ConnectionStandards, InterleavedContinuationRejected) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers());
    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block.assign(block.begin(), block.begin() + 3);
    headers.end_headers = false;
    harness.feed(http2_framer::encode_headers_frame(headers));

    http2_ping_frame ping;
    harness.feed(http2_framer::encode_ping_frame(ping));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, ContinuationCompletesHeaderBlock) {
    connection_harness harness;
    vector<hpack_header_field> received;
    harness.conn->set_stream_handler([&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t,
                                         bool) { received = headers; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers("GET", "/split"));
    const size_t split = block.size() / 2;

    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block.assign(block.begin(), block.begin() + static_cast<ptrdiff_t>(split));
    headers.end_headers = false;
    headers.end_stream = true;
    harness.feed(http2_framer::encode_headers_frame(headers));

    http2_continuation_frame continuation;
    continuation.stream_id = 1;
    continuation.header_block.assign(block.begin() + static_cast<ptrdiff_t>(split), block.end());
    continuation.end_headers = true;
    harness.feed(http2_framer::encode_continuation_frame(continuation));

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received.front().name, ":method");
    EXPECT_EQ(received.front().value, "GET");
}

TEST(Http2ConnectionStandards, PaddedHeadersAreAccepted) {
    connection_harness harness;
    vector<hpack_header_field> received;
    harness.conn->set_stream_handler([&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t,
                                         bool) { received = headers; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block = encode_headers_block(request_headers());
    headers.end_headers = true;
    headers.end_stream = true;
    headers.pad_length = 4;
    harness.feed(http2_framer::encode_headers_frame(headers));

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received.front().value, "GET");
}

TEST(Http2ConnectionStandards, TrailersAreDispatchedOnce) {
    connection_harness harness;
    size_t request_count = 0;
    size_t trailer_count = 0;
    string body;
    vector<hpack_header_field> trailers;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t* data, size_t len, bool) {
                ++request_count;
                if (data != nullptr && len > 0) {
                    body.assign(reinterpret_cast<const char*>(data), len);
                }
            });
    harness.conn->set_trailer_handler([&](uint32_t, const vector<hpack_header_field>& fields) {
        ++trailer_count;
        trailers = fields;
    });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("POST", "/trailers"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_headers_frame(1, {{"x-checksum", "1234"}}, true));

    EXPECT_EQ(request_count, 1u);
    EXPECT_EQ(trailer_count, 1u);
    EXPECT_EQ(body, "abc");
    ASSERT_EQ(trailers.size(), 1u);
    EXPECT_EQ(trailers[0].name, "x-checksum");
    EXPECT_EQ(trailers[0].value, "1234");
}

TEST(Http2ConnectionStandards, ContentLengthMismatchResetsStream) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers("POST", "/mismatch");
    headers.push_back({"content-length", "5"});
    harness.feed(make_headers_frame(1, headers, false));
    harness.feed(make_data_frame(1, "abc", true));

    const auto frames = harness.take_frames();
    bool found_rst = false;
    for (const auto& frame: frames) {
        EXPECT_NE(frame.type, http2_frame_type::goaway);
        if (frame.type == http2_frame_type::rst_stream) {
            found_rst = true;
            EXPECT_EQ(frame.stream_id, 1u);
            ASSERT_GE(frame.payload.size(), 4u);
            EXPECT_EQ(read_be32(frame.payload, 0), static_cast<uint32_t>(http2_error::protocol_error));
        }
    }
    EXPECT_TRUE(found_rst);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MissingPseudoHeaderResetsStream) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, {{":method", "GET"}, {":scheme", "https"}}, true));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(read_be32(frames[0].payload, 0), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UppercaseHeaderNameSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers();
    headers.push_back({"Accept", "*/*"});
    harness.feed(make_headers_frame(1, headers, true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, GoawayKeepsLowerStreamsAlive) {
    connection_harness harness;
    size_t request_count = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++request_count; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("POST", "/keep"), false));
    ASSERT_FALSE(harness.conn->is_closed());

    http2_goaway_frame goaway;
    goaway.last_stream_id = 1;
    goaway.error_code = http2_error::no_error;
    harness.feed(http2_framer::encode_goaway_frame(goaway));
    EXPECT_FALSE(harness.conn->is_closed());

    harness.feed(make_data_frame(1, "data", true));
    EXPECT_EQ(request_count, 1u);
}

TEST(Http2ConnectionStandards, RstStreamOnlyAffectsTargetStream) {
    connection_harness harness;
    size_t request_count = 0;
    uint32_t last_stream_seen = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t stream_id, const vector<hpack_header_field>&, const byte_t*, size_t, bool) {
                ++request_count;
                last_stream_seen = stream_id;
            });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("POST", "/one"), false));
    harness.feed(make_headers_frame(3, request_headers("POST", "/two"), false));

    http2_rst_stream_frame reset;
    reset.stream_id = 1;
    reset.error_code = http2_error::cancel;
    harness.feed(http2_framer::encode_rst_stream_frame(reset));

    harness.feed(make_data_frame(3, "ok", true));
    EXPECT_EQ(request_count, 1u);
    EXPECT_EQ(last_stream_seen, 3u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, OddStreamIdsAreRequired) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(2, request_headers(), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, StreamIdsMustIncrease) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(5, request_headers("POST", "/five"), false));
    harness.feed(make_headers_frame(3, request_headers("POST", "/three"), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, WindowUpdateResumesQueuedData) {
    connection_harness harness;
    string response_body(300, 'z');
    harness.conn->set_stream_handler(
            [&](uint32_t stream_id, const vector<hpack_header_field>&, const byte_t*, size_t, bool) {
                vector<hpack_header_field> headers{{":status", "200"}};
                harness.conn->send_response(stream_id, headers, response_body.view(), true);
            });
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(handshake());
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings({{http2_settings_id::initial_window_size, 100}}));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers(), true));

    auto frames = harness.take_frames();
    size_t data_bytes = 0;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::data) {
            data_bytes += frame.payload.size();
        }
    }
    EXPECT_EQ(data_bytes, 100u);

    harness.feed(make_window_update(1, 200_B));
    frames = harness.take_frames();
    data_bytes = 0;
    bool saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::data) {
            data_bytes += frame.payload.size();
            saw_end_stream = saw_end_stream || (frame.flags & http2_flag::end_stream) != http2_flag::none;
        }
    }
    EXPECT_EQ(data_bytes, 200u);
    EXPECT_TRUE(saw_end_stream);
}

TEST(Http2ConnectionStandards, InvalidEnablePushSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(to_bytes(http2_client_preface));
    harness.feed(make_settings({{http2_settings_id::enable_push, 2}}));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, InvalidInitialWindowSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(to_bytes(http2_client_preface));
    harness.feed(make_settings({{http2_settings_id::initial_window_size, 0x80000000U}}));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
}

TEST(Http2ConnectionStandards, CompressionErrorSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers(), false));
    byte_vector invalid_block =
            raw_frame_header(1, http2_frame_type::headers, http2_flag::end_headers | http2_flag::end_stream, 3);
    invalid_block.push_back(0x80);
    harness.feed(invalid_block);

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::compression_error);
}

TEST(Http2ConnectionStandards, WindowUpdateOverflowResetsStream) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers("POST", "/flow"), false));
    harness.feed(make_window_update(1, http2_max_window_size));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(read_be32(frames[0].payload, 0), static_cast<uint32_t>(http2_error::flow_control_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, OversizedHeaderListRespondsWith431) {
    connection_harness harness;
    harness.conn->local_settings().set(http2_settings_id::max_header_list_size, 100);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers();
    headers.push_back({"x-padding", string(256, 'p')});
    harness.feed(make_headers_frame(1, headers, true));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    ASSERT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);

    hpack_decoder decoder;
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> response_headers;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), response_headers, error));
    ASSERT_FALSE(response_headers.empty());
    EXPECT_EQ(response_headers[0].name, ":status");
    EXPECT_EQ(response_headers[0].value, "431");
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PingIsAcknowledged) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_ping_frame ping;
    ping.opaque_data = 0x0102030405060708ULL;
    harness.feed(http2_framer::encode_ping_frame(ping));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::ping);
    EXPECT_NE(frames[0].flags & http2_flag::ack, http2_flag::none);
    ASSERT_EQ(frames[0].payload.size(), 8u);
    EXPECT_EQ(frames[0].payload[0], 0x01);
    EXPECT_EQ(frames[0].payload[7], 0x08);
}

TEST(Http2ConnectionStandards, WindowUpdateZeroOnConnectionSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(0, 0_B));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, H2cUpgradeResponseRegistersStream) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    const string body = "upgraded";
    harness.conn->send_response(1, {{":status", "200"}, {"content-type", "text/plain"}}, body.view(), true);

    EXPECT_EQ(harness.conn->last_stream_id(), 1u);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 2u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_NE(frames[1].flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), body);
}

TEST(Http2ConnectionStandards, ResponseTrailersAreWritten) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    vector<hpack_header_field> headers{{":status", "200"}, {"content-type", "application/grpc"}};
    harness.conn->send_headers(1, headers, false);
    harness.conn->send_data(1, "payload", false);
    harness.conn->send_trailers(1, {{"grpc-status", "0"}, {"grpc-message", ""}});

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), "payload");
    EXPECT_EQ(frames[2].type, http2_frame_type::headers);
    EXPECT_NE(frames[2].flags & http2_flag::end_stream, http2_flag::none);

    hpack_decoder decoder;
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> response_headers;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), response_headers, error));
    vector<hpack_header_field> response_trailers;
    ASSERT_TRUE(decoder.decode(frames[2].payload.data(), frames[2].payload.size(), response_trailers, error));
    bool found = false;
    for (const auto& field: response_trailers) {
        if (field.name == "grpc-status") {
            found = true;
            EXPECT_EQ(field.value, "0");
        }
    }
    EXPECT_TRUE(found);
}

TEST(Http2ConnectionStandards, GrpcStreamWriterEmitsTrailers) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    grpc_stream_writer writer(*harness.conn, 1);
    writer.start();
    grpc_message message;
    message.payload = byte_vector{'o', 'k'};
    EXPECT_TRUE(writer.write(message));
    writer.finish(grpc_status::ok);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(frames[2].type, http2_frame_type::headers);
    EXPECT_NE(frames[2].flags & http2_flag::end_stream, http2_flag::none);

    hpack_decoder decoder;
    hpack_error error = hpack_error::none;
    vector<hpack_header_field> response_headers;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), response_headers, error));
    bool has_content_type = false;
    for (const auto& field: response_headers) {
        if (field.name == "content-type") {
            has_content_type = true;
            EXPECT_TRUE(field.value.starts_with("application/grpc"));
        }
    }
    EXPECT_TRUE(has_content_type);

    vector<hpack_header_field> response_trailers;
    ASSERT_TRUE(decoder.decode(frames[2].payload.data(), frames[2].payload.size(), response_trailers, error));
    bool has_status = false;
    for (const auto& field: response_trailers) {
        if (field.name == "grpc-status") {
            has_status = true;
            EXPECT_EQ(field.value, "0");
        }
    }
    EXPECT_TRUE(has_status);
}

TEST(GrpcStandards, DecodeRejectsTruncatedFrame) {
    grpc_framer framer;
    byte_vector bytes{0x00, 0x00, 0x00, 0x00, 0x0A, 'a', 'b', 'c'};
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(bytes.data(), bytes.size(), messages), -1);
}

TEST(GrpcStandards, DecodeRejectsInvalidCompressedFlag) {
    grpc_framer framer;
    byte_vector bytes{0x02, 0x00, 0x00, 0x00, 0x01, 'a'};
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(bytes.data(), bytes.size(), messages), -1);
}

TEST(GrpcStandards, DecodeRejectsTrailingPartialPrefix) {
    grpc_framer framer;
    grpc_message message;
    message.payload = byte_vector{'a'};
    auto frame = grpc_framer::encode(message);
    frame.push_back(0x00);
    frame.push_back(0x00);
    vector<grpc_message> messages;
    EXPECT_EQ(framer.decode(frame.data(), frame.size(), messages), -1);
}

TEST(GrpcStandards, PercentEncodingRoundTrip) {
    const string message = "bad\nmessage 100% \x01";
    const string encoded = grpc_handler::encode_message(message);
    EXPECT_EQ(encoded, "bad%0Amessage 100%25 %01");
    EXPECT_EQ(grpc_handler::decode_message(encoded.view()), message);
}

TEST(GrpcStandards, PercentDecodingKeepsInvalidEscapes) { EXPECT_EQ(grpc_handler::decode_message("abc%zz"), "abc%zz"); }

TEST(GrpcStandards, TimeoutParsing) {
    uint64_t milliseconds = 0;
    ASSERT_TRUE(grpc_handler::parse_timeout("100m", milliseconds));
    EXPECT_EQ(milliseconds, 100u);
    ASSERT_TRUE(grpc_handler::parse_timeout("2S", milliseconds));
    EXPECT_EQ(milliseconds, 2000u);
    ASSERT_TRUE(grpc_handler::parse_timeout("1H", milliseconds));
    EXPECT_EQ(milliseconds, 3600000u);
    ASSERT_TRUE(grpc_handler::parse_timeout("1000000n", milliseconds));
    EXPECT_EQ(milliseconds, 1u);

    EXPECT_FALSE(grpc_handler::parse_timeout("", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("12", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("123456789m", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("1.5S", milliseconds));
    EXPECT_FALSE(grpc_handler::parse_timeout("1X", milliseconds));
}

TEST(GrpcStandards, RequestValidationChecksContentTypeAndTe) {
    http_request request;
    request.set_header("content-type", "application/grpc+proto");
    request.set_header("te", "trailers, deflate");

    bool te_warning = true;
    EXPECT_EQ(grpc_handler::validate_request(request, true, te_warning), grpc_status::ok);
    EXPECT_FALSE(te_warning);

    http_request missing_te;
    missing_te.set_header("content-type", "application/grpc");
    EXPECT_EQ(grpc_handler::validate_request(missing_te, false, te_warning), grpc_status::ok);
    EXPECT_TRUE(te_warning);
    EXPECT_EQ(grpc_handler::validate_request(missing_te, true, te_warning), grpc_status::invalid_argument);

    http_request wrong_type;
    wrong_type.set_header("content-type", "text/plain");
    EXPECT_EQ(grpc_handler::validate_request(wrong_type, false, te_warning), grpc_status::invalid_argument);
}

TEST(GrpcStandards, CompressedFlagWithoutEncodingRejected) {
    http_request request;
    grpc_message message;
    message.compressed = true;

    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "identity");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::internal);

    request.set_header("grpc-encoding", "gzip");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
    request.set_header("grpc-encoding", "br");
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::unimplemented);

    message.compressed = false;
    EXPECT_EQ(grpc_handler::validate_message_encoding(request, message), grpc_status::ok);
}

TEST(GrpcStandards, UnaryRequiresExactlyOneMessage) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");

    grpc_message first;
    first.payload = byte_vector{'a'};
    grpc_message second;
    second.payload = byte_vector{'b'};
    const auto encoded = grpc_framer::encode_messages({first, second});
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}

TEST(GrpcStandards, UnaryRejectsInvalidContentType) {
    http_request request;
    request.set_header("content-type", "text/plain");
    request.set_header("te", "trailers");
    grpc_message message;
    message.payload = byte_vector{'a'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}

TEST(GrpcStandards, UnaryRejectsCompressedWithoutEncoding) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");
    grpc_message message;
    message.compressed = true;
    message.payload = byte_vector{'a'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message(); });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "13");
}

TEST(GrpcStandards, SendErrorUsesHttpOkAndEncodesMessage) {
    http_response response;
    grpc_handler::send_error(response, grpc_status::internal, "bad\nmessage%");
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "13");
    EXPECT_EQ(response.trailers["grpc-message"], "bad%0Amessage%25");
}

TEST(GrpcStandards, UnarySuccessEmitsTrailers) {
    http_request request;
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");
    grpc_message message;
    message.payload = byte_vector{'i', 'n'};
    const auto encoded = grpc_framer::encode(message);
    request.body.assign(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    grpc_handler handler;
    http_response response;
    handler.process_unary(request, response, [](const grpc_message& request_message) {
        grpc_message reply;
        reply.payload = request_message.payload;
        return reply;
    });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "0");
    vector<grpc_message> out;
    grpc_framer framer;
    ASSERT_EQ(framer.decode(reinterpret_cast<const byte_t*>(response.body.data()), response.body.size(), out), 1);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].payload, message.payload);
}

TEST(Http2ConnectionStandards, DispatchesEmptyPostOnHeadersEndStream) {
    connection_harness harness;
    bool dispatched = false;
    string received_path;
    size_t received_size = 1;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t len, bool end_stream) {
                for (const auto& header: headers) {
                    if (header.name == ":path") {
                        received_path = header.value;
                    }
                }
                received_size = len;
                dispatched = end_stream;
            });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers("POST", "/empty"), true));
    EXPECT_TRUE(dispatched);
    EXPECT_EQ(received_path, "/empty");
    EXPECT_EQ(received_size, 0u);
}

TEST(Http2ConnectionStandards, DataBeforeHeadersResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_data_frame(1, "orphan", true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = read_be32(frame.payload, 0) == static_cast<uint32_t>(http2_error::protocol_error);
        }
        if (frame.type == http2_frame_type::goaway && frame.payload.size() >= 8) {
            reset = read_be32(frame.payload, 4) == static_cast<uint32_t>(http2_error::protocol_error);
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2ConnectionStandards, MaxConcurrentStreamsRejectsExcessStream) {
    connection_harness harness;
    harness.conn->set_max_concurrent_streams(1);
    harness.conn->set_stream_handler([](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) {});
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers("GET", "/one"), true));
    harness.feed(make_headers_frame(3, request_headers("GET", "/two"), true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 3) {
            reset = true;
        }
    }
    EXPECT_TRUE(reset);
}

TEST(GrpcStandards, ParseTimeoutRejectsMalformedValues) {
    uint64_t timeout = 0;
    EXPECT_FALSE(grpc_handler::parse_timeout("", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("1X", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("abc", timeout));
    EXPECT_FALSE(grpc_handler::parse_timeout("99999999999999999999H", timeout));
    EXPECT_TRUE(grpc_handler::parse_timeout("1500m", timeout));
    EXPECT_EQ(timeout, 1500u);
    EXPECT_TRUE(grpc_handler::parse_timeout("2S", timeout));
    EXPECT_EQ(timeout, 2000u);
}

TEST(GrpcStandards, UnaryHandlerReceivesMessageAndEmitsTrailers) {
    http_request request;
    request.method = http_method::POST();
    request.path = "/helloworld.Greeter/SayHello";
    request.set_header("content-type", "application/grpc");
    request.set_header("te", "trailers");

    grpc_message message;
    const string name = "Nexus";
    message.payload.assign(name.begin(), name.end());
    const auto encoded = grpc_framer::encode(message);
    request.body = string(reinterpret_cast<const char*>(encoded.data()), encoded.size());

    http_response response;
    grpc_handler handler;
    handler.process_unary(request, response, [](const grpc_message& incoming) {
        grpc_message reply;
        const string text(reinterpret_cast<const char*>(incoming.payload.data()), incoming.payload.size());
        const string greeting = "Hello, " + text + "!";
        reply.payload.assign(greeting.begin(), greeting.end());
        return reply;
    });

    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.header("Content-Type"), "application/grpc");
    EXPECT_EQ(response.trailers["grpc-status"], "0");
    grpc_framer framer;
    vector<grpc_message> replies;
    ASSERT_GT(framer.decode(reinterpret_cast<const byte_t*>(response.body.data()), response.body.size(), replies), 0);
    ASSERT_EQ(replies.size(), 1u);
    EXPECT_EQ(string(reinterpret_cast<const char*>(replies[0].payload.data()), replies[0].payload.size()),
              "Hello, Nexus!");
}

TEST(GrpcStandards, ProcessUnaryRejectsMissingContentType) {
    http_request request;
    request.method = http_method::POST();
    request.set_header("te", "trailers");
    request.body = "frame";

    http_response response;
    grpc_handler handler;
    handler.process_unary(request, response, [](const grpc_message&) { return grpc_message{}; });
    EXPECT_EQ(response.status, http_status::ok);
    EXPECT_EQ(response.trailers["grpc-status"], "3");
}
