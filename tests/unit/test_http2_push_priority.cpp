#include <gtest/gtest.h>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/http/http_router.hpp>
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

    byte_vector raw_frame(const uint32_t length, const http2_frame_type type, const http2_flag flags,
                          const uint32_t stream_id) {
        byte_vector bytes(static_cast<size_t>(9) + length, byte_t{0});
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

    byte_vector make_priority_frame(const uint32_t stream_id, const http2_priority& priority) {
        return http2_framer::encode_priority_frame(stream_id, priority);
    }

    byte_vector make_window_update(const uint32_t stream_id, const byte_size increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http2_framer::encode_window_update_frame(frame);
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

    vector<hpack_header_field> response_headers() { return {{":status", "200"}, {"content-type", "text/plain"}}; }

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

    uint32_t first_data_stream(const vector<decoded_frame>& frames) {
        for (const auto& frame: frames) {
            if (frame.type == http2_frame_type::data) {
                return frame.stream_id;
            }
        }
        return 0;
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

} // namespace


TEST(Http2PriorityTree, DefaultsAndReparent) {
    http2_priority_tree tree;
    EXPECT_EQ(tree.size(), 0u);
    EXPECT_FALSE(tree.contains(0));
    EXPECT_EQ(tree.parent(1), 0u);
    EXPECT_EQ(tree.effective_weight(1), 16u);

    EXPECT_TRUE(tree.update(1, http2_priority{0, 15, false}));
    EXPECT_TRUE(tree.contains(1));
    EXPECT_EQ(tree.parent(1), 0u);
    EXPECT_EQ(tree.weight(1), 15u);
    EXPECT_EQ(tree.effective_weight(1), 16u);
    ASSERT_EQ(tree.children(0).size(), 1u);
    EXPECT_EQ(tree.children(0)[0], 1u);

    EXPECT_TRUE(tree.update(3, http2_priority{1, 99, false}));
    EXPECT_EQ(tree.parent(3), 1u);
    EXPECT_EQ(tree.weight(3), 99u);
    EXPECT_EQ(tree.effective_weight(3), 100u);
    ASSERT_EQ(tree.children(1).size(), 1u);
    EXPECT_EQ(tree.children(1)[0], 3u);

    EXPECT_TRUE(tree.update(3, http2_priority{0, 0, false}));
    EXPECT_EQ(tree.parent(3), 0u);
    EXPECT_EQ(tree.effective_weight(3), 1u);
}

TEST(Http2PriorityTree, ExclusiveDependencyMovesExistingChildren) {
    http2_priority_tree tree;
    tree.update(1, http2_priority{0, 15, false});
    tree.update(3, http2_priority{0, 15, false});

    EXPECT_TRUE(tree.update(5, http2_priority{0, 100, true}));

    const auto root_children = tree.children(0);
    ASSERT_EQ(root_children.size(), 1u);
    EXPECT_EQ(root_children[0], 5u);
    EXPECT_EQ(tree.parent(1), 5u);
    EXPECT_EQ(tree.parent(3), 5u);
    const auto children = tree.children(5);
    ASSERT_EQ(children.size(), 2u);
    EXPECT_EQ(children[0], 1u);
    EXPECT_EQ(children[1], 3u);
}

TEST(Http2PriorityTree, DependencyCycleMovesDependencyToFormerParent) {
    http2_priority_tree tree;
    tree.update(1, http2_priority{0, 15, false});
    tree.update(3, http2_priority{1, 15, false});
    tree.update(5, http2_priority{3, 15, false});

    EXPECT_TRUE(tree.update(1, http2_priority{5, 15, false}));

    EXPECT_EQ(tree.parent(5), 0u);
    EXPECT_EQ(tree.parent(1), 5u);
    EXPECT_EQ(tree.parent(3), 1u);
    EXPECT_TRUE(tree.is_descendant(1, 5));
    EXPECT_FALSE(tree.is_descendant(5, 1));
    const auto root_children = tree.children(0);
    ASSERT_EQ(root_children.size(), 1u);
    EXPECT_EQ(root_children[0], 5u);
}

TEST(Http2PriorityTree, RemoveReparentsChildren) {
    http2_priority_tree tree;
    tree.update(1, http2_priority{0, 15, false});
    tree.update(3, http2_priority{1, 15, false});
    tree.update(5, http2_priority{1, 15, false});
    tree.update(7, http2_priority{3, 15, false});

    EXPECT_TRUE(tree.remove(1));

    EXPECT_FALSE(tree.contains(1));
    EXPECT_EQ(tree.parent(3), 0u);
    EXPECT_EQ(tree.parent(5), 0u);
    EXPECT_EQ(tree.parent(7), 3u);
    const auto root_children = tree.children(0);
    ASSERT_EQ(root_children.size(), 2u);
}

TEST(Http2PriorityTree, IdleDependencyCreatesPlaceholder) {
    http2_priority_tree tree;
    EXPECT_TRUE(tree.update(7, http2_priority{9, 42, false}));

    EXPECT_TRUE(tree.contains(7));
    EXPECT_TRUE(tree.contains(9));
    EXPECT_EQ(tree.parent(7), 9u);
    EXPECT_EQ(tree.parent(9), 0u);
    EXPECT_EQ(tree.weight(7), 42u);
}

TEST(Http2PriorityTree, PriorityOrderSortsSiblingsByWeight) {
    http2_priority_tree tree;
    tree.update(1, http2_priority{0, 15, false});
    tree.update(3, http2_priority{0, 200, false});
    tree.update(5, http2_priority{1, 15, false});

    const auto order = tree.priority_order();
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 3u);
    EXPECT_EQ(order[1], 1u);
    EXPECT_EQ(order[2], 5u);
}

TEST(Http2PriorityFrame, EncodeCarriesExclusiveBitAndWeight) {
    const auto bytes = http2_framer::encode_priority_frame(3, http2_priority{1, 200, true});
    ASSERT_EQ(bytes.size(), 14u);
    EXPECT_EQ(bytes[3], static_cast<byte_t>(http2_frame_type::priority));
    EXPECT_EQ(bytes[4], static_cast<byte_t>(http2_flag::none));
    EXPECT_EQ(read_be32(bytes, 5), 3u);
    EXPECT_EQ(read_be32(bytes, 9), 0x80000001u);
    EXPECT_EQ(bytes[13], 200u);
}

TEST(Http2PriorityConnection, HeadersPriorityUpdatesTree) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.take_frames();

    harness.feed(make_headers_frame(1, request_headers(), true, true, http2_priority{3, 100, true}));

    EXPECT_TRUE(harness.conn->priority_tree().contains(1));
    EXPECT_TRUE(harness.conn->priority_tree().contains(3));
    EXPECT_EQ(harness.conn->priority_tree().parent(1), 3u);
    EXPECT_EQ(harness.conn->priority_tree().effective_weight(1), 101u);
}

