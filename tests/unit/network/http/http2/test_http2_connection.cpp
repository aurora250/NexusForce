#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::concat;
using neforce::test::data_bytes;
using neforce::test::decoded_frame;
using neforce::test::handshake;
using neforce::test::make_data_frame;
using neforce::test::make_headers_frame;
using neforce::test::make_settings;
using neforce::test::make_window_update;
using neforce::test::raw_frame_header;
using neforce::test::request_headers;
using neforce::test::split_frames;
using neforce::test::text_bytes;

namespace {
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

    byte_vector raw_frame_bytes(const uint32_t length, const http2_frame_type type, const http2_flag flags,
                                const uint32_t stream_id) {
        auto bytes = raw_frame_header(length, type, flags, stream_id);
        bytes.resize(bytes.size() + length, byte_t{0});
        return bytes;
    }

    vector<http2_settings_entry> parse_settings(const byte_vector& payload) {
        vector<http2_settings_entry> entries;
        for (size_t offset = 0; offset + 6 <= payload.size(); offset += 6) {
            const uint16_t id = static_cast<uint16_t>((static_cast<uint16_t>(payload[offset]) << 8) |
                                                      static_cast<uint16_t>(payload[offset + 1]));
            const uint32_t value = endian::read_be32(payload.data() + offset + 2);
            entries.push_back({static_cast<http2_settings_id>(id), value});
        }
        return entries;
    }

    byte_vector encode_headers_block(const vector<hpack_header_field>& headers) {
        hpack_encoder encoder(http2_default_header_table_size);
        return encoder.encode(headers);
    }

    vector<hpack_header_field> request_headers_2(string_view method = "GET", string_view path = "/") {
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
            conn->set_output_sink([this](const byte_t* data, const size_t len) {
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

    class interrupted_write_socket final : public tcp_socket {
    private:
        size_t& writes_;

    public:
        explicit interrupted_write_socket(size_t& writes) :
        writes_(writes) {
            open();
        }

        ssize_t send(memory_view<const char>, int) override { return ++writes_ == 1 ? 1 : -1; }
    };

    bool find_goaway(const vector<decoded_frame>& frames, http2_error& code, uint32_t& last_stream_id) {
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::goaway) {
                if (frame.payload.size() >= 8) {
                    last_stream_id = endian::read_be32(frame.payload.data()) & 0x7FFFFFFF;
                    code = static_cast<http2_error>(endian::read_be32(frame.payload.data() + 4));
                }
                return true;
            }
        }
        return false;
    }

    bool make_socket_pair(tcp_socket& client, tcp_socket& server) {
        try {
            tcp_acceptor acceptor;
            acceptor.open(ip_address::loopback());
            const auto endpoint = acceptor.local_endpoint();
            if (!endpoint) {
                return false;
            }
            tcp_socket connecting;
            connecting.open(ip_family::inet4);
            if (!connecting.connect(*endpoint, milliseconds(2000))) {
                return false;
            }
            tcp_socket accepted = acceptor.accept();
            client = move(connecting);
            server = move(accepted);
            return true;
        } catch (const exception&) {
            return false;
        }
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
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), 2u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()) & 1u, 0u);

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

TEST(Http2ConnectionStandards, UnbufferedDataVerifiesContentLengthBeforeFinalCallback) {
    connection_harness harness;
    string received;
    size_t completed = 0;
    harness.conn->set_data_handler(
            [&](const uint32_t, const byte_t* data, const size_t size, const bool end) {
                if (size != 0) {
                    received.append(reinterpret_cast<const char*>(data), size);
                }
                completed += end ? 1 : 0;
            },
            false);
    harness.start();
    harness.feed_handshake();
    auto headers = request_headers_2("POST");
    headers.push_back({"content-length", "3"});
    harness.feed(make_headers_frame(1, headers, false));
    harness.feed(make_data_frame(1, "a", false));
    harness.feed(make_data_frame(1, "b", true));
    EXPECT_EQ(received, "a");
    EXPECT_EQ(completed, 0u);
    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1) {
            reset = true;
            EXPECT_EQ(endian::read_be32(frame.payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
        }
    }
    EXPECT_TRUE(reset);
    harness.feed(make_headers_frame(3, headers, false));
    harness.feed(make_data_frame(3, "xyz", true));
    EXPECT_EQ(received, "axyz");
    EXPECT_EQ(completed, 1u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GracefulShutdownDrainsAcceptedStreamAndRefusesNewStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.take_frames();
    harness.conn->start_graceful_shutdown(milliseconds(5000));
    http2_error status = http2_error::internal_error;
    uint32_t last = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), status, last));
    EXPECT_EQ(status, http2_error::no_error);
    EXPECT_EQ(last, 1u);
    EXPECT_FALSE(harness.conn->is_closed());
    harness.feed(make_headers_frame(3, request_headers(), true));
    const auto refused = harness.take_frames();
    ASSERT_EQ(refused.size(), 1u);
    EXPECT_EQ(refused.front().type, http2_frame_type::rst_stream);
    EXPECT_EQ(refused.front().stream_id, 3u);
    ASSERT_GE(refused.front().payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(refused.front().payload.data()), static_cast<uint32_t>(http2_error::refused_stream));
    harness.conn->send_response(1, {{":status", "200"}}, "done", true);
    const auto response = harness.take_frames();
    ASSERT_EQ(response.size(), 2u);
    EXPECT_EQ(response.back().type, http2_frame_type::data);
    EXPECT_EQ(response.back().stream_id, 1u);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GracefulShutdownClosesAtDrainDeadline) {
    connection_harness harness;
    size_t closed = 0;
    harness.conn->set_close_handler([&](uint32_t) { ++closed; });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers(), false));
    harness.conn->start_graceful_shutdown(milliseconds(10));
    harness.conn->start_graceful_shutdown(milliseconds(5000));
    const auto deadline = steady_clock::now() + milliseconds(500);
    while (!harness.conn->is_closed() && steady_clock::now() < deadline) {
        harness.ctx.run_one(20);
    }
    EXPECT_TRUE(harness.conn->is_closed());
    EXPECT_EQ(closed, 1u);
    harness.conn->set_close_handler({});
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

    harness.conn->send_push_promise(1, 2, request_headers("/style.css"));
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

    harness.conn->send_push_promise(1, 2, request_headers("/style.css"));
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

    harness.conn->send_push_promise(1, 2, request_headers("/style.css"));
    ASSERT_TRUE(harness.conn->priority_tree().contains(2));
    harness.take_frames();

    harness.feed(make_goaway(0));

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
            EXPECT_EQ(endian::read_be32(frame.payload.data()), 2u);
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
            promised_streams.push_back(endian::read_be32(frame.payload.data()));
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
    connection_harness harness;
    harness.start();
    harness.output.clear();

    byte_vector bytes = text_bytes(http2_client_preface);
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
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/"), true));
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

TEST(Http2ConnectionStandards, PriorityFrameNodeLimitRejectsNewNodes) {
    connection_harness harness;
    harness.conn->set_max_priority_nodes(4_B);
    harness.start();
    harness.feed_handshake();
    harness.take_frames();

    for (uint32_t stream_id = 1; stream_id <= 7; stream_id += 2) {
        http2_priority priority{0, 15, false};
        harness.feed(http2_framer::encode_priority_frame(stream_id, priority));
    }
    harness.take_frames();

    http2_priority priority{0, 15, false};
    harness.feed(http2_framer::encode_priority_frame(9, priority));
    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, PriorityDependencyCountsTowardNodeLimit) {
    connection_harness harness;
    harness.conn->set_max_priority_nodes(1_B);
    harness.start();
    harness.feed_handshake();
    harness.take_frames();

    auto headers = request_headers_2("GET", "/");
    http2_priority priority{3, 15, false};
    auto block = encode_headers_block(headers);
    http2_headers_frame frame;
    frame.stream_id = 1;
    frame.header_block = block;
    frame.priority = priority;
    frame.has_priority = true;
    frame.end_headers = true;
    frame.end_stream = true;
    harness.feed(http2_framer::encode_headers_frame(frame));
    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, RapidResetLimitRejectsExcessResets) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/"), true));
    harness.take_frames();

    const auto reset = make_rst_stream(1, http2_error::cancel);
    for (int i = 0; i < 1000; ++i) {
        harness.feed(reset);
    }
    harness.take_frames();

    harness.feed(reset);
    http2_error code = http2_error::no_error;
    uint32_t last_stream_id = 0;
    EXPECT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
    EXPECT_EQ(code, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, HeaderBlockLimitRejectsRequest) {
    connection_harness harness;
    harness.conn->set_max_header_block_size(64_B);
    harness.start();
    harness.feed_handshake();
    auto headers = request_headers_2("GET", "/");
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
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/"), false));
    harness.take_frames();
    harness.feed(make_data_frame(1, "0123456789", true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.payload.size() >= 4) {
            const auto reset_code = static_cast<http2_error>(endian::read_be32(frame.payload.data()));
            if (reset_code == http2_error::enhance_your_calm) {
                reset = true;
            }
        }
    }
    EXPECT_TRUE(reset);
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

    harness.feed(text_bytes(http2_client_preface));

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
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/upload"), false));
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
    connection_harness harness;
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
    headers.header_block = encode_headers_block(request_headers_2());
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

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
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

    auto headers = request_headers_2("POST", "/mismatch");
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
            EXPECT_EQ(endian::read_be32(frame.payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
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
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UppercaseHeaderNameSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2();
    headers.push_back({"Accept", "*/*"});
    harness.feed(make_headers_frame(1, headers, true));

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, ClientGoawayKeepsClientInitiatedStreamsAlive) {
    connection_harness harness;
    size_t request_count = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++request_count; });
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/keep"), false));
    ASSERT_FALSE(harness.conn->is_closed());

    http2_goaway_frame goaway;
    goaway.last_stream_id = 0;
    goaway.error_code = http2_error::no_error;
    harness.feed(http2_framer::encode_goaway_frame(goaway));
    EXPECT_FALSE(harness.conn->is_closed());

    harness.feed(make_data_frame(1, "data", true));
    EXPECT_EQ(request_count, 1u);
    harness.conn->send_response(1, {{":status", "200"}}, "done", true);
    const auto response = harness.take_frames();
    ASSERT_GE(response.size(), 2u);
    EXPECT_EQ(response.back().type, http2_frame_type::data);
    EXPECT_EQ(response.back().stream_id, 1u);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SeparatePrefaceAndSettingsWritesAreAccepted) {
    connection_harness harness;
    harness.start();
    const auto server_preface = harness.take_frames();
    ASSERT_EQ(server_preface.size(), 1u);
    EXPECT_EQ(server_preface.front().type, http2_frame_type::settings);
    const auto bytes = handshake();
    const auto preface_size = http2_client_preface.size();
    harness.conn->process_input(bytes.data(), preface_size);
    EXPECT_TRUE(harness.take_frames().empty());
    harness.conn->process_input(bytes.data() + preface_size, bytes.size() - preface_size);
    const auto ack = harness.take_frames();
    ASSERT_EQ(ack.size(), 1u);
    EXPECT_EQ(ack.front().type, http2_frame_type::settings);
    EXPECT_EQ(ack.front().flags, http2_flag::ack);
}

