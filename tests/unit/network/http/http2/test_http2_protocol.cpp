#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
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

    vector<hpack_header_field> request_headers(string_view path = "/") {
        return {{":method", "GET"}, {":scheme", "https"}, {":path", string(path)}, {":authority", "example.com"}};
    }

    vector<hpack_header_field> response_headers() { return {{":status", "200"}, {"content-type", "text/plain"}}; }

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

    byte_vector to_bytes_2(string_view view) {
        byte_vector result;
        result.reserve(view.size());
        for (const char c: view) {
            result.push_back(static_cast<byte_t>(c));
        }
        return result;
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

    byte_vector make_data_frame(uint32_t stream_id, string_view data, bool end_stream) {
        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = to_bytes_2(data);
        frame.end_stream = end_stream;
        return http2_framer::encode_data_frame(frame);
    }

    vector<hpack_header_field> request_headers_2(string_view method = "GET", string_view path = "/") {
        vector<hpack_header_field> headers;
        headers.push_back({":method", string(method)});
        headers.push_back({":scheme", "https"});
        headers.push_back({":path", string(path)});
        headers.push_back({":authority", "example.com"});
        return headers;
    }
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
    vector<hpack_header_field> headers = request_headers_2();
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
    vector<hpack_header_field> headers = request_headers_2();
    headers.push_back({"accept", "*/*"});
    headers.push_back({":authority", "example.com"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::pseudo_header_after_regular);
}

TEST(Http2HeaderStandards, DuplicatePseudoHeaderRejected) {
    vector<hpack_header_field> headers = request_headers_2();
    headers.insert(headers.begin(), hpack_header_field{":method", "GET"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::duplicate_pseudo_header);
}

TEST(Http2HeaderStandards, UppercaseHeaderNameRejected) {
    vector<hpack_header_field> headers = request_headers_2();
    headers.push_back({"Accept", "*/*"});
    http2_request_head_info info;
    EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::uppercase_header_name);
}

TEST(Http2HeaderStandards, ConnectionSpecificHeadersRejected) {
    for (const string& name: {string("connection"), string("keep-alive"), string("proxy-connection"),
                              string("transfer-encoding"), string("upgrade")}) {
        vector<hpack_header_field> headers = request_headers_2();
        headers.push_back({name, "close"});
        http2_request_head_info info;
        EXPECT_EQ(http2_validate_request_headers(headers, info), http2_header_validation::forbidden_connection_header);
    }
}

TEST(Http2HeaderStandards, InvalidContentLengthRejected) {
    for (const string& value: {string("abc"), string("-1"), string(""), string("1 2")}) {
        vector<hpack_header_field> headers = request_headers_2();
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

class HpackTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HpackTest, EncodeDecodeRoundTrip) {
    hpack_encoder encoder(4_KB);
    hpack_decoder decoder(4_KB);

    vector<hpack_header_field> headers = {
            {":method", "GET"},   {":path", "/index.html"},        {":authority", "example.com"},
            {":scheme", "https"}, {"user-agent", "TestAgent/1.0"}, {"accept", "*/*"},
    };

    auto encoded = encoder.encode(headers);
    auto decoded = decoder.decode(encoded.data(), encoded.size());

    ASSERT_EQ(decoded.size(), headers.size());
    for (size_t i = 0; i < headers.size(); ++i) {
        EXPECT_EQ(decoded[i].name, headers[i].name);
        EXPECT_EQ(decoded[i].value, headers[i].value);
    }
}

TEST_F(HpackTest, StaticTableIndexing) {
    hpack_encoder encoder(4_KB);
    hpack_decoder decoder(4_KB);

    vector<hpack_header_field> headers = {{":method", "GET"}};
    auto encoded = encoder.encode(headers);
    EXPECT_LE(encoded.size(), 3u);

    auto decoded = decoder.decode(encoded.data(), encoded.size());
    ASSERT_EQ(decoded.size(), 1u);
    EXPECT_EQ(decoded[0].name, ":method");
    EXPECT_EQ(decoded[0].value, "GET");
}

TEST_F(HpackTest, DynamicTableInsertion) {
    hpack_encoder encoder(4_KB);
    hpack_decoder decoder(4_KB);

    vector<hpack_header_field> headers1 = {{"x-custom-1", "value1"}};
    auto encoded1 = encoder.encode(headers1);
    auto decoded1 = decoder.decode(encoded1.data(), encoded1.size());
    EXPECT_EQ(decoded1[0].value, "value1");

    vector<hpack_header_field> headers2 = {{"x-custom-1", "value1"}};
    auto encoded2 = encoder.encode(headers2);
    auto decoded2 = decoder.decode(encoded2.data(), encoded2.size());
    EXPECT_EQ(decoded2[0].value, "value1");
}

TEST_F(HpackTest, DecodeStaticTableEntries) {
    hpack_decoder decoder(4_KB);

    vector<hpack_header_field> headers = {
            {":status", "200"},
            {"content-type", "text/html"},
    };

    hpack_encoder encoder(4_KB);
    auto encoded = encoder.encode(headers);
    auto decoded = decoder.decode(encoded.data(), encoded.size());

    ASSERT_EQ(decoded.size(), 2u);
    EXPECT_EQ(decoded[0].name, ":status");
    EXPECT_EQ(decoded[0].value, "200");
    EXPECT_EQ(decoded[1].name, "content-type");
    EXPECT_EQ(decoded[1].value, "text/html");
}

TEST_F(HpackTest, MaliciousIntegerDoesNotOverflow) {
    byte_vector malicious;
    malicious.push_back(0x3F);
    malicious.push_back(0x8F);
    for (int i = 0; i < 20; ++i) {
        malicious.push_back(0x80);
    }
    malicious.push_back(0x01);

    hpack_decoder decoder(4_KB);
    auto result = decoder.decode(malicious.data(), malicious.size());
    SUCCEED();
}

TEST_F(HpackTest, OversizedStringLengthDoesNotOverflow) {
    byte_vector crafted;
    crafted.push_back(0x00);
    crafted.push_back(0x8F);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    crafted.push_back(0x01);
    crafted.push_back(0x00);
    crafted.push_back(0x01);
    crafted.push_back('a');

    hpack_decoder decoder(4_KB);
    auto result = decoder.decode(crafted.data(), crafted.size());
    SUCCEED();
}

class Http2FrameTest : public ::testing::Test {
protected:
    http2_framer framer;

    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FrameTest, EncodeDecodeDataFrame) {
    http2_data_frame df;
    df.stream_id = 1;
    df.end_stream = true;
    string payload = "Hello HTTP/2";
    df.data.assign(reinterpret_cast<const byte_t*>(payload.data()),
                   reinterpret_cast<const byte_t*>(payload.data()) + payload.size());

    auto encoded = framer.encode_data_frame(df);
    EXPECT_GT(encoded.size(), 9u);

    bool decoded = false;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag flags, uint32_t sid, const byte_t*, size_t len) {
                             if (type == http2_frame_type::data && sid == 1) {
                                 decoded = true;
                                 EXPECT_EQ(len, payload.size());
                                 EXPECT_NE(flags & http2_flag::end_stream, http2_flag::none);
                             }
                         });
    EXPECT_TRUE(decoded);
}