TEST(Http2PriorityConnection, PriorityFrameUpdatesSchedulingTree) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.feed(make_headers_frame(3, request_headers(), true));
    harness.take_frames();

    harness.feed(make_priority_frame(3, http2_priority{1, 255, false}));

    EXPECT_EQ(harness.conn->priority_tree().parent(3), 1u);
    EXPECT_EQ(harness.conn->priority_tree().effective_weight(3), 256u);
}

TEST(Http2PriorityConnection, IdlePrioritySurvivesHeadersWithoutPriority) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.take_frames();

    harness.feed(make_priority_frame(3, http2_priority{0, 200, false}));
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.feed(make_headers_frame(3, request_headers(), true));

    EXPECT_EQ(harness.conn->priority_tree().effective_weight(3), 201u);
    EXPECT_EQ(harness.conn->priority_tree().parent(3), 0u);
}

TEST(Http2PriorityConnection, PriorityOnStreamZeroIsConnectionError) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.take_frames();

    harness.feed(raw_frame(5, http2_frame_type::priority, http2_flag::none, 0));

    const auto frames = harness.take_frames();
    bool saw_goaway = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::goaway) {
            saw_goaway = true;
            EXPECT_EQ(read_be32(frame.payload, 4), static_cast<uint32_t>(http2_error::protocol_error));
        }
    }
    EXPECT_TRUE(saw_goaway);
}

TEST(Http2PriorityScheduling, WeightedSharesFavorHigherWeightStream) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.feed(make_headers_frame(3, request_headers(), true));
    harness.feed(make_priority_frame(1, http2_priority{0, 0, false}));
    harness.feed(make_priority_frame(3, http2_priority{0, 255, false}));
    harness.take_frames();

    const string body_a(70000, 'a');
    const string body_b(70000, 'b');
    harness.conn->send_response(1, response_headers(), body_a.view(), true);
    harness.take_frames();
    harness.conn->send_response(3, response_headers(), body_b.view(), true);
    harness.take_frames();

    byte_vector updates = make_window_update(1, 65535_B);
    updates = concat(updates, make_window_update(3, 65535_B));
    updates = concat(updates, make_window_update(0, 65535_B));
    harness.feed(updates);

    const auto frames = harness.take_frames();
    const size_t low_weight_bytes = data_bytes(frames, 1);
    const size_t high_weight_bytes = data_bytes(frames, 3);
    EXPECT_EQ(first_data_stream(frames), 3u);
    EXPECT_GT(high_weight_bytes, low_weight_bytes * 10);
    EXPECT_GT(high_weight_bytes, 60000u);
    EXPECT_LT(low_weight_bytes, 1000u);
}

TEST(Http2PriorityScheduling, PendingParentRunsBeforeDependentStream) {
    connection_harness harness;
    harness.start();
    harness.feed(handshake());
    harness.feed(make_headers_frame(1, request_headers(), true));
    harness.feed(make_headers_frame(3, request_headers(), true));
    harness.feed(make_priority_frame(3, http2_priority{1, 255, false}));
    harness.take_frames();

    const string body_a(70000, 'a');
    const string body_b(70000, 'b');
    harness.conn->send_response(1, response_headers(), body_a.view(), true);
    harness.take_frames();
    harness.conn->send_response(3, response_headers(), body_b.view(), true);
    harness.take_frames();

    byte_vector updates = make_window_update(1, 65535_B);
    updates = concat(updates, make_window_update(3, 65535_B));
    updates = concat(updates, make_window_update(0, 65535_B));
    harness.feed(updates);

    const auto frames = harness.take_frames();
    EXPECT_EQ(first_data_stream(frames), 1u);
    EXPECT_EQ(data_bytes(frames, 1), 4465u);
    EXPECT_GT(data_bytes(frames, 3), 0u);
}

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