TEST(Http2ConnectionStandards, InterruptedServerPrefaceNotifiesCloseWithoutRetry) {
    reactor ctx;
    size_t writes = 0;
    size_t closed = 0;
    const auto conn = make_shared<http2_connection>(make_unique<interrupted_write_socket>(writes), ctx);
    conn->set_close_handler([&](const uint32_t error) {
        ++closed;
        EXPECT_EQ(error, static_cast<uint32_t>(http2_error::internal_error));
    });
    EXPECT_NO_THROW(conn->start());
    EXPECT_TRUE(conn->is_closed());
    EXPECT_EQ(writes, 2u);
    EXPECT_EQ(closed, 1u);
    conn->start();
    EXPECT_EQ(writes, 2u);
    EXPECT_EQ(closed, 1u);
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

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/one"), false));
    harness.feed(make_headers_frame(3, request_headers_2("POST", "/two"), false));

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

    harness.feed(make_headers_frame(2, request_headers_2(), true));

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

    harness.feed(make_headers_frame(5, request_headers_2("POST", "/five"), false));
    harness.feed(make_headers_frame(3, request_headers_2("POST", "/three"), true));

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

    harness.feed(make_headers_frame(1, request_headers_2(), true));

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
    harness.feed(text_bytes(http2_client_preface));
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
    harness.feed(text_bytes(http2_client_preface));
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

    harness.feed(make_headers_frame(1, request_headers_2(), false));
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

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/flow"), false));
    harness.feed(make_window_update(1, http2_max_window_size));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::flow_control_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, OversizedHeaderListRespondsWith431) {
    connection_harness harness;
    harness.conn->local_settings().set(http2_settings_id::max_header_list_size, 100);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2();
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
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/empty"), true));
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
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::protocol_error);
        }
        if (frame.type == http2_frame_type::goaway && frame.payload.size() >= 8) {
            reset = endian::read_be32(frame.payload.data() + 4) == static_cast<uint32_t>(http2_error::protocol_error);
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
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/one"), true));
    harness.feed(make_headers_frame(3, request_headers_2("GET", "/two"), true));
    const auto frames = harness.take_frames();
    bool reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 3) {
            reset = true;
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2ConnectionStandards, InvalidPrefaceSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    const string invalid_preface(24, 'x');
    harness.feed(text_bytes(invalid_preface.view()));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ReadBufferOverflowSendsGoaway) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(byte_vector(65537, byte_t{0}));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::enhance_your_calm);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UnexpectedContinuationSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_continuation_frame frame;
    frame.stream_id = 1;
    frame.header_block = {0x82};
    frame.end_headers = true;
    harness.feed(http2_framer::encode_continuation_frame(frame));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, PushPromiseFromClientIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_push_promise_frame frame;
    frame.stream_id = 1;
    frame.promised_stream_id = 2;
    frame.header_block = {0x82};
    frame.end_headers = true;
    harness.feed(http2_framer::encode_push_promise_frame(frame));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, RstStreamOnIdleStreamSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_rst_stream(1, http2_error::cancel));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, WindowUpdateOnIdleStreamSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(1, 1_B));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, WindowUpdateZeroOnStreamResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(1, 0_B));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ConnectionWindowUpdateOverflowSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(0, http2_max_window_size));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
}

TEST(Http2ConnectionStandards, PriorityFrameBadLengthResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    byte_vector frame = raw_frame_header(4, http2_frame_type::priority, http2_flag::none, 3);
    frame.resize(13, 0);
    harness.feed(frame);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 3u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::frame_size_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PriorityFrameSelfDependencyResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(http2_framer::encode_priority_frame(3, http2_priority{3, 15, false}));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 3u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, HeadersSelfDependencyResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2(), true, true, http2_priority{1, 15, false}));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, InvalidHeadersPaddingSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(raw_frame_header(0, http2_frame_type::headers, http2_flag::padded, 1));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
}

TEST(Http2ConnectionStandards, InvalidDataPaddingSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(raw_frame_header(0, http2_frame_type::data, http2_flag::padded, 1));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, TrailingHeadersWithoutEndStreamSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_headers_frame(1, {{"x-checksum", "1"}}, false));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, InvalidTrailerFieldsSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_headers_frame(1, {{"X-Bad", "1"}}, true));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, UnknownFrameTypeIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(raw_frame_header(0, static_cast<http2_frame_type>(0x0A), http2_flag::none, 0));

    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SettingsAndPingAckAreIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    http2_settings_frame ack;
    ack.ack = true;
    harness.feed(http2_framer::encode_settings_frame(ack));
    http2_ping_frame ping;
    ping.ack = true;
    ping.opaque_data = 0x0102030405060708ULL;
    harness.feed(http2_framer::encode_ping_frame(ping));

    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StopIsIdempotentAndBlocksFurtherOutput) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.conn->stop();
    EXPECT_TRUE(harness.conn->is_closed());
    harness.conn->stop();
    harness.conn->start();
    harness.conn->send_response(1, {{":status", "200"}}, "x", true);
    harness.conn->send_headers(1, {{":status", "200"}}, true);
    harness.conn->send_data(1, "x", true);
    harness.conn->send_trailers(1, {{"x-trailer", "y"}});
    harness.conn->send_rst_stream(1, http2_error::cancel);
    harness.conn->send_goaway();
    harness.conn->handle_upgrade_request(1, request_headers_2(), nullptr, 0, true);

    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, HeadersOnlyContentLengthMismatchResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2("POST", "/length");
    headers.push_back({"content-length", "5"});
    harness.feed(make_headers_frame(1, headers, true));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
    EXPECT_EQ(frames[0].stream_id, 1u);
    ASSERT_GE(frames[0].payload.size(), 4u);
    EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GracefulShutdownBeforeStartClosesImmediately) {
    connection_harness harness;
    harness.conn->start_graceful_shutdown(milliseconds(1000));
    EXPECT_TRUE(harness.conn->is_closed());
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, GracefulShutdownZeroTimeoutCloses) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/slow"), false));
    static_cast<void>(harness.take_frames());

    harness.conn->start_graceful_shutdown(milliseconds(0));

    http2_error error = http2_error::internal_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_EQ(last_stream_id, 1u);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SendHeadersEndStreamFinishesStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_headers(1, {{":status", "204"}}, true);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 1u);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);

    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    ASSERT_FALSE(fields.empty());
    EXPECT_EQ(fields[0].name, ":status");
    EXPECT_EQ(fields[0].value, "204");

    harness.conn->send_data(1, "late", true);
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, SendDataOnUnknownStreamIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_data(9, "payload", true);

    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SendResponseUnknownEvenStreamIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(2, {{":status", "200"}}, "body", true);
    harness.conn->send_headers(2, {{":status", "200"}}, true);

    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, PushPromiseRejectsInvalidTargets) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 0, request_headers_2("/a"));
    harness.conn->send_push_promise(1, 3, request_headers_2("/a"));
    harness.conn->send_push_promise(1, 0x80000000U, request_headers_2("/a"));
    EXPECT_TRUE(harness.take_frames().empty());

    harness.conn->send_push_promise(1, 2, request_headers_2("/b"));
    ASSERT_FALSE(harness.take_frames().empty());
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 2u);

    harness.conn->send_push_promise(1, 2, request_headers_2("/duplicate"));
    harness.conn->send_push_promise(0, 4, request_headers_2("/zero"));
    harness.conn->send_push_promise(2, 6, request_headers_2("/even"));
    harness.conn->send_push_promise(9, 8, request_headers_2("/missing"));
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, PushResourceRejectsInvalidPaths) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    EXPECT_FALSE(harness.conn->push_resource(1, "relative.css"));
    EXPECT_FALSE(harness.conn->push_resource(0, "/zero"));
    EXPECT_FALSE(harness.conn->push_resource(2, "/even"));
    EXPECT_FALSE(harness.conn->push_resource(9, "/missing"));
    EXPECT_TRUE(harness.conn->push_resource(1, "/ok.css"));
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 2u);
    EXPECT_FALSE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, PushPromiseSplitsIntoContinuation) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2("/big");
    headers.push_back({"x-big", string(40000, 'b')});
    harness.conn->send_push_promise(1, 2, headers);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 2u);
    EXPECT_EQ(frames.front().type, http2_frame_type::push_promise);
    EXPECT_EQ(frames.front().stream_id, 1u);
    EXPECT_EQ(frames.front().flags & http2_flag::end_headers, http2_flag::none);
    EXPECT_EQ(frames.back().type, http2_frame_type::continuation);
    EXPECT_EQ(frames.back().stream_id, 1u);
    EXPECT_NE(frames.back().flags & http2_flag::end_headers, http2_flag::none);
}

TEST(Http2ConnectionStandards, LocalInvalidMaxFrameFallsBackToDefault) {
    connection_harness harness;
    harness.conn->local_settings().set(http2_settings_id::max_frame_size, 1);
    harness.start();

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::settings);
    const auto entries = parse_settings(frames[0].payload);
    bool found = false;
    for (const auto& entry: entries) {
        if (entry.id == http2_settings_id::max_frame_size) {
            found = true;
            EXPECT_EQ(entry.value, static_cast<uint32_t>(http2_max_frame_size.bytes()));
        }
    }
    EXPECT_TRUE(found);
}

TEST(Http2ConnectionStandards, ResponseHeadersStripConnectionSpecificFields) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.headers["Connection"] = "close";
    response.headers["Transfer-Encoding"] = "chunked";
    response.headers["X-Keep"] = "yes";
    response.body = "ok";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 1u);
    ASSERT_EQ(frames[0].type, http2_frame_type::headers);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_keep = false;
    for (const auto& field: fields) {
        EXPECT_NE(field.name, "connection");
        EXPECT_NE(field.name, "transfer-encoding");
        if (field.name == "x-keep") {
            saw_keep = field.value == "yes";
        }
    }
    EXPECT_TRUE(saw_keep);
}

