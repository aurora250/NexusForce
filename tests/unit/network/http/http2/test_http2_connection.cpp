#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    struct decoded_frame {
        http2_frame_type type{};
        http2_flag flags{};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    uint32_t read_be32(const byte_vector& data, const size_t offset) {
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

    byte_vector make_settings(const vector<http2_settings_entry>& entries) {
        http2_settings_frame frame;
        frame.entries = entries;
        return http2_framer::encode_settings_frame(frame);
    }

    byte_vector handshake(const vector<http2_settings_entry>& entries = {}) {
        return concat(to_bytes(http2_client_preface), make_settings(entries));
    }

    byte_vector make_headers_frame(const uint32_t stream_id, const vector<hpack_header_field>& headers,
                                   const bool end_stream, const bool has_priority = false,
                                   const http2_priority& priority = {}) {
        hpack_encoder encoder;
        http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = encoder.encode(headers);
        frame.end_stream = end_stream;
        frame.end_headers = true;
        frame.has_priority = has_priority;
        frame.priority = priority;
        return http2_framer::encode_headers_frame(frame);
    }

    byte_vector make_rst_stream(const uint32_t stream_id, const http2_error error) {
        http2_rst_stream_frame frame;
        frame.stream_id = stream_id;
        frame.error_code = error;
        return http2_framer::encode_rst_stream_frame(frame);
    }

    byte_vector make_goaway(const uint32_t last_stream_id) {
        http2_goaway_frame frame;
        frame.last_stream_id = last_stream_id;
        frame.error_code = http2_error::no_error;
        return http2_framer::encode_goaway_frame(frame);
    }

    vector<hpack_header_field> request_headers(string_view path = "/") {
        return {{":method", "GET"}, {":scheme", "https"}, {":path", string(path)}, {":authority", "example.com"}};
    }

    vector<hpack_header_field> push_request_headers(string_view path) {
        return {{":method", "GET"}, {":scheme", "https"}, {":path", string(path)}, {":authority", "example.com"}};
    }

    size_t data_bytes(const vector<decoded_frame>& frames, const uint32_t stream_id) {
        size_t total = 0;
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data && frame.stream_id == stream_id) {
                total += frame.payload.size();
            }
        }
        return total;
    }

    struct connection_harness {
        reactor ctx;
        byte_vector output;
        shared_ptr<http2_connection> conn;

        connection_harness() {
            conn = make_shared<http2_connection>(ctx);
            conn->set_output_sink([this](const byte_t* data, const size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() { conn->start(); }

        void feed(const byte_vector& bytes) { conn->process_input(bytes.data(), bytes.size()); }

        vector<decoded_frame> take_frames() {
            auto frames = split_frames(output);
            output.clear();
            return frames;
        }
    };

    struct decoded_frame_2 {
        http2_frame_type type{};
        http2_flag flags{0};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    uint32_t read_be32_2(const byte_vector& data, size_t offset) {
        return (static_cast<uint32_t>(data[offset]) << 24) | (static_cast<uint32_t>(data[offset + 1]) << 16) |
               (static_cast<uint32_t>(data[offset + 2]) << 8) | static_cast<uint32_t>(data[offset + 3]);
    }

    byte_vector to_bytes_2(string_view view) {
        byte_vector result;
        result.reserve(view.size());
        for (const char c: view) {
            result.push_back(static_cast<byte_t>(c));
        }
        return result;
    }

    byte_vector concat_2(const byte_vector& lhs, const byte_vector& rhs) {
        byte_vector result = lhs;
        result.insert(result.end(), rhs.begin(), rhs.end());
        return result;
    }

    vector<decoded_frame_2> split_frames_2(const byte_vector& bytes) {
        vector<decoded_frame_2> frames;
        size_t offset = 0;
        while (offset + 9 <= bytes.size()) {
            const uint32_t length = (static_cast<uint32_t>(bytes[offset]) << 16) |
                                    (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
                                    static_cast<uint32_t>(bytes[offset + 2]);
            if (offset + 9 + length > bytes.size()) {
                break;
            }
            decoded_frame_2 frame;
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
            const uint32_t value = read_be32_2(payload, offset + 2);
            entries.push_back({static_cast<http2_settings_id>(id), value});
        }
        return entries;
    }

    byte_vector handshake_2() {
        byte_vector bytes = to_bytes_2(http2_client_preface);
        http2_settings_frame settings;
        return concat_2(bytes, http2_framer::encode_settings_frame(settings));
    }

    byte_vector encode_headers_block(const vector<hpack_header_field>& headers) {
        hpack_encoder encoder(http2_default_header_table_size);
        return encoder.encode(headers);
    }

    byte_vector make_headers_frame_2(uint32_t stream_id, const vector<hpack_header_field>& headers, bool end_stream,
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
        frame.data = to_bytes_2(data);
        frame.end_stream = end_stream;
        return http2_framer::encode_data_frame(frame);
    }

    byte_vector make_settings_2(const vector<http2_settings_entry>& entries) {
        http2_settings_frame frame;
        frame.entries = entries;
        return http2_framer::encode_settings_frame(frame);
    }

    byte_vector make_window_update_2(uint32_t stream_id, byte_size increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http2_framer::encode_window_update_frame(frame);
    }

    vector<hpack_header_field> request_headers_2(string_view method = "GET", string_view path = "/") {
        vector<hpack_header_field> headers;
        headers.push_back({":method", string(method)});
        headers.push_back({":scheme", "https"});
        headers.push_back({":path", string(path)});
        headers.push_back({":authority", "example.com"});
        return headers;
    }

    struct connection_harness_2 {
        reactor ctx;
        byte_vector output;
        shared_ptr<http2_connection> conn;

        connection_harness_2() {
            conn = make_shared<http2_connection>(ctx);
            conn->set_output_sink([this](const byte_t* data, size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() { conn->start(); }

        void feed(const byte_vector& bytes) { conn->process_input(bytes.data(), bytes.size()); }

        void feed_handshake() { feed(handshake_2()); }

        vector<decoded_frame_2> take_frames() {
            auto frames = split_frames_2(output);
            output.clear();
            return frames;
        }
    };

    bool find_goaway(const vector<decoded_frame_2>& frames, http2_error& code, uint32_t& last_stream_id) {
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::goaway) {
                if (frame.payload.size() >= 8) {
                    last_stream_id = read_be32_2(frame.payload, 0) & 0x7FFFFFFF;
                    code = static_cast<http2_error>(read_be32_2(frame.payload, 4));
                }
                return true;
            }
        }
        return false;
    }
} // namespace


TEST(Http2Push, PushResourceSendsPromiseAndResponse) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers("/index.html"), true));
    harness.take_frames();

    ASSERT_TRUE(harness.conn->push_resource(1, "/style.css"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 2u);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 2u);
    EXPECT_EQ(frames[0].type, http2_frame_type::push_promise);
    EXPECT_EQ(frames[0].stream_id, 1u);
    EXPECT_EQ((static_cast<uint8_t>(frames[0].flags) & static_cast<uint8_t>(http2_flag::end_headers)) != 0, true);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(read_be32(frames[0].payload, 0), 2u);
    EXPECT_EQ(read_be32(frames[0].payload, 0) & 1u, 0u);

    hpack_decoder decoder;
    const auto promised_headers = decoder.decode(frames[0].payload.data() + 4, frames[0].payload.size() - 4);
    bool saw_path = false;
    bool saw_method = false;
    for (const auto& field: promised_headers) {
        if (field.name == ":path") {
            saw_path = field.value == "/style.css";
        } else if (field.name == ":method") {
            saw_method = field.value == "GET";
        }
    }
    EXPECT_TRUE(saw_path);
    EXPECT_TRUE(saw_method);

    bool saw_response_headers = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::headers && frame.stream_id == 2) {
            saw_response_headers = true;
            EXPECT_TRUE((static_cast<uint8_t>(frame.flags) & static_cast<uint8_t>(http2_flag::end_stream)) != 0);
        }
    }
    EXPECT_TRUE(saw_response_headers);

    ASSERT_TRUE(harness.conn->push_promise(1, "/app.js"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);
}

TEST(Http2Push, PushDisabledBySettings) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 0}}));
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();

    EXPECT_FALSE(harness.conn->push_resource(1, "/style.css"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 0u);
    EXPECT_TRUE(harness.take_frames().empty());

    harness.conn->send_push_promise(1, 2, push_request_headers("/style.css"));
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2Push, PushEnabledByDefaultWhenSettingAbsent) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();

    EXPECT_TRUE(harness.conn->push_resource(1, "/style.css"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 2u);
}