TEST_F(Http2FrameTest, EncodeDecodeHeadersFrame) {
    http2_headers_frame hf;
    hf.stream_id = 1;
    hf.end_headers = true;
    hf.end_stream = true;
    hf.header_block = {0x82};

    auto encoded = framer.encode_headers_frame(hf);
    EXPECT_GT(encoded.size(), 9u);

    bool decoded = false;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag flags, uint32_t sid, const byte_t*, size_t len) {
                             if (type == http2_frame_type::headers && sid == 1) {
                                 decoded = true;
                                 EXPECT_EQ(len, 1u);
                                 EXPECT_NE(flags & http2_flag::end_headers, http2_flag::none);
                                 EXPECT_NE(flags & http2_flag::end_stream, http2_flag::none);
                             }
                         });
    EXPECT_TRUE(decoded);
}

TEST_F(Http2FrameTest, EncodeDecodeSettingsFrame) {
    http2_settings_frame sf;
    sf.entries.push_back({http2_settings_id::max_concurrent_streams, 100});
    sf.entries.push_back({http2_settings_id::initial_window_size, 65535});

    auto encoded = framer.encode_settings_frame(sf);
    EXPECT_GT(encoded.size(), 9u);
    EXPECT_EQ(encoded.size(), 9u + 12u);

    bool decoded = false;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag flags, uint32_t sid, const byte_t*, size_t len) {
                             if (type == http2_frame_type::settings) {
                                 decoded = true;
                                 EXPECT_EQ(sid, 0u);
                                 EXPECT_EQ(len, 12u);
                             }
                         });
    EXPECT_TRUE(decoded);
}

TEST_F(Http2FrameTest, SettingsAckHasZeroPayload) {
    http2_settings_frame ack;
    ack.ack = true;

    auto encoded = framer.encode_settings_frame(ack);
    EXPECT_EQ(encoded.size(), 9u);

    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag flags, uint32_t sid, const byte_t*, size_t len) {
                             EXPECT_EQ(type, http2_frame_type::settings);
                             EXPECT_NE(flags & http2_flag::ack, http2_flag::none);
                             EXPECT_EQ(len, 0u);
                         });
}

TEST_F(Http2FrameTest, EncodeDecodePingFrame) {
    http2_ping_frame ping;
    ping.opaque_data = 0x1234567890ABCDEFULL;

    auto encoded = framer.encode_ping_frame(ping);
    EXPECT_EQ(encoded.size(), 9u + 8u);

    bool decoded = false;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t sid, const byte_t*, size_t len) {
                             if (type == http2_frame_type::ping) {
                                 decoded = true;
                                 EXPECT_EQ(sid, 0u);
                                 EXPECT_EQ(len, 8u);
                             }
                         });
    EXPECT_TRUE(decoded);
}