TEST(Http2ConnectionStandards, TrailersFilterConnectionSpecificFields) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.body = "body";
    response.trailers["Connection"] = "close";
    response.trailers["Keep-Alive"] = "timeout=5";
    response.trailers["X-Trailer"] = "yes";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames.back().type, http2_frame_type::headers);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames.back().payload.data(), frames.back().payload.size(), fields, error));
    bool saw_trailer = false;
    for (const auto& field: fields) {
        EXPECT_NE(field.name, "connection");
        EXPECT_NE(field.name, "keep-alive");
        if (field.name == "x-trailer") {
            saw_trailer = field.value == "yes";
        }
    }
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, RouterPreservesQueryAndTrailers) {
    http_router router;
    string seen_path;
    string seen_query;
    string seen_body;
    string seen_trailer;
    router.post("/search", [&](http_request& request, http_response& response) {
        seen_path = request.path;
        seen_query = request.query;
        seen_body = request.body;
        const auto trailer = request.trailers.find("x-checksum");
        if (trailer != request.trailers.end()) {
            seen_trailer = trailer->second;
        }
        response.status = http_status::ok;
        response.body = "found";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("POST", "/search?q=1"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_headers_frame(1, {{"x-checksum", "1234"}}, true));

    EXPECT_EQ(seen_path, "/search");
    EXPECT_EQ(seen_query, "q=1");
    EXPECT_EQ(seen_body, "abc");
    EXPECT_EQ(seen_trailer, "1234");
    EXPECT_FALSE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, HeadResponseBodyIsCleared) {
    http_router router;
    router.head("/head", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.body = "not-sent";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("HEAD", "/head"), true));

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, PushRoutesQueryAndFiltersHeaders) {
    http_router router;
    string pushed_path;
    string pushed_query;
    string pushed_extra;
    router.get("/index.html", [&](http_request& request, http_response& response) {
        flat_unordered_map<string, string> extras;
        extras["Connection"] = "close";
        extras["X-Extra"] = "7";
        static_cast<void>(request.push("/p?x=1", extras));
        response.status = http_status::ok;
        response.body = "ok";
    });
    router.get("/p", [&](http_request& request, http_response& response) {
        pushed_path = request.path;
        pushed_query = request.query;
        pushed_extra = string(request.header("x-extra"));
        response.status = http_status::ok;
        response.body = "pushed";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/index.html"), true));

    EXPECT_EQ(pushed_path, "/p");
    EXPECT_EQ(pushed_query, "x=1");
    EXPECT_EQ(pushed_extra, "7");

    const auto frames = harness.take_frames();
    bool saw_promise = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::push_promise && frame.payload.size() > 4) {
            saw_promise = true;
            hpack_decoder decoder;
            vector<hpack_header_field> fields;
            hpack_error error = hpack_error::none;
            ASSERT_TRUE(decoder.decode(frame.payload.data() + 4, frame.payload.size() - 4, fields, error));
            bool saw_extra = false;
            for (const auto& field: fields) {
                EXPECT_NE(field.name, "connection");
                if (field.name == "x-extra") {
                    saw_extra = field.value == "7";
                }
            }
            EXPECT_TRUE(saw_extra);
        }
    }
    EXPECT_TRUE(saw_promise);
}

TEST(Http2ConnectionStandards, TrailersOnlyResponseMergesIntoHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.trailers["X-Checksum"] = "abc";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_status = false;
    bool saw_trailer = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_status = field.value == "200";
        } else if (field.name == "x-checksum") {
            saw_trailer = field.value == "abc";
        }
    }
    EXPECT_TRUE(saw_status);
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, ResponseWithBodyAndTrailersEmitsAllFrames) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.body = "hello";
    response.trailers["x-done"] = "1";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(frames[1].flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), "hello");
    EXPECT_EQ(frames[2].type, http2_frame_type::headers);
    EXPECT_NE(frames[2].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[2].payload.data(), frames[2].payload.size(), fields, error));
    bool saw_trailer = false;
    for (const auto& field: fields) {
        if (field.name == "x-done") {
            saw_trailer = field.value == "1";
        }
    }
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, ResponseStatusBelow200IsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = static_cast<http_status>(150);
    response.body = "ignored";
    harness.conn->send_http_response(1, response, true);

    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StreamingResponseEmitsDataCookiesAndTrailers) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.headers["Content-Length"] = "999";
    response.headers["Connection"] = "close";
    response.headers["X-Stream"] = "1";
    http_cookie cookie;
    cookie.name = http_cookie_name("sid");
    cookie.value = "abc";
    response.cookies.push_back(move(cookie));
    response.trailers["X-Done"] = "yes";
    response.stream_body = [](http_response::body_writer writer) {
        EXPECT_TRUE(writer(""));
        EXPECT_TRUE(writer("chunk"));
    };
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> header_fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), header_fields, error));
    bool saw_stream_header = false;
    bool saw_cookie = false;
    for (const auto& field: header_fields) {
        EXPECT_NE(field.name, "content-length");
        EXPECT_NE(field.name, "connection");
        if (field.name == "x-stream") {
            saw_stream_header = field.value == "1";
        } else if (field.name == "set-cookie") {
            saw_cookie = field.value.starts_with("sid=abc");
        }
    }
    EXPECT_TRUE(saw_stream_header);
    EXPECT_TRUE(saw_cookie);

    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), "chunk");
    EXPECT_EQ(frames[2].type, http2_frame_type::headers);
    EXPECT_NE(frames[2].flags & http2_flag::end_stream, http2_flag::none);
    vector<hpack_header_field> trailer_fields;
    ASSERT_TRUE(decoder.decode(frames[2].payload.data(), frames[2].payload.size(), trailer_fields, error));
    bool saw_trailer = false;
    for (const auto& field: trailer_fields) {
        if (field.name == "x-done") {
            saw_trailer = field.value == "yes";
        }
    }
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, StreamingResponseProducerFailureResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.stream_body = [](http_response::body_writer) {
        NEFORCE_THROW_EXCEPTION(http_exception("producer failed"));
    };
    harness.conn->send_http_response(1, response, true);

    http2_ping_frame ping;
    ping.opaque_data = 1;
    harness.feed(http2_framer::encode_ping_frame(ping));
    const auto frames = harness.take_frames();
    bool saw_reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            saw_reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::internal_error);
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StreamingResponseWithoutEndStreamKeepsStreamOpen) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.stream_body = [](http_response::body_writer writer) { static_cast<void>(writer("part")); };
    harness.conn->send_http_response(1, response, false);

    auto frames = harness.take_frames();
    ASSERT_GE(frames.size(), 2u);
    for (const auto& frame: frames) {
        EXPECT_EQ(frame.flags & http2_flag::end_stream, http2_flag::none);
    }
    harness.conn->send_data(1, "rest", true);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::data);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, FrameAfterConnectionErrorIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    byte_vector bytes = make_rst_stream(1, http2_error::cancel);
    http2_ping_frame ping;
    ping.opaque_data = 0x0102030405060708ULL;
    const auto ping_bytes = http2_framer::encode_ping_frame(ping);
    bytes.insert(bytes.end(), ping_bytes.begin(), ping_bytes.end());
    harness.feed(bytes);

    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    for (const auto& frame: frames) {
        EXPECT_NE(frame.type, http2_frame_type::ping);
    }
    EXPECT_TRUE(harness.conn->is_closed());

    harness.feed(http2_framer::encode_ping_frame(ping));
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, RedirectResponseSendsLocation) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = static_cast<http_status>(301);
    response.redirect_url = "https://example.com/new";
    response.body = "ignored";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_status = false;
    bool saw_location = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_status = field.value == "301";
        } else if (field.name == "location") {
            saw_location = field.value == "https://example.com/new";
        }
    }
    EXPECT_TRUE(saw_status);
    EXPECT_TRUE(saw_location);
}

TEST(Http2ConnectionStandards, PushResourceFiltersExtraHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    vector<hpack_header_field> extra{{"Connection", "close"}, {"X-Direct", "1"}};
    ASSERT_TRUE(harness.conn->push_resource(1, "/direct.css", extra));

    const auto frames = harness.take_frames();
    bool saw_promise = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::push_promise && frame.payload.size() > 4) {
            saw_promise = true;
            hpack_decoder decoder;
            vector<hpack_header_field> fields;
            hpack_error error = hpack_error::none;
            ASSERT_TRUE(decoder.decode(frame.payload.data() + 4, frame.payload.size() - 4, fields, error));
            bool saw_direct = false;
            for (const auto& field: fields) {
                EXPECT_NE(field.name, "connection");
                if (field.name == "x-direct") {
                    saw_direct = field.value == "1";
                }
            }
            EXPECT_TRUE(saw_direct);
        }
    }
    EXPECT_TRUE(saw_promise);
}

TEST(Http2ConnectionStandards, UpgradeRequestRejectsInvalidStreamIds) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->handle_upgrade_request(0, request_headers_2(), nullptr, 0, true);
    harness.conn->handle_upgrade_request(2, request_headers_2(), nullptr, 0, true);
    EXPECT_EQ(harness.conn->last_stream_id(), 0u);

    harness.conn->stop();
    harness.conn->handle_upgrade_request(1, request_headers_2(), nullptr, 0, true);
    EXPECT_EQ(harness.conn->last_stream_id(), 0u);
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, PeerGoawayDropsServerStreamsAndFiltersFrames) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 2, request_headers_2("/pushed"));
    ASSERT_FALSE(harness.take_frames().empty());

    harness.feed(make_goaway(0));
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(4, {{":status", "200"}}, "x", true);
    harness.conn->send_headers(4, {{":status", "200"}}, false);
    harness.conn->send_data(4, "x", true);
    harness.conn->send_trailers(4, {{"x-done", "1"}});
    harness.conn->send_push_promise(1, 2, request_headers_2("/blocked"));
    EXPECT_TRUE(harness.take_frames().empty());

    harness.feed(make_data_frame(2, "ignored", true));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());

    harness.conn->send_response(1, {{":status", "200"}}, {}, true);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GoawayWithoutStreamsKeepsConnectionAlive) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_goaway(0));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());

    http2_ping_frame ping;
    ping.opaque_data = 0x1122334455667788ULL;
    harness.feed(http2_framer::encode_ping_frame(ping));
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::ping);
    EXPECT_NE(frames[0].flags & http2_flag::ack, http2_flag::none);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, HeadersOnPushedStreamRejected) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 2, request_headers_2("/pushed"));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(2, request_headers_2("/duplicate"), true));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, TrailersPriorityLimitRejectsUpdate) {
    connection_harness harness;
    harness.conn->set_max_priority_nodes(1_B);
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("GET", "/"), false, true, http2_priority{0, 15, false}));
    harness.feed(make_headers_frame(1, {{"x-trailer", "1"}}, true, true, http2_priority{5, 15, false}));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::enhance_your_calm);
}

TEST(Http2ConnectionStandards, DataAfterUpgradeDispatchResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->handle_upgrade_request(1, request_headers_2("POST", "/upgrade"), nullptr, 0, false);
    harness.feed(make_data_frame(1, "x", false));

    bool reset = false;
    bool stream_window = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::stream_closed);
        }
        if (frame.type == http2_frame_type::window_update && frame.stream_id == 1) {
            stream_window = true;
        }
    }
    EXPECT_TRUE(reset);
    EXPECT_TRUE(stream_window);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, DataHandlerStoppingConnectionSkipsBuffering) {
    connection_harness harness;
    size_t data_calls = 0;
    size_t stream_calls = 0;
    harness.conn->set_data_handler(
            [&](const uint32_t, const byte_t*, const size_t, const bool) {
                ++data_calls;
                harness.conn->stop();
            },
            true);
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++stream_calls; });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/"), false));
    static_cast<void>(harness.take_frames());

    harness.feed(make_data_frame(1, "abc", false));
    EXPECT_EQ(data_calls, 1u);
    EXPECT_EQ(stream_calls, 0u);
    EXPECT_TRUE(harness.conn->is_closed());
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, StreamingProducerStopSkipsRemainingWrites) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    bool wrote = true;
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) {
        harness.conn->stop();
        wrote = writer("chunk");
    };
    harness.conn->send_http_response(1, response, true);

    EXPECT_FALSE(wrote);
    EXPECT_TRUE(harness.conn->is_closed());
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, StreamingProducerBackpressureRejectsWrites) {
    connection_harness harness;
    harness.conn->set_stream_backpressure_limit(0_B);
    harness.conn->set_stream_backpressure_limit(1_B);
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    bool first = true;
    bool second = true;
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) {
        first = writer("ab");
        second = writer("cd");
    };
    harness.conn->send_http_response(1, response, true);

    EXPECT_FALSE(first);
    EXPECT_FALSE(second);
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(data_bytes(frames, 1), 0u);

    harness.feed(make_window_update(1, 2_B));
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::data);
    EXPECT_EQ(string(frames[0].payload.begin(), frames[0].payload.end()), "ab");
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, StreamingProducerResetSkipsRemainingWrites) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    bool wrote = true;
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) {
        harness.conn->send_rst_stream(1, http2_error::cancel);
        wrote = writer("x");
    };
    harness.conn->send_http_response(1, response, true);
    EXPECT_FALSE(wrote);

    http2_ping_frame ping;
    ping.opaque_data = 7;
    harness.feed(http2_framer::encode_ping_frame(ping));
    bool saw_reset = false;
    bool saw_headers = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            saw_reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::cancel);
        }
        if (frame.type == http2_frame_type::headers && frame.stream_id == 1) {
            saw_headers = true;
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_TRUE(saw_headers);
}