TEST(Http2Push, PushAfterDisableIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();

    ASSERT_TRUE(harness.conn->push_resource(1, "/style.css"));
    harness.take_frames();
    harness.feed(make_settings({{http2_settings_id::enable_push, 0}}));
    harness.take_frames();

    EXPECT_FALSE(harness.conn->push_resource(1, "/app.js"));
}

TEST(Http2Push, RstStreamDropsPromisedStream) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();

    harness.conn->send_push_promise(1, 2, push_request_headers("/style.css"));
    ASSERT_TRUE(harness.conn->priority_tree().contains(2));
    harness.take_frames();

    harness.feed(make_rst_stream(2, http2_error::cancel));

    EXPECT_FALSE(harness.conn->priority_tree().contains(2));
    ASSERT_TRUE(harness.conn->push_resource(1, "/app.js"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);
}

TEST(Http2Push, GoawayStopsFurtherPush) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();

    harness.conn->send_push_promise(1, 2, push_request_headers("/style.css"));
    ASSERT_TRUE(harness.conn->priority_tree().contains(2));
    harness.take_frames();

    harness.feed(make_goaway(1));

    EXPECT_FALSE(harness.conn->priority_tree().contains(2));
    EXPECT_FALSE(harness.conn->push_resource(1, "/app.js"));
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2Push, H2cUpgradeStreamSupportsPush) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.take_frames();

    harness.conn->handle_upgrade_request(1, request_headers("/index.html"), nullptr, 0, true);
    ASSERT_TRUE(harness.conn->push_resource(1, "/style.css"));

    const auto frames = harness.take_frames();
    bool saw_push_promise = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::push_promise) {
            saw_push_promise = true;
            EXPECT_EQ(frame.stream_id, 1u);
            ASSERT_GE(frame.payload.size(), 4u);
            EXPECT_EQ(read_be32(frame.payload, 0), 2u);
        }
    }
    EXPECT_TRUE(saw_push_promise);
}