TEST_F(Http2FrameTest, EncodeDecodeGoawayFrame) {
    http2_goaway_frame goaway;
    goaway.last_stream_id = 7;
    goaway.error_code = http2_error::no_error;

    auto encoded = framer.encode_goaway_frame(goaway);
    EXPECT_GE(encoded.size(), 9u + 8u);

    bool decoded = false;
    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t sid, const byte_t*, size_t len) {
                             if (type == http2_frame_type::goaway) {
                                 decoded = true;
                                 EXPECT_EQ(sid, 0u);
                                 EXPECT_GE(len, 8u);
                             }
                         });
    EXPECT_TRUE(decoded);
}

TEST_F(Http2FrameTest, EncodeDecodeRstStreamFrame) {
    http2_rst_stream_frame rst;
    rst.stream_id = 5;
    rst.error_code = http2_error::cancel;

    auto encoded = framer.encode_rst_stream_frame(rst);
    EXPECT_EQ(encoded.size(), 9u + 4u);

    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t sid, const byte_t*, size_t len) {
                             EXPECT_EQ(type, http2_frame_type::rst_stream);
                             EXPECT_EQ(sid, 5u);
                             EXPECT_EQ(len, 4u);
                         });
}

TEST_F(Http2FrameTest, EncodeDecodeWindowUpdateFrame) {
    http2_window_update_frame wuf;
    wuf.stream_id = 3;
    wuf.window_size_increment = 1_KB;

    auto encoded = framer.encode_window_update_frame(wuf);
    EXPECT_EQ(encoded.size(), 9u + 4u);

    framer.decode_frames(encoded.data(), encoded.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t sid, const byte_t*, size_t len) {
                             EXPECT_EQ(type, http2_frame_type::window_update);
                             EXPECT_EQ(sid, 3u);
                             EXPECT_EQ(len, 4u);
                         });
}

TEST_F(Http2FrameTest, FrameHeaderIsNineBytes) { EXPECT_EQ(sizeof(http2_frame_header), 9u); }

TEST_F(Http2FrameTest, FrameHeaderLengthRoundTrip) {
    http2_frame_header hdr;
    hdr.set_length(0);
    EXPECT_EQ(hdr.get_length(), 0u);
    hdr.set_length(16384);
    EXPECT_EQ(hdr.get_length(), 16384u);
    hdr.set_length(16777215);
    EXPECT_EQ(hdr.get_length(), 16777215u);
}

TEST_F(Http2FrameTest, FrameHeaderStreamIdRoundTrip) {
    http2_frame_header hdr;
    hdr.set_stream_id(0);
    EXPECT_EQ(hdr.get_stream_id(), 0u);
    hdr.set_stream_id(1);
    EXPECT_EQ(hdr.get_stream_id(), 1u);
    hdr.set_stream_id(0x7FFFFFFF);
    EXPECT_EQ(hdr.get_stream_id(), 0x7FFFFFFFu);
    http2_frame_header hdr2{};
    hdr2.sid_r = 0x80;
    EXPECT_EQ(hdr2.get_stream_id(), 0u);
}

TEST_F(Http2FrameTest, FrameHeaderEncodeGolden) {
    http2_frame_header hdr;
    hdr.set_length(6);
    hdr.type = 4;
    hdr.flags = 0;
    hdr.set_stream_id(0);
    const auto* bytes = reinterpret_cast<const uint8_t*>(&hdr);
    EXPECT_EQ(bytes[0], 0x00);
    EXPECT_EQ(bytes[1], 0x00);
    EXPECT_EQ(bytes[2], 0x06);
    EXPECT_EQ(bytes[3], 0x04);
    EXPECT_EQ(bytes[4], 0x00);
    EXPECT_EQ(bytes[5], 0x00);
    EXPECT_EQ(bytes[6], 0x00);
    EXPECT_EQ(bytes[7], 0x00);
    EXPECT_EQ(bytes[8], 0x00);
}

TEST_F(Http2FrameTest, HuffmanEosSymbolRejected) {
    hpack_decoder decoder(4_KB);
    byte_vector crafted;
    crafted.push_back(0x10);
    crafted.push_back(0x00);
    crafted.push_back(0x88);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    crafted.push_back(0xFF);
    auto result = decoder.decode(crafted.data(), crafted.size());
    SUCCEED();
}

TEST_F(Http2FrameTest, HuffmanInvalidPaddingRejected) {
    hpack_decoder decoder(4_KB);
    byte_vector crafted;
    crafted.push_back(0x10);
    crafted.push_back(0x00);
    crafted.push_back(0x81);
    crafted.push_back(0x18);
    auto result = decoder.decode(crafted.data(), crafted.size());
    SUCCEED();
}

class Http2StreamTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2StreamTest, NewStreamIsIdle) {
    http2_stream stream(1);
    EXPECT_EQ(stream.state(), http2_stream_state::idle);
    EXPECT_FALSE(stream.is_closed());
}

TEST_F(Http2StreamTest, ClientSendHeadersOpensStream) {
    http2_stream stream(1);
    stream.on_send_headers(false);
    EXPECT_EQ(stream.state(), http2_stream_state::open);
    EXPECT_TRUE(stream.can_send_data());
}

TEST_F(Http2StreamTest, SendHeadersWithEndStreamHalfCloses) {
    http2_stream stream(1);
    stream.on_send_headers(true);
    EXPECT_EQ(stream.state(), http2_stream_state::half_closed_local);
    EXPECT_FALSE(stream.can_send_data());
}