TEST(Http2ConnectionStandards, StreamingProducerUnknownExceptionResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.stream_body = [](http_response::body_writer) { throw http2_error::cancel; };
    harness.conn->send_http_response(1, response, true);

    http2_ping_frame ping;
    ping.opaque_data = 9;
    harness.feed(http2_framer::encode_ping_frame(ping));
    bool saw_reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            saw_reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::internal_error);
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, EmptyDataFrameDispatchesRequest) {
    connection_harness harness;
    size_t calls = 0;
    size_t body_len = 1;
    bool ended = false;
    harness.conn->set_stream_handler(
            [&](const uint32_t, const vector<hpack_header_field>&, const byte_t*, const size_t len, const bool end) {
                ++calls;
                body_len = len;
                ended = end;
            });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/"), false));
    static_cast<void>(harness.take_frames());

    harness.feed(make_data_frame(1, "", true));
    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(body_len, 0u);
    EXPECT_TRUE(ended);
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PushResourceRespectsConcurrentLimit) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}, {http2_settings_id::max_concurrent_streams, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    EXPECT_FALSE(harness.conn->push_resource(1, ""));
    harness.conn->send_push_promise(1, 2, request_headers_2("/held"));
    ASSERT_FALSE(harness.take_frames().empty());

    EXPECT_FALSE(harness.conn->push_resource(1, "/blocked"));
    EXPECT_TRUE(harness.take_frames().empty());

    harness.feed(make_rst_stream(2, http2_error::cancel));
    static_cast<void>(harness.take_frames());
    EXPECT_TRUE(harness.conn->push_resource(1, "/next"));

    const auto frames = harness.take_frames();
    bool saw_promise = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::push_promise && frame.stream_id == 1 && frame.payload.size() >= 4) {
            saw_promise = endian::read_be32(frame.payload.data()) == 4u;
        }
    }
    EXPECT_TRUE(saw_promise);
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);
}

TEST(Http2ConnectionStandards, PushResourceRejectsExhaustedStreamIds) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 0x7FFFFFFEU, request_headers_2("/last"));
    ASSERT_FALSE(harness.take_frames().empty());

    EXPECT_FALSE(harness.conn->push_resource(1, "/overflow"));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 0x7FFFFFFEU);
}

TEST(Http2ConnectionStandards, ExpiredPushCallbacksReturnFalse) {
    http_router router;
    flat_unordered_map<string, string> push_headers;
    http_push_handler request_push;
    http_push_handler pushed_push;
    router.get("/", [&](http_request& request, http_response& response) {
        request_push = request.push_callback;
        static_cast<void>(request.push("/p", push_headers));
        response.status = http_status::ok;
        response.body = "ok";
    });
    router.get("/p", [&](http_request& request, http_response& response) {
        pushed_push = request.push_callback;
        response.status = http_status::ok;
        response.body = "p";
    });

    {
        connection_harness harness;
        harness.conn->set_router(&router);
        harness.start();
        harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
        harness.feed(make_headers_frame(1, request_headers_2("GET", "/"), true));
        static_cast<void>(harness.take_frames());
        EXPECT_TRUE(static_cast<bool>(request_push));
        EXPECT_TRUE(static_cast<bool>(pushed_push));
    }

    EXPECT_FALSE(request_push("/x", push_headers));
    EXPECT_FALSE(pushed_push("/y", push_headers));
}

TEST(Http2ConnectionStandards, RedirectDefaultsInvalidStatus) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;

    http_response response;
    response.status = http_status::ok;
    response.redirect_url = "https://example.com/default";
    response.body = "ignored";
    harness.conn->send_http_response(1, response, true);
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_status = false;
    bool saw_location = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_status = field.value == "302";
        } else if (field.name == "location") {
            saw_location = field.value == "https://example.com/default";
        }
    }
    EXPECT_TRUE(saw_status);
    EXPECT_TRUE(saw_location);

    response.status = static_cast<http_status>(404);
    response.redirect_url = "https://example.com/error";
    harness.conn->send_http_response(3, response, true);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    fields.clear();
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool defaulted_status = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            defaulted_status = field.value == "302";
        }
    }
    EXPECT_TRUE(defaulted_status);
}

TEST(Http2ConnectionStandards, NormalizeFailureRespondsWithHttpStatus) {
    http_router router;
    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;

    const string long_path = "/" + string(8200, 'a');
    harness.feed(make_headers_frame(1, request_headers_2("GET", long_path.view()), true));
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    ASSERT_EQ(frames[0].type, http2_frame_type::headers);
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_long_status = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_long_status = field.value == "414";
        }
    }
    EXPECT_TRUE(saw_long_status);

    string bad_path = "/bad";
    bad_path.push_back('\x01');
    harness.feed(make_headers_frame(3, request_headers_2("GET", bad_path.view()), true));
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    ASSERT_EQ(frames[0].type, http2_frame_type::headers);
    fields.clear();
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_bad_status = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_bad_status = field.value == "400";
        }
    }
    EXPECT_TRUE(saw_bad_status);
}

TEST(Http2ConnectionStandards, StreamAndTrailerHandlersReceiveRequest) {
    connection_harness harness;
    size_t stream_calls = 0;
    size_t trailer_calls = 0;
    string body;
    string trailer;
    bool ended = false;
    harness.conn->set_stream_handler([&](const uint32_t, const vector<hpack_header_field>&, const byte_t* data,
                                         const size_t len, const bool end) {
        ++stream_calls;
        body.assign(reinterpret_cast<const char*>(data), len);
        ended = end;
    });
    harness.conn->set_trailer_handler([&](const uint32_t, const vector<hpack_header_field>& trailers) {
        ++trailer_calls;
        for (const auto& field: trailers) {
            if (field.name == "x-done") {
                trailer = field.value;
            }
        }
    });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_headers_frame(1, {{"x-done", "1"}}, true));

    EXPECT_EQ(stream_calls, 1u);
    EXPECT_EQ(trailer_calls, 1u);
    EXPECT_EQ(body, "abc");
    EXPECT_EQ(trailer, "1");
    EXPECT_TRUE(ended);
}

TEST(Http2ConnectionStandards, StreamingDataHandlerSkipsStreamHandler) {
    connection_harness harness;
    size_t chunks = 0;
    size_t stream_calls = 0;
    size_t trailer_calls = 0;
    string received;
    harness.conn->set_data_handler(
            [&](const uint32_t, const byte_t* data, const size_t len, const bool) {
                ++chunks;
                if (data != nullptr && len > 0) {
                    received.append(reinterpret_cast<const char*>(data), len);
                }
            },
            false);
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++stream_calls; });
    harness.conn->set_trailer_handler([&](const uint32_t, const vector<hpack_header_field>&) { ++trailer_calls; });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/stream"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_data_frame(1, "de", false));
    harness.feed(make_headers_frame(1, {{"x-done", "1"}}, true));

    EXPECT_EQ(chunks, 2u);
    EXPECT_EQ(received, "abcde");
    EXPECT_EQ(trailer_calls, 1u);
    EXPECT_EQ(stream_calls, 0u);
}

TEST(Http2ConnectionStandards, SettingsInitialWindowOverflowSendsGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/flow"), false));
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings({{http2_settings_id::initial_window_size, 0}}));
    static_cast<void>(harness.take_frames());
    harness.feed(make_window_update(1, http2_max_window_size));
    static_cast<void>(harness.take_frames());
    harness.feed(make_settings({{http2_settings_id::initial_window_size, 1}}));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::flow_control_error);
}