TEST(Http2Push, RouterExposesRequestAndResponsePush) {
    http_router router;
    bool request_push_ok = false;
    bool response_push_ok = false;
    router.get("/index.html", [&](http_request& request, http_response& response) {
        request_push_ok = request.push("/style.css");
        response_push_ok = response.push("/app.js");
        response.status = http_status::ok;
        response.body = "<html></html>";
    });
    router.get("/style.css", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "body{color:red}";
    });
    router.get("/app.js", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "console.log('push')";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers("/index.html"), true));

    EXPECT_TRUE(request_push_ok);
    EXPECT_TRUE(response_push_ok);

    const auto frames = harness.take_frames();
    vector<uint32_t> promised_streams;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::push_promise) {
            ASSERT_GE(frame.payload.size(), 4u);
            promised_streams.push_back(read_be32(frame.payload, 0));
        }
    }
    ASSERT_EQ(promised_streams.size(), 2u);
    EXPECT_EQ(promised_streams[0], 2u);
    EXPECT_EQ(promised_streams[1], 4u);
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);
    EXPECT_GT(data_bytes(frames, 2), 0u);
    EXPECT_GT(data_bytes(frames, 4), 0u);
    EXPECT_GT(data_bytes(frames, 1), 0u);
}

TEST(Http2ConnectionStandards, PrefaceMustBeFollowedBySettings) {
    connection_harness_2 harness;
    harness.start();
    harness.output.clear();

    byte_vector bytes = to_bytes_2(http2_client_preface);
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
    connection_harness_2 harness;
    harness.start();
    harness.output.clear();
    harness.feed_handshake();

    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_FALSE(find_goaway(harness.take_frames(), code, last_stream_id));
}