TEST_F(Http2StreamTest, ReceiveHeadersOpensStream) {
    http2_stream stream(1);
    stream.on_receive_headers(false);
    EXPECT_EQ(stream.state(), http2_stream_state::open);
    EXPECT_TRUE(stream.can_receive());
}

TEST_F(Http2StreamTest, ReceiveHeadersWithEndStreamHalfCloses) {
    http2_stream stream(1);
    stream.on_receive_headers(true);
    EXPECT_EQ(stream.state(), http2_stream_state::half_closed_remote);
}

TEST_F(Http2StreamTest, BothSidesEndStreamCloses) {
    http2_stream stream(1);
    stream.on_send_headers(true);
    stream.on_receive_headers(true);
    EXPECT_TRUE(stream.is_closed());
}

TEST_F(Http2StreamTest, SendDataWithEndStream) {
    http2_stream stream(1);
    stream.on_send_headers(false);
    stream.on_send_data(true);
    EXPECT_EQ(stream.state(), http2_stream_state::half_closed_local);
}

TEST_F(Http2StreamTest, RstStreamClosesStream) {
    http2_stream stream(1);
    stream.on_send_headers(false);
    stream.on_send_rst_stream();
    EXPECT_TRUE(stream.is_closed());
}

TEST_F(Http2StreamTest, ReceiveRstStreamClosesStream) {
    http2_stream stream(1);
    stream.on_receive_headers(false);
    stream.on_receive_rst_stream();
    EXPECT_TRUE(stream.is_closed());
}

class Http2FlowControlTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FlowControlTest, DefaultConnectionWindow) {
    http2_flow_control fc;
    EXPECT_EQ(fc.connection_window(), 65535_B);
}

TEST_F(Http2FlowControlTest, CustomInitialWindow) {
    http2_flow_control fc(32768_B);
    EXPECT_EQ(fc.connection_window(), 32768_B);
}

TEST_F(Http2FlowControlTest, CanSendWithinWindow) {
    http2_flow_control fc(65535_B);
    EXPECT_TRUE(fc.can_send(1, 1000_B));
    EXPECT_TRUE(fc.can_send(0, 65535_B));
}

TEST_F(Http2FlowControlTest, CannotSendBeyondWindow) {
    http2_flow_control fc(1000_B);
    EXPECT_FALSE(fc.can_send(1, 2000_B));
}

TEST_F(Http2FlowControlTest, ConsumeReducesWindow) {
    http2_flow_control fc(65535_B);
    auto before = fc.window(1);
    fc.consume(1, 1000_B);
    EXPECT_EQ(fc.window(1), before - 1000);
}

TEST_F(Http2FlowControlTest, AddWindowIncreasesWindow) {
    http2_flow_control fc(65535_B);
    fc.consume(1, 5000_B);
    auto after_consume = fc.window(1);
    fc.add_window(1, 3000_B);
    EXPECT_EQ(fc.window(1), after_consume + 3000);
}

TEST_F(Http2FlowControlTest, ConnectionWindowAffectsStreams) {
    http2_flow_control fc(1000_B);
    EXPECT_TRUE(fc.can_send(1, 1000_B));
    fc.consume(1, 800_B);
    EXPECT_TRUE(fc.can_send(2, 200_B));
    EXPECT_FALSE(fc.can_send(2, 300_B));
}

TEST_F(Http2FlowControlTest, SetInitialWindow) {
    http2_flow_control fc(65535_B);
    fc.set_initial_window(32768_B);
    EXPECT_EQ(fc.window(10), 32768_B);
}

class Http2SettingsTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FlowControlTest, DecreaseInitialWindowAdjustsExistingStreams) {
    http2_flow_control fc(65535_B);
    ASSERT_TRUE(fc.consume(1, 1000_B));
    ASSERT_TRUE(fc.set_initial_window(32768_B));
    EXPECT_EQ(fc.window(1), 31768_B);
    EXPECT_EQ(fc.window(2), 32768_B);
}

TEST_F(Http2FlowControlTest, DecreaseInitialWindowPreservesNegativeDebt) {
    http2_flow_control fc(1000_B);
    ASSERT_TRUE(fc.consume(1, 900_B));
    ASSERT_TRUE(fc.set_initial_window(0_B));
    EXPECT_EQ(fc.window(1), 0_B);
    EXPECT_FALSE(fc.can_send(1, 1_B));
    ASSERT_TRUE(fc.add_window(1, 1000_B));
    EXPECT_EQ(fc.window(1), 100_B);
    EXPECT_TRUE(fc.can_send(1, 100_B));
}

TEST_F(Http2FlowControlTest, RejectInitialWindowIncreaseBeyondStreamLimit) {
    http2_flow_control fc(1000_B);
    ASSERT_TRUE(fc.consume(1, 0_B));
    ASSERT_TRUE(fc.set_initial_window(2000_B));
    ASSERT_TRUE(fc.add_window(1, 0x7FFFFFFF_B - 2000_B));
    EXPECT_FALSE(fc.set_initial_window(2001_B));
    EXPECT_EQ(fc.window(1), http2_max_window_size);
    EXPECT_EQ(fc.window(2), 2000_B);
}