TEST(Http2ConnectionStandards, WindowUpdateOnClosedStreamIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    harness.feed(make_rst_stream(1, http2_error::cancel));
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(1, 1_B));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SendGoawayIncludesDebugData) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_goaway(http2_error::internal_error, "boom");
    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::internal_error);
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::goaway) {
            ASSERT_EQ(frame.payload.size(), 12u);
            EXPECT_EQ(string(frame.payload.begin() + 8, frame.payload.end()), "boom");
        }
    }
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GracefulShutdownWithoutStreamsClosesImmediately) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->start_graceful_shutdown(milliseconds(1000));
    const auto frames = harness.take_frames();
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(frames, error, last_stream_id));
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StartTwiceEmitsSinglePreface) {
    connection_harness harness;
    harness.conn->set_max_concurrent_streams(0);
    EXPECT_EQ(harness.conn->local_settings().max_concurrent_streams(), 100u);
    harness.conn->set_max_concurrent_streams(7);
    EXPECT_EQ(harness.conn->local_settings().max_concurrent_streams(), 7u);
    harness.start();
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::settings);

    harness.start();
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, ProcessInputGuards) {
    connection_harness harness;
    byte_t dummy = 0;
    harness.conn->process_input(&dummy, 0);
    harness.conn->process_input(nullptr, 16);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.conn->stop();

    const auto bytes = handshake();
    harness.conn->process_input(bytes.data(), bytes.size());
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SendResponseWhileDrainingIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/slow"), false));
    static_cast<void>(harness.take_frames());
    harness.conn->start_graceful_shutdown(milliseconds(5000));
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(3, {{":status", "200"}}, "x", true);
    harness.conn->send_headers(5, {{":status", "200"}}, true);
    harness.conn->send_data(7, "x", false);
    harness.conn->send_trailers(9, {{"x-done", "1"}});
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, DataAfterCompletedRequestResetsClosedStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.feed(make_data_frame(1, "late", false));
    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::stream_closed);
        }
    }
    EXPECT_TRUE(reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, DataHandlerResetDropsBufferedData) {
    connection_harness harness;
    size_t data_calls = 0;
    size_t stream_calls = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++stream_calls; });
    harness.conn->set_data_handler(
            [&](const uint32_t stream_id, const byte_t*, const size_t, const bool) {
                ++data_calls;
                harness.conn->send_rst_stream(stream_id, http2_error::cancel);
            },
            true);
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/reset"), false));
    harness.feed(make_data_frame(1, "abc", false));

    EXPECT_EQ(data_calls, 1u);
    EXPECT_EQ(stream_calls, 0u);
    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::cancel);
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2ConnectionStandards, SendTrailersOnUnknownStreamIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_trailers(9, {{"x-done", "1"}});
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ResponseFiltersReservedHeadersAndTrailers) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.body = "body";
    response.headers["Connection"] = "close";
    response.headers["Transfer-Encoding"] = "chunked";
    response.headers["Keep-Alive"] = "timeout=5";
    response.headers["Proxy-Connection"] = "keep-alive";
    response.headers["Upgrade"] = "h2c";
    response.headers[":bad"] = "drop";
    response.headers["X-Keep"] = "yes";
    response.trailers[""] = "empty";
    response.trailers[":bad"] = "drop";
    response.trailers["Connection"] = "close";
    response.trailers["Transfer-Encoding"] = "chunked";
    response.trailers["Keep-Alive"] = "timeout=5";
    response.trailers["Proxy-Connection"] = "keep-alive";
    response.trailers["Upgrade"] = "h2c";
    response.trailers["X-Trailer"] = "yes";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(frames[2].type, http2_frame_type::headers);
    hpack_decoder decoder;
    vector<hpack_header_field> header_fields;
    vector<hpack_header_field> trailer_fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), header_fields, error));
    ASSERT_TRUE(decoder.decode(frames[2].payload.data(), frames[2].payload.size(), trailer_fields, error));
    const auto is_reserved = [](const string& name) {
        return name.empty() || name.starts_with(":") || name == "connection" || name == "transfer-encoding" ||
               name == "keep-alive" || name == "proxy-connection" || name == "upgrade";
    };
    bool saw_header = false;
    for (const auto& field: header_fields) {
        if (field.name == ":status") {
            continue;
        }
        EXPECT_FALSE(is_reserved(field.name));
        if (field.name == "x-keep") {
            saw_header = field.value == "yes";
        }
    }
    bool saw_trailer = false;
    for (const auto& field: trailer_fields) {
        EXPECT_FALSE(is_reserved(field.name));
        if (field.name == "x-trailer") {
            saw_trailer = field.value == "yes";
        }
    }
    EXPECT_TRUE(saw_header);
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, PushExtraHeadersFilterReservedNames) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    const vector<hpack_header_field> extras{{"", "empty"},
                                            {":bad", "drop"},
                                            {"Connection", "close"},
                                            {"Transfer-Encoding", "chunked"},
                                            {"Keep-Alive", "timeout=5"},
                                            {"Proxy-Connection", "keep-alive"},
                                            {"Upgrade", "h2c"},
                                            {"X-Keep", "yes"}};
    ASSERT_TRUE(harness.conn->push_resource(1, "/filtered", extras));

    const auto frames = harness.take_frames();
    bool saw_promise = false;
    for (const auto& frame: frames) {
        if (frame.type != http2_frame_type::push_promise || frame.payload.size() <= 4) {
            continue;
        }
        saw_promise = true;
        hpack_decoder decoder;
        vector<hpack_header_field> fields;
        hpack_error error = hpack_error::none;
        ASSERT_TRUE(decoder.decode(frame.payload.data() + 4, frame.payload.size() - 4, fields, error));
        bool saw_keep = false;
        for (const auto& field: fields) {
            if (field.name.starts_with(":")) {
                continue;
            }
            EXPECT_NE(field.name, "connection");
            EXPECT_NE(field.name, "transfer-encoding");
            EXPECT_NE(field.name, "keep-alive");
            EXPECT_NE(field.name, "proxy-connection");
            EXPECT_NE(field.name, "upgrade");
            if (field.name == "x-keep") {
                saw_keep = field.value == "yes";
            }
        }
        EXPECT_TRUE(saw_keep);
    }
    EXPECT_TRUE(saw_promise);
}

TEST(Http2ConnectionStandards, PushCallbackFiltersHeaderMap) {
    http_router router;
    string pushed_extra;
    string pushed_connection;
    router.get("/index", [&](http_request& request, http_response& response) {
        flat_unordered_map<string, string> extras;
        extras[""] = "empty";
        extras[":bad"] = "drop";
        extras["Connection"] = "close";
        extras["Transfer-Encoding"] = "chunked";
        extras["Keep-Alive"] = "timeout=5";
        extras["Proxy-Connection"] = "keep-alive";
        extras["Upgrade"] = "h2c";
        extras["X-Keep"] = "yes";
        static_cast<void>(request.push("/asset", extras));
        response.status = http_status::ok;
        response.body = "ok";
    });
    router.get("/asset", [&](http_request& request, http_response& response) {
        pushed_extra = string(request.header("x-keep"));
        pushed_connection = string(request.header("connection"));
        response.status = http_status::ok;
        response.body = "asset";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/index"), true));

    EXPECT_EQ(pushed_extra, "yes");
    EXPECT_TRUE(pushed_connection.empty());
    EXPECT_FALSE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, TrailerPseudoHeaderRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_headers_frame(1, {{":bad", "1"}}, true));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, TrailerEmptyNameRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_headers_frame(1, {{"", "1"}}, true));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, TrailerConnectionHeaderRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
    harness.feed(make_headers_frame(1, {{"connection", "close"}}, true));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, ResponseCookiesAndNoBodyStatus) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::no_content;
    response.headers["X-Test"] = "1";
    http_cookie cookie;
    cookie.name = http_cookie_name("sid");
    cookie.value = "abc";
    response.cookies.push_back(move(cookie));
    response.body = "ignored";
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_status = false;
    bool saw_cookie = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_status = field.value == "204";
        } else if (field.name == "set-cookie") {
            saw_cookie = field.value.starts_with("sid=abc");
        }
    }
    EXPECT_TRUE(saw_status);
    EXPECT_TRUE(saw_cookie);
}

TEST(Http2ConnectionStandards, SendEmptyDataRespectsEndStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_headers(1, {{":status", "200"}}, false);
    static_cast<void>(harness.take_frames());
    harness.conn->send_data(1, "", false);
    EXPECT_TRUE(harness.take_frames().empty());

    harness.conn->send_data(1, "", true);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::data);
    EXPECT_TRUE(frames[0].payload.empty());
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, SendResponseOnStreamZeroWritesHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(0, {{":status", "200"}}, {}, true);
    harness.conn->send_headers(0, {{":status", "200"}}, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 2u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 0u);
    EXPECT_EQ(frames[1].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].stream_id, 0u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UpgradeRequestRepeatedStreamIsAccepted) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->handle_upgrade_request(1, request_headers_2("GET", "/first"), nullptr, 0, true);
    harness.conn->handle_upgrade_request(1, request_headers_2("GET", "/second"), nullptr, 0, true);
    EXPECT_EQ(harness.conn->last_stream_id(), 1u);
    harness.conn->handle_upgrade_request(5, request_headers_2("GET", "/five"), nullptr, 0, true);
    harness.conn->handle_upgrade_request(3, request_headers_2("GET", "/three"), nullptr, 0, true);
    EXPECT_EQ(harness.conn->last_stream_id(), 5u);
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, RouterCallbacksAfterStopAreDropped) {
    http_router router;
    connection_harness harness;
    router.get("/index", [&](http_request& request, http_response& response) {
        static_cast<void>(request.push("/asset"));
        response.status = http_status::ok;
        response.body = "ok";
    });
    router.get("/asset", [&](http_request&, http_response& response) {
        harness.conn->stop();
        response.status = http_status::ok;
        response.body = "asset";
    });
    harness.conn->set_router(&router);
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/index"), true));

    EXPECT_TRUE(harness.conn->is_closed());
    for (const auto& frame: harness.take_frames()) {
        EXPECT_NE(frame.type, http2_frame_type::headers);
    }
}

TEST(Http2ConnectionStandards, EarlyResponseThenRequestEndReleasesStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/early"), false));
    static_cast<void>(harness.take_frames());

    harness.conn->send_headers(1, {{":status", "200"}}, true);
    static_cast<void>(harness.take_frames());
    ASSERT_TRUE(harness.conn->priority_tree().contains(1));

    harness.feed(make_data_frame(1, "body", true));
    EXPECT_FALSE(harness.conn->is_closed());
    EXPECT_FALSE(harness.conn->priority_tree().contains(1));
}

TEST(Http2ConnectionStandards, OutputSinkStopDuringDataFlushFailsWrite) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    size_t flushes = 0;
    harness.conn->set_output_sink([&](const byte_t* data, const size_t len) {
        if (data != nullptr && len > 0) {
            harness.output.insert(harness.output.end(), data, data + len);
        }
        if (++flushes == 2) {
            harness.conn->stop();
        }
    });

    bool wrote = true;
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) { wrote = writer("chunk"); };
    harness.conn->send_http_response(1, response, true);

    EXPECT_FALSE(wrote);
    EXPECT_TRUE(harness.conn->is_closed());
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 2u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), "chunk");
    EXPECT_EQ(frames[1].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, OutputSinkStopDuringHeaderFlushSkipsStreamBody) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    size_t flushes = 0;
    size_t body_calls = 0;
    harness.conn->set_output_sink([&](const byte_t* data, const size_t len) {
        if (data != nullptr && len > 0) {
            harness.output.insert(harness.output.end(), data, data + len);
        }
        if (++flushes == 1) {
            harness.conn->stop();
        }
    });

    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer) { ++body_calls; };
    harness.conn->send_http_response(1, response, true);

    EXPECT_TRUE(harness.conn->is_closed());
    EXPECT_EQ(body_calls, 0u);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
}

TEST(Http2ConnectionStandards, DestructorReportsCloseHandlerException) {
    {
        connection_harness harness;
        harness.conn->set_close_handler([](uint32_t) { throw http_exception("close failed"); });
    }
    SUCCEED();
}

TEST(Http2ConnectionStandards, SocketBackedConnectionHandlesHandshakeAndEof) {
    tcp_socket client;
    tcp_socket server;
    ASSERT_TRUE(make_socket_pair(client, server));
    reactor ctx;
    byte_vector output;
    size_t closed = 0;
    auto conn = make_shared<http2_connection>(make_unique<tcp_socket>(move(client)), ctx);
    conn->set_output_sink([&](const byte_t* data, const size_t len) {
        if (data != nullptr && len > 0) {
            output.insert(output.end(), data, data + len);
        }
    });
    conn->set_close_handler([&](const uint32_t error) {
        ++closed;
        EXPECT_EQ(error, static_cast<uint32_t>(http2_error::no_error));
    });
    conn->start();
    output.clear();

    const auto bytes = handshake();
    ASSERT_NO_THROW(
            server.send_all(memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size())));
    const auto deadline = steady_clock::now() + milliseconds(500);
    while (output.empty() && steady_clock::now() < deadline) {
        ctx.run_one(20);
    }
    ASSERT_FALSE(output.empty());
    bool saw_ack = false;
    for (const auto& frame: split_frames(output)) {
        if (frame.type == http2_frame_type::settings && (frame.flags & http2_flag::ack) != http2_flag::none) {
            saw_ack = true;
        }
    }
    EXPECT_TRUE(saw_ack);

    ASSERT_TRUE(server.shutdown_send());
    const auto close_deadline = steady_clock::now() + milliseconds(500);
    while (!conn->is_closed() && steady_clock::now() < close_deadline) {
        ctx.run_one(20);
    }
    EXPECT_TRUE(conn->is_closed());
    EXPECT_EQ(closed, 1u);
}


TEST(Http2ConnectionStandards, TrailerUppercaseBoundaryNamesRejected) {
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
        harness.feed(make_headers_frame(1, {{"A", "1"}}, true));
        http2_error error = http2_error::no_error;
        uint32_t last_stream_id = 0;
        ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
        EXPECT_EQ(error, http2_error::protocol_error);
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailers"), false));
        harness.feed(make_headers_frame(1, {{"Z", "1"}}, true));
        http2_error error = http2_error::no_error;
        uint32_t last_stream_id = 0;
        ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
        EXPECT_EQ(error, http2_error::protocol_error);
    }
}