TEST(Http2ConnectionStandards, SplitResponseHeadersKeepEndStreamOnHeaders) {
    connection_harness_2 harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame_2(1, request_headers_2("GET", "/"), true));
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
    connection_harness_2 harness;
    harness.conn->set_max_header_block_size(64_B);
    harness.start();
    harness.feed_handshake();
    auto headers = request_headers_2("GET", "/");
    headers.push_back({"x-padding", string(512, 'p')});
    harness.feed(make_headers_frame_2(1, headers, true));
    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, RequestBodyLimitRejectsOversizedData) {
    connection_harness_2 harness;
    harness.conn->set_max_request_body_size(4_B);
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/"), false));
    harness.take_frames();
    harness.feed(make_data_frame(1, "0123456789", true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.payload.size() >= 4) {
            const auto reset_code = static_cast<http2_error>(read_be32_2(frame.payload, 0));
            if (reset_code == http2_error::enhance_your_calm) {
                reset = true;
            }
        }
    }
    EXPECT_TRUE(reset);
}


TEST(Http2ConnectionStandards, ServerPrefaceIsSingleSettingsFrame) {
    connection_harness_2 harness;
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
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(to_bytes_2(http2_client_preface));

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
    connection_harness_2 harness;
    harness.conn->local_settings().set(http2_settings_id::initial_window_size, 100);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const string oversized(200, 'x');
    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/upload"), false));
    harness.feed(make_data_frame(1, oversized.view(), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
    EXPECT_EQ(last_stream_id, 1u);
}

TEST(Http2ConnectionStandards, InterleavedContinuationRejected) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers_2());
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
    connection_harness_2 harness;
    vector<hpack_header_field> received;
    harness.conn->set_stream_handler([&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t,
                                         bool) { received = headers; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers_2("GET", "/split"));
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
    connection_harness_2 harness;
    vector<hpack_header_field> received;
    harness.conn->set_stream_handler([&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t,
                                         bool) { received = headers; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block = encode_headers_block(request_headers_2());
    headers.end_headers = true;
    headers.end_stream = true;
    headers.pad_length = 4;
    harness.feed(http2_framer::encode_headers_frame(headers));

    ASSERT_FALSE(received.empty());
    EXPECT_EQ(received.front().value, "GET");
}

TEST(Http2ConnectionStandards, TrailersAreDispatchedOnce) {
    connection_harness_2 harness;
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

    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_headers_frame_2(1, {{"x-checksum", "1234"}}, true));

    EXPECT_EQ(request_count, 1u);
    EXPECT_EQ(trailer_count, 1u);
    EXPECT_EQ(body, "abc");
    ASSERT_EQ(trailers.size(), 1u);
    EXPECT_EQ(trailers[0].name, "x-checksum");
    EXPECT_EQ(trailers[0].value, "1234");
}

TEST(Http2ConnectionStandards, ContentLengthMismatchResetsStream) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2("POST", "/mismatch");
    headers.push_back({"content-length", "5"});
    harness.feed(make_headers_frame_2(1, headers, false));
    harness.feed(make_data_frame(1, "abc", true));

    const auto frames = harness.take_frames();
    bool found_rst = false;
    for (const auto& frame: frames) {
        EXPECT_NE(frame.type, http2_frame_type::goaway);
        if (frame.type == http2_frame_type::rst_stream) {
            found_rst = true;
            EXPECT_EQ(frame.stream_id, 1u);
            ASSERT_GE(frame.payload.size(), 4u);
            EXPECT_EQ(read_be32_2(frame.payload, 0), static_cast<uint32_t>(http2_error::protocol_error));
        }
    }
    EXPECT_TRUE(found_rst);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MissingPseudoHeaderResetsStream) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(1, {{":method", "GET"}, {":scheme", "https"}}, true));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(read_be32_2(frames[0].payload, 0), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UppercaseHeaderNameSendsGoaway) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2();
    headers.push_back({"Accept", "*/*"});
    harness.feed(make_headers_frame_2(1, headers, true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, GoawayKeepsLowerStreamsAlive) {
    connection_harness_2 harness;
    size_t request_count = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++request_count; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/keep"), false));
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
    connection_harness_2 harness;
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

    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/one"), false));
    harness.feed(make_headers_frame_2(3, request_headers_2("POST", "/two"), false));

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
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(2, request_headers_2(), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, StreamIdsMustIncrease) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(5, request_headers_2("POST", "/five"), false));
    harness.feed(make_headers_frame_2(3, request_headers_2("POST", "/three"), true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, WindowUpdateResumesQueuedData) {
    connection_harness_2 harness;
    string response_body(300, 'z');
    harness.conn->set_stream_handler(
            [&](uint32_t stream_id, const vector<hpack_header_field>&, const byte_t*, size_t, bool) {
                vector<hpack_header_field> headers{{":status", "200"}};
                harness.conn->send_response(stream_id, headers, response_body.view(), true);
            });
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(handshake_2());
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings_2({{http2_settings_id::initial_window_size, 100}}));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(1, request_headers_2(), true));

    auto frames = harness.take_frames();
    size_t data_bytes = 0;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::data) {
            data_bytes += frame.payload.size();
        }
    }
    EXPECT_EQ(data_bytes, 100u);

    harness.feed(make_window_update_2(1, 200_B));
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
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(to_bytes_2(http2_client_preface));
    harness.feed(make_settings_2({{http2_settings_id::enable_push, 2}}));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, InvalidInitialWindowSendsGoaway) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(to_bytes_2(http2_client_preface));
    harness.feed(make_settings_2({{http2_settings_id::initial_window_size, 0x80000000U}}));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
}