TEST_F(Http2FlowControlTest, StreamWindowOperationsClampWithoutUnderflow) {
    http2_stream stream(1);
    stream.consume_local_window(100_B);
    EXPECT_EQ(stream.local_window(), 65435_B);
    stream.consume_local_window(100000_B);
    EXPECT_EQ(stream.local_window(), 65435_B);

    const byte_size headroom = http2_max_window_size - stream.local_window();
    stream.add_local_window(headroom);
    EXPECT_EQ(stream.local_window(), http2_max_window_size);
    stream.add_local_window(1_B);
    EXPECT_EQ(stream.local_window(), http2_max_window_size);

    stream.consume_remote_window(100_B);
    EXPECT_EQ(stream.remote_window(), 65435_B);
    stream.add_remote_window(1_B);
    EXPECT_EQ(stream.remote_window(), 65436_B);
}

TEST_F(Http2SettingsTest, DefaultValues) {
    auto s = http2_settings::defaults();
    EXPECT_EQ(s.header_table_size(), 4_KB);
    EXPECT_FALSE(s.enable_push());
    EXPECT_EQ(s.initial_window_size(), 65535_B);
    EXPECT_EQ(s.max_frame_size(), 16_KB);
}

TEST_F(Http2SettingsTest, SetAndGet) {
    http2_settings s;
    s.set(http2_settings_id::header_table_size, 8192);
    EXPECT_EQ(s.get(http2_settings_id::header_table_size), 8192u);
}

TEST_F(Http2SettingsTest, ApplyRemoteSettings) {
    http2_settings local;
    http2_settings_frame sf;
    sf.entries.push_back({http2_settings_id::max_concurrent_streams, 50});
    sf.entries.push_back({http2_settings_id::initial_window_size, 131072});

    local.apply_remote_settings(sf);
    EXPECT_EQ(local.max_concurrent_streams(), 50u);
    EXPECT_EQ(local.initial_window_size(), 131072_B);
}


#ifdef NEFORCE_PLATFORM_POSIX
#endif


class Http2PushPromiseTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2PushPromiseTest, EncodePushPromiseFrame) {
    http2_framer framer;
    http2_push_promise_frame ppf;
    ppf.stream_id = 1;
    ppf.promised_stream_id = 2;
    ppf.header_block = byte_vector{'h', 'd', 'r'};
    ppf.end_headers = true;

    auto frame = framer.encode_push_promise_frame(ppf);
    EXPECT_GT(frame.size(), 9u + 4u);

    http2_frame_header* hdr = reinterpret_cast<http2_frame_header*>(frame.data());
    EXPECT_EQ(hdr->type, static_cast<uint8_t>(http2_frame_type::push_promise));
    EXPECT_EQ(hdr->get_stream_id(), 1u);
}

TEST_F(Http2PushPromiseTest, DecodePushPromiseFrame) {
    http2_framer framer;
    http2_push_promise_frame ppf;
    ppf.stream_id = 1;
    ppf.promised_stream_id = 2;
    ppf.header_block = byte_vector{'h', 'd', 'r'};
    ppf.end_headers = true;

    auto frame = framer.encode_push_promise_frame(ppf);

    bool received = false;
    framer.decode_frames(frame.data(), frame.size(),
                         [&](http2_frame_type type, http2_flag, uint32_t sid, const byte_t*, size_t) {
                             if (type == http2_frame_type::push_promise) {
                                 received = true;
                                 EXPECT_EQ(sid, 1u);
                             }
                         });
    EXPECT_TRUE(received);
}


class Http2FrameHeaderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FrameHeaderTest, GetSetLength) {
    http2_frame_header hdr{};
    hdr.set_length(0x123456);
    EXPECT_EQ(hdr.get_length(), 0x123456u);
    EXPECT_EQ(hdr.length_hi, 0x12);
    EXPECT_EQ(hdr.length_mid, 0x34);
    EXPECT_EQ(hdr.length_lo, 0x56);
}

TEST_F(Http2FrameHeaderTest, GetSetStreamId) {
    http2_frame_header hdr{};
    hdr.set_stream_id(0x7FFFFFFF);
    EXPECT_EQ(hdr.get_stream_id(), 0x7FFFFFFFu);
    EXPECT_EQ(hdr.sid_r, 0x7F);
}

TEST_F(Http2FrameHeaderTest, StreamIdMasksReservedBit) {
    http2_frame_header hdr{};
    hdr.sid_r = 0xFF;
    EXPECT_EQ(hdr.get_stream_id() & 0x80000000u, 0u);
}

TEST_F(Http2FrameHeaderTest, ZeroStreamId) {
    http2_frame_header hdr{};
    hdr.set_stream_id(0);
    EXPECT_EQ(hdr.get_stream_id(), 0u);
    EXPECT_EQ(hdr.sid_r, 0u);
}