TEST(Http2ConnectionStandards, ReadBufferAtExactLimitValidatesPreface) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    harness.feed(byte_vector(65536, byte_t{0}));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PeerGoawayKeepsServerStreamAtLastStreamId) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 2, request_headers_2("/pushed"));
    static_cast<void>(harness.take_frames());
    harness.feed(make_goaway(2));
    static_cast<void>(harness.take_frames());
    ASSERT_TRUE(harness.conn->priority_tree().contains(2));

    harness.feed(make_rst_stream(2, http2_error::cancel));
    EXPECT_FALSE(harness.conn->priority_tree().contains(2));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, RequestBodyAtExactLimitAccepted) {
    connection_harness harness;
    string body;
    size_t calls = 0;
    harness.conn->set_max_request_body_size(4_B);
    harness.conn->set_stream_handler([&](const uint32_t, const vector<hpack_header_field>&, const byte_t* data,
                                         const size_t len, const bool end) {
        ++calls;
        body.assign(reinterpret_cast<const char*>(data), len);
        EXPECT_TRUE(end);
    });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/body"), false));
    harness.feed(make_data_frame(1, "abcd", true));

    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(body, "abcd");
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ReusedStreamIdEqualToLastRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    harness.feed(make_rst_stream(1, http2_error::cancel));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers_2("GET", "/again"), true));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, HeaderBlockAtExactLimitAccepted) {
    connection_harness harness;
    size_t requests = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++requests; });
    const auto block = encode_headers_block(request_headers_2());
    harness.conn->set_max_header_block_size(byte_size{block.size()});
    harness.start();
    harness.feed_handshake();

    http2_headers_frame frame;
    frame.stream_id = 1;
    frame.header_block = block;
    frame.end_stream = true;
    frame.end_headers = true;
    harness.feed(http2_framer::encode_headers_frame(frame));

    EXPECT_EQ(requests, 1u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, HeaderListAtExactLimitAccepted) {
    connection_harness harness;
    size_t requests = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++requests; });
    const auto headers = request_headers_2();
    uint64_t list_size = 0;
    for (const auto& field: headers) {
        list_size += static_cast<uint64_t>(field.name.size()) + field.value.size() + 32;
    }
    harness.conn->local_settings().set(http2_settings_id::max_header_list_size, static_cast<uint32_t>(list_size));
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, headers, true));

    EXPECT_EQ(requests, 1u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PushResourceAcceptsBoundaryStreamId) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 0x7FFFFFFCU, request_headers_2("/near-max"));
    ASSERT_FALSE(harness.take_frames().empty());
    EXPECT_TRUE(harness.conn->push_resource(1, "/max"));

    bool saw_promise = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::push_promise && frame.payload.size() >= 4) {
            saw_promise = endian::read_be32(frame.payload.data()) == 0x7FFFFFFEU;
        }
    }
    EXPECT_TRUE(saw_promise);
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 0x7FFFFFFEU);
}

TEST(Http2ConnectionStandards, PeerGoawayAllowsServerStreamOutputsAtLastStreamId) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 2, request_headers_2("/pushed"));
    static_cast<void>(harness.take_frames());
    harness.feed(make_goaway(2));
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(2, {{":status", "200"}}, string_view{}, false);
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 2u);

    harness.conn->send_headers(2, {{":status", "200"}}, false);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 2u);

    harness.conn->send_data(2, "x", false);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::data);
    EXPECT_EQ(frames[0].stream_id, 2u);
    EXPECT_EQ(string(frames[0].payload.begin(), frames[0].payload.end()), "x");

    harness.conn->send_trailers(2, {{"x-done", "1"}});
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 2u);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UpgradeRequiresStreamIdAboveLast) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());
    harness.conn->send_response(1, {{":status", "200"}}, string_view{}, true);
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(1, {{":status", "200"}}, string_view{}, true);
    EXPECT_TRUE(harness.take_frames().empty());
    harness.conn->send_headers(1, {{":status", "200"}}, true);
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, WriteBufferAtExactLimitAccepted) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake(
            {{http2_settings_id::initial_window_size, static_cast<uint32_t>(http2_max_window_size.bytes())}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());
    harness.feed(make_window_update(0, http2_max_window_size - http2_default_initial_window_size));
    static_cast<void>(harness.take_frames());

    constexpr size_t max_write_buffer = 4u * 1024u * 1024u;
    constexpr size_t header_frame_size = 30u;
    constexpr size_t data_frame_overhead = 9u;
    constexpr size_t data_frames = 256u;
    const size_t body_length = max_write_buffer - header_frame_size - data_frame_overhead * data_frames;
    EXPECT_EQ(body_length, 4191970u);
    http_response response;
    response.status = http_status::ok;
    response.body = string(body_length, 'b');
    harness.conn->send_http_response(1, response, true);

    EXPECT_FALSE(harness.conn->is_closed());
    EXPECT_EQ(harness.output.size(), max_write_buffer);
}

TEST(Http2ConnectionStandards, StreamingBackpressureAtExactLimitAllowsWrite) {
    connection_harness harness;
    harness.conn->set_stream_backpressure_limit(2_B);
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    bool wrote = false;
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) { wrote = writer("ab"); };
    harness.conn->send_http_response(1, response, true);

    EXPECT_TRUE(wrote);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(data_bytes(frames, 1), 0u);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, RedirectStatusBoundaries) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;

    http_response response;
    response.status = static_cast<http_status>(300);
    response.redirect_url = "https://example.com/boundary";
    harness.conn->send_http_response(1, response, true);
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_boundary = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_boundary = field.value == "300";
        }
    }
    EXPECT_TRUE(saw_boundary);

    response.status = static_cast<http_status>(400);
    response.redirect_url = "https://example.com/client-error";
    harness.conn->send_http_response(3, response, true);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    fields.clear();
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_default = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_default = field.value == "302";
        }
    }
    EXPECT_TRUE(saw_default);
}

TEST(Http2ConnectionStandards, DefaultHeaderListLimitIsTightened) {
    EXPECT_EQ(http2_settings::defaults().max_header_list_size(), 64u * 1024u);
}

TEST(Http2ConnectionStandards, ConnectionBodyBudgetRejectsExcessAndReturnsCredit) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.conn->set_max_request_body_size(16_B);
    harness.conn->set_max_total_buffered_body_size(4_B);
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/budget"), false));
    harness.take_frames();
    harness.feed(make_data_frame(1, "abcd", false));
    auto frames = harness.take_frames();
    bool saw_stream_window_update = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::window_update && frame.payload.size() == 4 &&
            (endian::read_be32(frame.payload.data()) & 0x7FFFFFFF) == 4u) {
            saw_stream_window_update = true;
        }
    }
    EXPECT_TRUE(saw_stream_window_update);

    harness.feed(make_data_frame(1, "efgh", false));
    frames = harness.take_frames();
    bool saw_reset = false;
    bool saw_connection_credit = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream && frame.payload.size() == 4) {
            saw_reset = true;
            EXPECT_EQ(endian::read_be32(frame.payload.data()), static_cast<uint32_t>(http2_error::enhance_your_calm));
        }
        if (frame.type == http2_frame_type::window_update && frame.payload.size() == 4) {
            saw_connection_credit = true;
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_TRUE(saw_connection_credit);
}

TEST(Http2ConnectionStandards, MalformedSettingsLengthIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(5, http2_frame_type::settings, http2_flag::none, 0));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MalformedPingLengthIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(7, http2_frame_type::ping, http2_flag::none, 0));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MalformedGoawayLengthIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(7, http2_frame_type::goaway, http2_flag::none, 0));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MalformedRstStreamLengthIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(3, http2_frame_type::rst_stream, http2_flag::none, 1));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, PriorityOnStreamZeroIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(5, http2_frame_type::priority, http2_flag::none, 0));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ContinuationWithoutHeadersIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(http2_framer::encode_continuation_frame(http2_continuation_frame{1, {}, true}));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, WindowUpdateLengthIsValidated) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(3, http2_frame_type::window_update, http2_flag::none, 1));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::frame_size_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, FirstPeerFrameMustBeSettings) {
    connection_harness harness;
    harness.start();
    http2_ping_frame ping;
    ping.opaque_data = 1;
    harness.feed(concat(text_bytes(http2_client_preface), http2_framer::encode_ping_frame(ping)));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, UnknownFrameIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(raw_frame_bytes(0, static_cast<http2_frame_type>(0xFE), http2_flag::none, 0));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, GoawayWithDebugDataAndPeerFrameBounds) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http2_goaway_frame goaway;
    goaway.last_stream_id = 1;
    goaway.error_code = http2_error::no_error;
    goaway.debug_data = {byte_t{'o'}, byte_t{'k'}};
    harness.feed(http2_framer::encode_goaway_frame(goaway));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ZeroWindowUpdateStreamAndConnectionScopes) {
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed(make_window_update(1, 0_B));
        const auto frames = harness.take_frames();
        ASSERT_EQ(frames.size(), 1u);
        EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
        EXPECT_EQ(frames[0].stream_id, 1u);
        ASSERT_GE(frames[0].payload.size(), 4u);
        EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::protocol_error));
        EXPECT_FALSE(harness.conn->is_closed());
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed(make_window_update(0, 0_B));
        http2_error code = http2_error::no_error;
        uint32_t last_stream_id = 0;
        ASSERT_TRUE(find_goaway(harness.take_frames(), code, last_stream_id));
        EXPECT_EQ(code, http2_error::protocol_error);
        EXPECT_TRUE(harness.conn->is_closed());
    }
}

TEST(Http2ConnectionStandards, ValidPriorityFrameUpdatesTree) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    harness.feed(http2_framer::encode_priority_frame(1, http2_priority{0, 20, false}));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_TRUE(harness.conn->priority_tree().contains(1));
    EXPECT_EQ(harness.conn->priority_tree().weight(1), 20u);
    EXPECT_FALSE(harness.conn->is_closed());
}


TEST(Http2ConnectionStandards, TrailersPriorityUpdatesTree) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailing"), false));
    static_cast<void>(harness.take_frames());
    harness.feed(make_headers_frame(1, {{"x-trailer", "1"}}, true, true, http2_priority{0, 15, false}));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_TRUE(harness.conn->priority_tree().contains(1));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, WindowUpdateOverflowAndIdleStreamErrors) {
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        harness.feed(make_headers_frame(1, request_headers_2("POST", "/flow"), false));
        static_cast<void>(harness.take_frames());
        harness.feed(make_window_update(1, http2_max_window_size));
        const auto frames = harness.take_frames();
        ASSERT_EQ(frames.size(), 1u);
        EXPECT_EQ(frames[0].type, http2_frame_type::rst_stream);
        ASSERT_GE(frames[0].payload.size(), 4u);
        EXPECT_EQ(endian::read_be32(frames[0].payload.data()), static_cast<uint32_t>(http2_error::flow_control_error));
        EXPECT_FALSE(harness.conn->is_closed());
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed(make_window_update(0, http2_max_window_size));
        http2_error error = http2_error::no_error;
        uint32_t last_stream_id = 0;
        ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
        EXPECT_EQ(error, http2_error::flow_control_error);
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed_handshake();
        static_cast<void>(harness.take_frames());
        harness.feed(make_window_update(3, 1_B));
        http2_error error = http2_error::no_error;
        uint32_t last_stream_id = 0;
        ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
        EXPECT_EQ(error, http2_error::protocol_error);
    }
}