TEST(Http2ConnectionStandards, CompressionErrorSendsGoaway) {
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(1, request_headers_2(), false));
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
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/flow"), false));
    harness.feed(make_window_update_2(1, http2_max_window_size));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(read_be32_2(frames[0].payload, 0), static_cast<uint32_t>(http2_error::flow_control_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, OversizedHeaderListRespondsWith431) {
    connection_harness_2 harness;
    harness.conn->local_settings().set(http2_settings_id::max_header_list_size, 100);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2();
    headers.push_back({"x-padding", string(256, 'p')});
    harness.feed(make_headers_frame_2(1, headers, true));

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
    connection_harness_2 harness;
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
    connection_harness_2 harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update_2(0, 0_B));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, H2cUpgradeResponseRegistersStream) {
    connection_harness_2 harness;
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
    connection_harness_2 harness;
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
    connection_harness_2 harness;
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


TEST(Http2ConnectionStandards, DispatchesEmptyPostOnHeadersEndStream) {
    connection_harness_2 harness;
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
    harness.feed(make_headers_frame_2(1, request_headers_2("POST", "/empty"), true));
    EXPECT_TRUE(dispatched);
    EXPECT_EQ(received_path, "/empty");
    EXPECT_EQ(received_size, 0u);
}

TEST(Http2ConnectionStandards, DataBeforeHeadersResetsStream) {
    connection_harness_2 harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_data_frame(1, "orphan", true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = read_be32_2(frame.payload, 0) == static_cast<uint32_t>(http2_error::protocol_error);
        }
        if (frame.type == http2_frame_type::goaway && frame.payload.size() >= 8) {
            reset = read_be32_2(frame.payload, 4) == static_cast<uint32_t>(http2_error::protocol_error);
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2ConnectionStandards, MaxConcurrentStreamsRejectsExcessStream) {
    connection_harness_2 harness;
    harness.conn->set_max_concurrent_streams(1);
    harness.conn->set_stream_handler([](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) {});
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame_2(1, request_headers_2("GET", "/one"), true));
    harness.feed(make_headers_frame_2(3, request_headers_2("GET", "/two"), true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 3) {
            reset = true;
        }
    }
    EXPECT_TRUE(reset);
}