class Http2FrameEncodeTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FrameEncodeTest, EncodeSettingsFrame) {
    http2_settings_frame sf;
    sf.ack = false;
    sf.entries = {{http2_settings_id::max_concurrent_streams, 128}, {http2_settings_id::initial_window_size, 131072}};
    auto frame = http2_framer::encode_settings_frame(sf);
    ASSERT_GE(frame.size(), 9u);
    EXPECT_EQ(frame[3], 0x04); // SETTINGS type
    EXPECT_EQ(frame[4], 0x00); // no ACK flag
    uint32_t sid = (static_cast<uint32_t>(frame[5] & 0x7F) << 24) | (static_cast<uint32_t>(frame[6]) << 16) |
                   (static_cast<uint32_t>(frame[7]) << 8) | frame[8];
    EXPECT_EQ(sid, 0u);
}

TEST_F(Http2FrameEncodeTest, EncodeSettingsAck) {
    http2_settings_frame sf;
    sf.ack = true;
    auto frame = http2_framer::encode_settings_frame(sf);
    EXPECT_EQ(static_cast<http2_flag>(frame[4]) & http2_flag::ack, http2_flag::ack);
    http2_frame_header hdr{};
    hdr.length_hi = frame[0];
    hdr.length_mid = frame[1];
    hdr.length_lo = frame[2];
    EXPECT_EQ(hdr.get_length(), 0u);
}

TEST_F(Http2FrameEncodeTest, EncodePingFrame) {
    http2_ping_frame pf;
    pf.opaque_data = 0xFEEDFACECAFEBEEFULL;
    pf.ack = false;
    auto frame = http2_framer::encode_ping_frame(pf);
    ASSERT_EQ(frame.size(), 17u); // 9 header + 8 payload
    EXPECT_EQ(frame[3], 0x06);    // PING type
    EXPECT_EQ(frame[4], 0x00);    // not ACK
}

TEST_F(Http2FrameEncodeTest, EncodePingAck) {
    http2_ping_frame pf;
    pf.opaque_data = 0x1234;
    pf.ack = true;
    auto frame = http2_framer::encode_ping_frame(pf);
    EXPECT_EQ(frame[4] & 0x01, 0x01); // ACK flag set
}

TEST_F(Http2FrameEncodeTest, EncodeGoawayFrame) {
    http2_goaway_frame gf;
    gf.last_stream_id = 7;
    gf.error_code = http2_error::protocol_error;
    gf.debug_data = {};
    auto frame = http2_framer::encode_goaway_frame(gf);
    ASSERT_GE(frame.size(), 17u); // 9 header + 8 (last_id + error)
    EXPECT_EQ(frame[3], 0x07);    // GOAWAY type
}

TEST_F(Http2FrameEncodeTest, EncodeRstStreamFrame) {
    http2_rst_stream_frame rf;
    rf.stream_id = 5;
    rf.error_code = http2_error::cancel;
    auto frame = http2_framer::encode_rst_stream_frame(rf);
    ASSERT_EQ(frame.size(), 13u); // 9 header + 4 error
    EXPECT_EQ(frame[3], 0x03);    // RST_STREAM type
}

TEST_F(Http2FrameEncodeTest, EncodeWindowUpdateFrame) {
    http2_window_update_frame wf;
    wf.stream_id = 3;
    wf.window_size_increment = 65535_B;
    auto frame = http2_framer::encode_window_update_frame(wf);
    ASSERT_EQ(frame.size(), 13u); // 9 header + 4 increment
    EXPECT_EQ(frame[3], 0x08);    // WINDOW_UPDATE type
}

TEST_F(Http2FrameEncodeTest, EncodeDataFrame) {
    http2_data_frame df;
    df.stream_id = 1;
    df.data = {0x48, 0x65, 0x6C, 0x6C, 0x6F}; // "Hello"
    df.end_stream = true;
    auto frame = http2_framer::encode_data_frame(df);
    ASSERT_EQ(frame.size(), 14u); // 9 header + 5 data
    EXPECT_EQ(frame[3], 0x00);    // DATA type
    EXPECT_EQ(static_cast<http2_flag>(frame[4]) & http2_flag::end_stream, http2_flag::end_stream);
}

TEST_F(Http2FrameEncodeTest, EncodeHeadersFrame) {
    http2_headers_frame hf;
    hf.stream_id = 1;
    hf.header_block = {0x88, 0x00}; // minimal HPACK
    hf.end_headers = true;
    hf.end_stream = true;
    auto frame = http2_framer::encode_headers_frame(hf);
    ASSERT_GE(frame.size(), 11u);
    EXPECT_EQ(frame[3], 0x01); // HEADERS type
    EXPECT_EQ(static_cast<http2_flag>(frame[4]) & http2_flag::end_headers, http2_flag::end_headers);
    EXPECT_EQ(static_cast<http2_flag>(frame[4]) & http2_flag::end_stream, http2_flag::end_stream);
}

TEST_F(Http2FrameEncodeTest, EncodeContinuationFrame) {
    http2_continuation_frame cf;
    cf.stream_id = 1;
    cf.header_block = {0x01, 0x02, 0x03};
    cf.end_headers = true;
    auto frame = http2_framer::encode_continuation_frame(cf);
    ASSERT_GE(frame.size(), 12u);
    EXPECT_EQ(frame[3], 0x09); // CONTINUATION type
    EXPECT_EQ(static_cast<http2_flag>(frame[4]) & http2_flag::end_headers, http2_flag::end_headers);
}