TEST(Http2ConnectionStandards, PeerPushPromiseIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());
    http2_push_promise_frame frame;
    frame.stream_id = 1;
    frame.promised_stream_id = 2;
    frame.header_block = {byte_t{0x82}};
    frame.end_headers = true;
    harness.feed(http2_framer::encode_push_promise_frame(frame));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
}

TEST(Http2ConnectionStandards, PushResourceRejectsClosedAndMissingStreams) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());
    EXPECT_FALSE(harness.conn->push_resource(0, "/x"));
    EXPECT_FALSE(harness.conn->push_resource(2, "/x"));
    EXPECT_FALSE(harness.conn->push_resource(3, "/x"));
    EXPECT_FALSE(harness.conn->push_resource(1, ""));
    EXPECT_FALSE(harness.conn->push_resource(1, "x"));
    harness.conn->start_graceful_shutdown(milliseconds(1000));
    EXPECT_FALSE(harness.conn->push_resource(1, "/x"));
}

TEST(Http2ConnectionStandards, PeerGoawayLastStreamIdOnlyMovesDown) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http2_goaway_frame first;
    first.last_stream_id = 1;
    first.error_code = http2_error::no_error;
    harness.feed(http2_framer::encode_goaway_frame(first));
    static_cast<void>(harness.take_frames());

    http2_goaway_frame second;
    second.last_stream_id = 0;
    second.error_code = http2_error::no_error;
    harness.feed(http2_framer::encode_goaway_frame(second));
    static_cast<void>(harness.take_frames());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, TrailersPriorityOverLimitIsRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/trailing-limit"), false));
    static_cast<void>(harness.take_frames());
    harness.conn->set_max_priority_nodes(0_B);
    harness.feed(make_headers_frame(1, {{"x-trailer", "1"}}, true, true, http2_priority{0, 15, false}));
    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::enhance_your_calm);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StartAfterStopDoesNotEmitPreface) {
    connection_harness harness;
    harness.conn->stop();
    EXPECT_TRUE(harness.conn->is_closed());

    harness.start();
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->push_resource(1, "/x"));
}

TEST(Http2ConnectionStandards, FirstPeerFrameSettingsAckRejected) {
    connection_harness harness;
    harness.start();
    static_cast<void>(harness.take_frames());

    http2_settings_frame ack;
    ack.ack = true;
    harness.feed(concat(text_bytes(http2_client_preface), http2_framer::encode_settings_frame(ack)));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, InterleavedContinuationOnDifferentStreamRejected) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers_2());
    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block.assign(block.begin(), block.begin() + 4);
    headers.end_headers = false;
    headers.end_stream = true;
    harness.feed(http2_framer::encode_headers_frame(headers));

    http2_continuation_frame continuation;
    continuation.stream_id = 3;
    continuation.header_block.assign(block.begin() + 4, block.end());
    continuation.end_headers = true;
    harness.feed(http2_framer::encode_continuation_frame(continuation));

    http2_error error = http2_error::no_error;
    uint32_t last_stream_id = 0;
    ASSERT_TRUE(find_goaway(harness.take_frames(), error, last_stream_id));
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, MultipleContinuationFramesCompleteHeaderBlock) {
    connection_harness harness;
    vector<hpack_header_field> received;
    harness.conn->set_stream_handler([&](uint32_t, const vector<hpack_header_field>& headers, const byte_t*, size_t,
                                         bool) { received = headers; });
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    const auto block = encode_headers_block(request_headers_2("GET", "/multi"));
    ASSERT_GT(block.size(), 10u);
    http2_headers_frame headers;
    headers.stream_id = 1;
    headers.header_block.assign(block.begin(), block.begin() + 4);
    headers.end_headers = false;
    headers.end_stream = true;
    harness.feed(http2_framer::encode_headers_frame(headers));

    http2_continuation_frame middle;
    middle.stream_id = 1;
    middle.header_block.assign(block.begin() + 4, block.begin() + 8);
    middle.end_headers = false;
    harness.feed(http2_framer::encode_continuation_frame(middle));
    EXPECT_TRUE(received.empty());

    http2_continuation_frame last;
    last.stream_id = 1;
    last.header_block.assign(block.begin() + 8, block.end());
    last.end_headers = true;
    harness.feed(http2_framer::encode_continuation_frame(last));

    ASSERT_FALSE(received.empty());
    bool saw_path = false;
    for (const auto& field: received) {
        if (field.name == ":path") {
            saw_path = field.value == "/multi";
        }
    }
    EXPECT_TRUE(saw_path);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ContentLengthExceededBySecondDataChunkResetsStream) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    auto headers = request_headers_2("POST", "/length");
    headers.push_back({"content-length", "2"});
    harness.feed(make_headers_frame(1, headers, false));
    harness.feed(make_data_frame(1, "ab", false));
    static_cast<void>(harness.take_frames());
    harness.feed(make_data_frame(1, "c", false));

    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::protocol_error);
        }
    }
    EXPECT_TRUE(reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StreamingDataHandlerResetWithDataReturnsConnectionCredit) {
    connection_harness harness;
    size_t calls = 0;
    harness.conn->set_data_handler(
            [&](const uint32_t stream_id, const byte_t*, const size_t, const bool) {
                ++calls;
                harness.conn->send_rst_stream(stream_id, http2_error::cancel);
            },
            false);
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/stream"), false));
    static_cast<void>(harness.take_frames());
    harness.feed(make_data_frame(1, "abc", false));

    EXPECT_EQ(calls, 1u);
    bool reset = false;
    bool connection_credit = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::cancel);
        }
        if (frame.type == http2_frame_type::window_update && frame.stream_id == 0 && frame.payload.size() == 4) {
            connection_credit = endian::read_be32(frame.payload.data()) == 3u;
        }
    }
    EXPECT_TRUE(reset);
    EXPECT_TRUE(connection_credit);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StreamingDataHandlerResetWithEmptyFrameSkipsCredit) {
    connection_harness harness;
    size_t calls = 0;
    harness.conn->set_data_handler(
            [&](const uint32_t stream_id, const byte_t*, const size_t, const bool) {
                ++calls;
                harness.conn->send_rst_stream(stream_id, http2_error::cancel);
            },
            false);
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/empty-stream"), false));
    static_cast<void>(harness.take_frames());
    harness.feed(make_data_frame(1, "", false));

    EXPECT_EQ(calls, 1u);
    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        EXPECT_NE(frame.type, http2_frame_type::window_update);
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1) {
            reset = true;
        }
    }
    EXPECT_TRUE(reset);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, StreamZeroResponseLeavesOutboundForGoaway) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(0, {{":status", "200"}}, "body", true);
    auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 0u);

    harness.conn->send_headers(0, {{":status", "200"}}, false);
    frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].stream_id, 0u);

    harness.feed(make_goaway(0));
    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, ConnectionErrorAfterClosedIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    static_cast<void>(harness.take_frames());

    harness.conn->set_data_handler(
            [&](const uint32_t, const byte_t*, const size_t, const bool) { harness.conn->stop(); }, false);
    byte_vector bytes = make_headers_frame(1, request_headers_2("POST", "/"), false);
    const auto data = make_data_frame(1, "x", false);
    bytes.insert(bytes.end(), data.begin(), data.end());
    const auto malformed =
            raw_frame_header(http2_max_frame_size.bytes() + 1, http2_frame_type::data, http2_flag::none, 1);
    bytes.insert(bytes.end(), malformed.begin(), malformed.end());
    harness.feed(bytes);

    EXPECT_TRUE(harness.conn->is_closed());
    EXPECT_TRUE(harness.take_frames().empty());
}

TEST(Http2ConnectionStandards, SendPushPromiseWithEmptyHeadersIsIgnored) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 2, {});

    EXPECT_TRUE(harness.take_frames().empty());
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 0u);
    EXPECT_FALSE(harness.conn->priority_tree().contains(2));
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, SendPushPromiseRejectedWhileDrainingOrClosed) {
    {
        connection_harness harness;
        harness.start();
        harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
        harness.feed(make_headers_frame(1, request_headers_2("POST", "/"), false));
        static_cast<void>(harness.take_frames());
        harness.conn->start_graceful_shutdown(milliseconds(5000));
        static_cast<void>(harness.take_frames());
        harness.conn->send_push_promise(1, 2, request_headers_2("/draining"));
        EXPECT_TRUE(harness.take_frames().empty());
        harness.conn->stop();
        harness.conn->send_push_promise(1, 2, request_headers_2("/closed"));
        EXPECT_TRUE(harness.take_frames().empty());
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
        harness.feed(make_headers_frame(1, request_headers_2(), true));
        static_cast<void>(harness.take_frames());
        harness.feed(make_goaway(0));
        static_cast<void>(harness.take_frames());
        harness.conn->send_push_promise(1, 2, request_headers_2("/goaway"));
        EXPECT_TRUE(harness.take_frames().empty());
        EXPECT_FALSE(harness.conn->is_closed());
    }
}

TEST(Http2ConnectionStandards, PushPromiseOutOfOrderStreamIdsUpdateLastPromised) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_push_promise(1, 4, request_headers_2("/four"));
    auto frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);

    harness.conn->send_push_promise(1, 2, request_headers_2("/two"));
    frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 4u);
    EXPECT_TRUE(harness.conn->priority_tree().contains(2));
    EXPECT_TRUE(harness.conn->priority_tree().contains(4));
}

TEST(Http2ConnectionStandards, PushResourceUsesDefaultSchemeAndAuthority) {
    {
        connection_harness harness;
        harness.start();
        harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
        harness.conn->send_response(1, {{":status", "200"}}, {}, false);
        static_cast<void>(harness.take_frames());
        ASSERT_TRUE(harness.conn->push_resource(1, "/default"));

        const auto frames = harness.take_frames();
        bool saw_promise = false;
        bool saw_scheme = false;
        bool saw_authority = false;
        for (const auto& frame: frames) {
            if (frame.type != http2_frame_type::push_promise || frame.payload.size() <= 4) {
                continue;
            }
            saw_promise = true;
            hpack_decoder decoder;
            vector<hpack_header_field> fields;
            hpack_error error = hpack_error::none;
            ASSERT_TRUE(decoder.decode(frame.payload.data() + 4, frame.payload.size() - 4, fields, error));
            for (const auto& field: fields) {
                if (field.name == ":scheme") {
                    saw_scheme = field.value == "https";
                } else if (field.name == ":authority") {
                    saw_authority = field.value == "localhost";
                }
            }
        }
        EXPECT_TRUE(saw_promise);
        EXPECT_TRUE(saw_scheme);
        EXPECT_TRUE(saw_authority);
    }
    {
        connection_harness harness;
        harness.start();
        harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
        harness.conn->handle_upgrade_request(1, {{":method", "GET"}, {":path", "/"}}, nullptr, 0, true);
        static_cast<void>(harness.take_frames());
        ASSERT_TRUE(harness.conn->push_resource(1, "/defaults"));

        const auto frames = harness.take_frames();
        bool saw_scheme = false;
        bool saw_authority = false;
        for (const auto& frame: frames) {
            if (frame.type != http2_frame_type::push_promise || frame.payload.size() <= 4) {
                continue;
            }
            hpack_decoder decoder;
            vector<hpack_header_field> fields;
            hpack_error error = hpack_error::none;
            ASSERT_TRUE(decoder.decode(frame.payload.data() + 4, frame.payload.size() - 4, fields, error));
            for (const auto& field: fields) {
                if (field.name == ":scheme") {
                    saw_scheme = field.value == "https";
                } else if (field.name == ":authority") {
                    saw_authority = field.value == "localhost";
                }
            }
        }
        EXPECT_TRUE(saw_scheme);
        EXPECT_TRUE(saw_authority);
    }
}