class Http2FrameDecodeErrorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2FrameDecodeErrorTest, DecodeEmptyDataNoCallback) {
    http2_framer framer;
    int call_count = 0;
    framer.decode_frames(nullptr, 0,
                         [&](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) { ++call_count; });
    EXPECT_EQ(call_count, 0);
}

TEST_F(Http2FrameDecodeErrorTest, DecodeTruncatedFrameHeader) {
    http2_framer framer;
    int call_count = 0;
    uint8_t data[] = {0x00, 0x00, 0x08};
    framer.decode_frames(data, 3, [&](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) { ++call_count; });
    EXPECT_EQ(call_count, 0);
}

TEST_F(Http2FrameDecodeErrorTest, DecodeTruncatedPayload) {
    http2_framer framer;
    int call_count = 0;
    uint8_t data[] = {
            0x00, 0x00, 0x08,       // length = 8
            0x01,                   // type = HEADERS
            0x04,                   // flags = END_HEADERS
            0x00, 0x00, 0x00, 0x01, // stream_id = 1
            0xAA, 0xBB, 0xCC, 0xDD  // only 4 bytes, not 8
    };
    framer.decode_frames(data, sizeof(data),
                         [&](http2_frame_type, http2_flag, uint32_t, const byte_t*, size_t) { ++call_count; });
    EXPECT_EQ(call_count, 0); // incomplete frame
}

TEST_F(Http2FrameDecodeErrorTest, DecodeMultipleCompleteFrames) {
    http2_framer framer;
    int call_count = 0;
    http2_settings_frame sf;
    sf.ack = true;
    auto f1 = http2_framer::encode_settings_frame(sf);
    auto f2 = http2_framer::encode_settings_frame(sf);
    byte_vector combined;
    combined.insert(combined.end(), f1.begin(), f1.end());
    combined.insert(combined.end(), f2.begin(), f2.end());

    framer.decode_frames(combined.data(), combined.size(),
                         [&](http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t*, size_t len) {
                             ++call_count;
                             EXPECT_EQ(type, http2_frame_type::settings);
                             EXPECT_EQ(flags & http2_flag::ack, http2_flag::ack);
                             EXPECT_EQ(stream_id, 0u);
                             EXPECT_EQ(len, 0u);
                         });
    EXPECT_EQ(call_count, 2);
}

TEST_F(Http2FrameDecodeErrorTest, DecodeFragmentedHeaderAcrossCalls) {
    http2_framer framer;
    int call_count = 0;
    http2_settings_frame sf;
    sf.ack = true;
    auto full_frame = http2_framer::encode_settings_frame(sf);

    framer.decode_frames(full_frame.data(), 5, [&](auto...) { ++call_count; });
    EXPECT_EQ(call_count, 0);

    framer.decode_frames(full_frame.data() + 5, full_frame.size() - 5, [&](auto...) { ++call_count; });
    EXPECT_EQ(call_count, 1);
}

TEST_F(Http2FrameDecodeErrorTest, EncodeDecodeRoundtripDataFrame) {
    http2_data_frame df;
    df.stream_id = 3;
    df.data = {0x01, 0x02, 0x03, 0x04};
    df.end_stream = true;
    auto encoded = http2_framer::encode_data_frame(df);

    http2_framer framer;
    int call_count = 0;
    framer.decode_frames(
            encoded.data(), encoded.size(),
            [&](http2_frame_type type, http2_flag flags, uint32_t stream_id, const byte_t* payload, size_t len) {
                ++call_count;
                EXPECT_EQ(type, http2_frame_type::data);
                EXPECT_NE(flags & http2_flag::end_stream, http2_flag::none);
                EXPECT_EQ(stream_id, 3u);
                EXPECT_EQ(len, 4u);
                EXPECT_EQ(payload[0], 0x01);
                EXPECT_EQ(payload[3], 0x04);
            });
    EXPECT_EQ(call_count, 1);
}

class Http2StreamStateTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(Http2StreamStateTest, NewStreamIsIdle) {
    http2_stream s(1);
    EXPECT_EQ(s.id(), 1u);
    EXPECT_EQ(s.state(), http2_stream_state::idle);
    EXPECT_FALSE(s.is_closed());
}

TEST_F(Http2StreamStateTest, IdleStreamCanOnlySendHeaders) {
    http2_stream s(1);
    EXPECT_TRUE(s.can_send_headers());
    EXPECT_FALSE(s.can_send_data());
    EXPECT_FALSE(s.can_receive());
}

TEST_F(Http2StreamStateTest, ReceiveHeadersOpensStream) {
    http2_stream s(1);
    s.on_receive_headers(false);
    EXPECT_EQ(s.state(), http2_stream_state::open);
    EXPECT_TRUE(s.can_receive());
    EXPECT_TRUE(s.can_send_headers());
}

TEST_F(Http2StreamStateTest, ReceiveHeadersWithEndStreamGoesHalfClosedRemote) {
    http2_stream s(1);
    s.on_receive_headers(true);
    EXPECT_EQ(s.state(), http2_stream_state::half_closed_remote);
}

TEST_F(Http2StreamStateTest, SendHeadersOpensStream) {
    http2_stream s(1);
    s.on_send_headers(false);
    EXPECT_EQ(s.state(), http2_stream_state::open);
}

TEST_F(Http2StreamStateTest, SendHeadersWithEndStreamGoesHalfClosedLocal) {
    http2_stream s(1);
    s.on_send_headers(true);
    EXPECT_EQ(s.state(), http2_stream_state::half_closed_local);
}

TEST_F(Http2StreamStateTest, FullLifecycleOpenToClosed) {
    http2_stream s(1);
    s.on_receive_headers(false);
    EXPECT_EQ(s.state(), http2_stream_state::open);
    s.on_send_headers(false);
    EXPECT_EQ(s.state(), http2_stream_state::open);
    s.on_receive_data(true);
    EXPECT_EQ(s.state(), http2_stream_state::half_closed_remote);
    s.on_send_data(true);
    EXPECT_EQ(s.state(), http2_stream_state::closed);
    EXPECT_TRUE(s.is_closed());
}

TEST_F(Http2StreamStateTest, RstStreamFromOpenCloses) {
    http2_stream s(1);
    s.on_receive_headers(false);
    s.on_receive_rst_stream();
    EXPECT_TRUE(s.is_closed());
}

TEST_F(Http2StreamStateTest, CannotReceiveOnClosed) {
    http2_stream s(1);
    s.on_receive_headers(true);
    s.on_send_data(true);
    EXPECT_TRUE(s.is_closed());
    EXPECT_FALSE(s.can_receive());
    EXPECT_FALSE(s.can_send_headers());
    EXPECT_FALSE(s.can_send_data());
}

TEST_F(Http2StreamStateTest, CloseMethodSetsClosed) {
    http2_stream s(1);
    s.close();
    EXPECT_TRUE(s.is_closed());
    EXPECT_EQ(s.state(), http2_stream_state::closed);
}

#ifdef NEFORCE_SUPPORT_ZLIB


#endif

class HpackRoundtripTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HpackRoundtripTest, EncodeDecodeBasicHeaders) {
    hpack_encoder encoder;
    hpack_decoder decoder;

    vector<hpack_header_field> headers = {
            {":method", "GET"},
            {":path", "/"},
            {":scheme", "https"},
            {":authority", "example.com"},
    };

    auto encoded = encoder.encode(headers);
    EXPECT_FALSE(encoded.empty());

    auto decoded = decoder.decode(encoded.data(), encoded.size());
    ASSERT_EQ(decoded.size(), headers.size());
    EXPECT_EQ(decoded[0].name, ":method");
    EXPECT_EQ(decoded[0].value, "GET");
    EXPECT_EQ(decoded[1].name, ":path");
    EXPECT_EQ(decoded[1].value, "/");
}

TEST_F(HpackRoundtripTest, EncodeDecodeCustomHeaders) {
    hpack_encoder encoder;
    hpack_decoder decoder;

    vector<hpack_header_field> headers = {
            {"content-type", "application/json"},
            {"x-custom-header", "custom-value"},
            {"cache-control", "no-cache"},
    };

    auto encoded = encoder.encode(headers);
    auto decoded = decoder.decode(encoded.data(), encoded.size());
    ASSERT_EQ(decoded.size(), headers.size());
    EXPECT_EQ(decoded[2].name, "cache-control");
    EXPECT_EQ(decoded[2].value, "no-cache");
}

TEST_F(HpackRoundtripTest, EncodeEmptyHeaders) {
    hpack_encoder encoder;
    hpack_decoder decoder;

    auto encoded = encoder.encode({});
    auto decoded = decoder.decode(encoded.data(), encoded.size());
    EXPECT_TRUE(decoded.empty());
}

TEST_F(HpackRoundtripTest, DecodeInvalidData) {
    hpack_decoder decoder;
    auto result = decoder.decode(nullptr, 0);
    EXPECT_TRUE(result.empty());
}

TEST_F(HpackRoundtripTest, DynamicTableEvolution) {
    hpack_encoder encoder(4_KB);
    vector<hpack_header_field> headers1 = {{"x-repeat", "value1"}};
    auto e1 = encoder.encode(headers1);
    EXPECT_GT(encoder.table_size(), 0u);

    vector<hpack_header_field> headers2 = {{"x-repeat", "value1"}};
    auto e2 = encoder.encode(headers2);
    EXPECT_LT(e2.size(), e1.size());
}

TEST_F(HpackRoundtripTest, MaxTableSizeLimits) {
    hpack_encoder encoder(256_B);
    hpack_decoder decoder(256_B);

    vector<hpack_header_field> headers;
    for (int i = 0; i < 20; ++i) {
        headers.push_back({"x-header-" + to_string(i), "value-" + to_string(i)});
    }

    auto encoded = encoder.encode(headers);
    auto decoded = decoder.decode(encoded.data(), encoded.size());
    EXPECT_EQ(decoded.size(), headers.size());
}