TEST(Http2ConnectionStandards, PushCallbackOnPushedStreamRejectsEvenParent) {
    http_router router;
    bool nested_push_result = true;
    bool nested_route_called = false;
    router.get("/index", [](http_request& request, http_response& response) {
        static_cast<void>(request.push("/asset"));
        response.status = http_status::ok;
        response.body = "index";
    });
    router.get("/asset", [&](http_request& request, http_response& response) {
        nested_push_result = request.push("/nested");
        response.status = http_status::ok;
        response.body = "asset";
    });
    router.get("/nested", [&](http_request&, http_response& response) {
        nested_route_called = true;
        response.status = http_status::ok;
        response.body = "nested";
    });

    connection_harness harness;
    harness.conn->set_router(&router);
    harness.start();
    harness.feed(handshake({{http2_settings_id::enable_push, 1}}));
    harness.feed(make_headers_frame(1, request_headers_2("GET", "/index"), true));

    vector<uint32_t> promised;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::push_promise && frame.payload.size() >= 4) {
            promised.push_back(endian::read_be32(frame.payload.data()));
        }
    }
    ASSERT_EQ(promised.size(), 1u);
    EXPECT_EQ(promised[0], 2u);
    EXPECT_FALSE(nested_push_result);
    EXPECT_FALSE(nested_route_called);
    EXPECT_EQ(harness.conn->last_promised_stream_id(), 2u);
}

TEST(Http2ConnectionStandards, StreamingResponseFiltersAllConnectionHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    http_response response;
    response.status = http_status::ok;
    response.headers["Content-Length"] = "5";
    response.headers["Transfer-Encoding"] = "chunked";
    response.headers["Connection"] = "close";
    response.headers["Keep-Alive"] = "timeout=5";
    response.headers["Proxy-Connection"] = "keep-alive";
    response.headers["Upgrade"] = "h2c";
    response.headers["X-Keep"] = "yes";
    response.stream_body = [](http_response::body_writer writer) { static_cast<void>(writer("chunk")); };
    harness.conn->send_http_response(1, response, true);

    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 3u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_keep = false;
    for (const auto& field: fields) {
        EXPECT_NE(field.name, "content-length");
        EXPECT_NE(field.name, "transfer-encoding");
        EXPECT_NE(field.name, "connection");
        EXPECT_NE(field.name, "keep-alive");
        EXPECT_NE(field.name, "proxy-connection");
        EXPECT_NE(field.name, "upgrade");
        if (field.name == "x-keep") {
            saw_keep = field.value == "yes";
        }
    }
    EXPECT_TRUE(saw_keep);
    EXPECT_EQ(frames[1].type, http2_frame_type::data);
    EXPECT_EQ(string(frames[1].payload.begin(), frames[1].payload.end()), "chunk");
    EXPECT_EQ(frames[2].type, http2_frame_type::data);
    EXPECT_TRUE(frames[2].payload.empty());
    EXPECT_NE(frames[2].flags & http2_flag::end_stream, http2_flag::none);
}

TEST(Http2ConnectionStandards, StreamingResponseWithNoBodyStatusSkipsProducer) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    size_t producer_calls = 0;
    http_response response;
    response.status = http_status::no_content;
    response.headers["X-Test"] = "1";
    response.body = "ignored";
    response.stream_body = [&](http_response::body_writer writer) {
        ++producer_calls;
        static_cast<void>(writer("ignored"));
    };
    harness.conn->send_http_response(1, response, true);

    EXPECT_EQ(producer_calls, 0u);
    const auto frames = harness.take_frames();
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_NE(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), fields, error));
    bool saw_status = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            saw_status = field.value == "204";
        }
    }
    EXPECT_TRUE(saw_status);
}

TEST(Http2ConnectionStandards, OutputSinkResetDuringStreamingHeaderFlushStopsProducer) {
    connection_harness harness;
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    size_t flushes = 0;
    bool producer_called = false;
    harness.conn->set_output_sink([&](const byte_t* data, const size_t len) {
        if (data != nullptr && len > 0) {
            harness.output.insert(harness.output.end(), data, data + len);
        }
        if (++flushes == 1) {
            harness.conn->send_rst_stream(1, http2_error::cancel);
        }
    });
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [&](http_response::body_writer writer) {
        producer_called = true;
        static_cast<void>(writer("x"));
    };
    harness.conn->send_http_response(1, response, true);

    EXPECT_FALSE(producer_called);
    EXPECT_FALSE(harness.conn->is_closed());
    http2_ping_frame ping;
    ping.opaque_data = 11;
    harness.feed(http2_framer::encode_ping_frame(ping));
    bool reset = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::rst_stream && frame.stream_id == 1 && frame.payload.size() >= 4) {
            reset = endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::cancel);
        }
    }
    EXPECT_TRUE(reset);
}

TEST(Http2ConnectionStandards, RouterSkippedForStreamingDataConsumer) {
    http_router router;
    bool router_called = false;
    router.post("/stream", [&](http_request&, http_response& response) {
        router_called = true;
        response.status = http_status::ok;
        response.body = "router";
    });

    connection_harness harness;
    string received;
    size_t trailer_calls = 0;
    size_t stream_calls = 0;
    harness.conn->set_router(&router);
    harness.conn->set_data_handler(
            [&](const uint32_t, const byte_t* data, const size_t len, const bool) {
                if (data != nullptr && len > 0) {
                    received.append(reinterpret_cast<const char*>(data), len);
                }
            },
            false);
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++stream_calls; });
    harness.conn->set_trailer_handler([&](const uint32_t, const vector<hpack_header_field>&) { ++trailer_calls; });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/stream"), false));
    harness.feed(make_data_frame(1, "abc", false));
    harness.feed(make_headers_frame(1, {{"x-done", "1"}}, true));

    EXPECT_FALSE(router_called);
    EXPECT_EQ(received, "abc");
    EXPECT_EQ(trailer_calls, 1u);
    EXPECT_EQ(stream_calls, 0u);
}

TEST(Http2ConnectionStandards, TrailerHandlerSkippedWhenNoTrailers) {
    connection_harness harness;
    size_t stream_calls = 0;
    size_t trailer_calls = 0;
    harness.conn->set_stream_handler(
            [&](uint32_t, const vector<hpack_header_field>&, const byte_t*, size_t, bool) { ++stream_calls; });
    harness.conn->set_trailer_handler([&](const uint32_t, const vector<hpack_header_field>&) { ++trailer_calls; });
    harness.start();
    harness.feed_handshake();
    harness.feed(make_headers_frame(1, request_headers_2(), true));

    EXPECT_EQ(stream_calls, 1u);
    EXPECT_EQ(trailer_calls, 0u);
}

TEST(Http2ConnectionStandards, EqualWeightStreamsScheduleInStreamIdOrder) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    harness.feed(make_headers_frame(3, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(1, {{":status", "200"}}, "aaaa", true);
    harness.conn->send_response(3, {{":status", "200"}}, "aaaa", true);
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings({{http2_settings_id::initial_window_size, 100}}));
    vector<uint32_t> data_order;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::data) {
            data_order.push_back(frame.stream_id);
            EXPECT_NE(frame.flags & http2_flag::end_stream, http2_flag::none);
        }
    }
    ASSERT_EQ(data_order.size(), 2u);
    EXPECT_EQ(data_order[0], 1u);
    EXPECT_EQ(data_order[1], 3u);
}

TEST(Http2ConnectionStandards, ParentZeroWindowDoesNotBlockChildOutput) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2("POST", "/parent"), false));
    harness.feed(make_headers_frame(3, request_headers_2("POST", "/child"), false, true, http2_priority{1, 15, false}));
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(1, {{":status", "200"}}, "parent", false);
    harness.conn->send_response(3, {{":status", "200"}}, "child", false);
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(3, 100_B));
    bool child_data = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::data) {
            EXPECT_EQ(frame.stream_id, 3u);
            child_data = true;
        }
    }
    EXPECT_TRUE(child_data);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2ConnectionStandards, TrailersWaitForQueuedDataBeforeHeaders) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.conn->send_headers(1, {{":status", "200"}}, false);
    harness.conn->send_data(1, "abc", false);
    harness.conn->send_trailers(1, {{"x-done", "1"}});
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings({{http2_settings_id::initial_window_size, 100}}));
    bool saw_data = false;
    bool saw_trailer = false;
    hpack_decoder decoder;
    vector<hpack_header_field> fields;
    hpack_error error = hpack_error::none;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::data) {
            saw_data = string(frame.payload.begin(), frame.payload.end()) == "abc";
            EXPECT_EQ(frame.flags & http2_flag::end_stream, http2_flag::none);
        } else if (frame.type == http2_frame_type::headers && frame.stream_id == 1) {
            fields.clear();
            ASSERT_TRUE(decoder.decode(frame.payload.data(), frame.payload.size(), fields, error));
            for (const auto& field: fields) {
                if (field.name == "x-done") {
                    saw_trailer = field.value == "1";
                    EXPECT_NE(frame.flags & http2_flag::end_stream, http2_flag::none);
                }
            }
        }
    }
    EXPECT_TRUE(saw_data);
    EXPECT_TRUE(saw_trailer);
}

TEST(Http2ConnectionStandards, QuotaZeroStillSchedulesSingleByte) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake({{http2_settings_id::initial_window_size, 0}}));
    harness.feed(make_headers_frame(1, request_headers_2(), true));
    harness.feed(make_headers_frame(3, request_headers_2(), true));
    harness.feed(make_headers_frame(5, request_headers_2(), true));
    static_cast<void>(harness.take_frames());

    harness.feed(make_window_update(1, 65534_B));
    static_cast<void>(harness.take_frames());
    const string big(65534, 'a');
    harness.conn->send_response(1, {{":status", "200"}}, big.view(), false);
    static_cast<void>(harness.take_frames());

    harness.conn->send_response(3, {{":status", "200"}}, "bb", true);
    harness.conn->send_response(5, {{":status", "200"}}, "cc", true);
    static_cast<void>(harness.take_frames());

    harness.feed(make_settings({{http2_settings_id::initial_window_size, 100}}));
    bool saw_single_byte = false;
    for (const auto& frame: harness.take_frames()) {
        if (frame.type == http2_frame_type::data) {
            EXPECT_EQ(frame.stream_id, 3u);
            EXPECT_EQ(frame.payload.size(), 1u);
            EXPECT_EQ(frame.payload[0], byte_t{'b'});
            saw_single_byte = true;
        }
    }
    EXPECT_TRUE(saw_single_byte);
    EXPECT_FALSE(harness.conn->is_closed());
}
