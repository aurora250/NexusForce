#include <gtest/gtest.h>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/tcp/tcp_client.hpp>
using namespace neforce;
using namespace neforce::http;

namespace {
    constexpr size_t sv_npos = string_view::npos;

    struct decoded_frame {
        http2_frame_type type{};
        http2_flag flags{0};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    byte_vector to_bytes(const string_view view) {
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

    byte_vector handshake() {
        http2_settings_frame settings;
        return concat(to_bytes(http2_client_preface), http2_framer::encode_settings_frame(settings));
    }

    byte_vector encode_headers_block(const vector<hpack_header_field>& headers) {
        hpack_encoder encoder(http2_default_header_table_size);
        return encoder.encode(headers);
    }

    byte_vector make_headers_frame(const uint32_t stream_id, const vector<hpack_header_field>& headers,
                                   const bool end_stream) {
        http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = encode_headers_block(headers);
        frame.end_stream = end_stream;
        frame.end_headers = true;
        return http2_framer::encode_headers_frame(frame);
    }

    byte_vector make_settings(const vector<http2_settings_entry>& entries) {
        http2_settings_frame frame;
        frame.entries = entries;
        return http2_framer::encode_settings_frame(frame);
    }

    byte_vector make_window_update(const uint32_t stream_id, const byte_size increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http2_framer::encode_window_update_frame(frame);
    }

    vector<hpack_header_field> request_headers(const string_view path = "/events") {
        return {{":method", "GET"}, {":scheme", "https"}, {":path", string(path)}, {":authority", "example.com"}};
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

    string decode_chunked(const string_view encoded) {
        string decoded;
        size_t pos = 0;
        while (true) {
            const size_t eol = encoded.find("\r\n", pos);
            if (eol == sv_npos) {
                break;
            }
            uint64_t chunk_size = 0;
            bool valid = false;
            for (size_t i = pos; i < eol; ++i) {
                const char c = encoded[i];
                int digit = -1;
                if (c >= '0' && c <= '9') {
                    digit = c - '0';
                } else if (c >= 'a' && c <= 'f') {
                    digit = c - 'a' + 10;
                } else if (c >= 'A' && c <= 'F') {
                    digit = c - 'A' + 10;
                }
                if (digit < 0) {
                    break;
                }
                chunk_size = chunk_size * 16 + static_cast<uint64_t>(digit);
                valid = true;
            }
            if (!valid) {
                break;
            }
            pos = eol + 2;
            if (chunk_size == 0) {
                break;
            }
            if (pos + static_cast<size_t>(chunk_size) + 2 > encoded.size()) {
                break;
            }
            decoded.append(encoded.data() + pos, static_cast<size_t>(chunk_size));
            pos += static_cast<size_t>(chunk_size) + 2;
        }
        return decoded;
    }

    string receive_until(tcp_client& client, const string_view marker, const milliseconds timeout) {
        string data;
        char buffer[4096];
        const auto deadline = steady_clock::now() + milliseconds(timeout.count());
        while (steady_clock::now() < deadline) {
            const ssize_t received = client.receive(buffer, sizeof(buffer));
            if (received <= 0) {
                break;
            }
            data.append(buffer, static_cast<size_t>(received));
            if (data.find(marker) != string_view::npos) {
                break;
            }
        }
        return data;
    }
} // namespace


TEST(SseEventFormat, BasicDataEvent) { EXPECT_EQ(sse_event("hello"), "data: hello\n\n"); }

TEST(SseEventFormat, MultiLineDataEvent) {
    EXPECT_EQ(sse_event("line one\nline two"), "data: line one\ndata: line two\n\n");
    EXPECT_EQ(sse_event("line one\r\nline two"), "data: line one\ndata: line two\n\n");
}

TEST(SseEventFormat, AllFieldsAndMultiLineData) {
    sse_event_fields fields;
    fields.event = "update";
    fields.id = "42";
    fields.retry = milliseconds{3000};
    fields.data = {"first", "second"};
    EXPECT_EQ(sse_event(fields), "event: update\nid: 42\nretry: 3000\ndata: first\ndata: second\n\n");
}

TEST(SseEventFormat, EmptyDataStillProducesADataField) { EXPECT_EQ(sse_event(""), "data: \n\n"); }

TEST(SseEventFormat, RejectsFieldInjection) {
    sse_event_fields fields;
    fields.event = "bad\nevent";
    EXPECT_THROW(static_cast<void>(sse_event(fields)), http_exception);

    sse_event_fields id_fields;
    id_fields.id = "bad\rvalue";
    EXPECT_THROW(static_cast<void>(sse_event(id_fields)), http_exception);
}

TEST(SseEventFormat, CommentFrameForHeartbeats) {
    EXPECT_EQ(sse_comment("keep-alive"), ": keep-alive\n\n");
    EXPECT_THROW(static_cast<void>(sse_comment("bad\ncomment")), http_exception);
}

TEST(SseResponseConfig, StreamingHeadersUseChunkedWithoutContentLength) {
    http_response response;
    response.status = http_status::ok;
    response.set_sse_stream([](function<bool(string_view)> /*write*/) {});
    EXPECT_TRUE(response.is_streaming());

    const string header = response.build_header_string();
    EXPECT_NE(header.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_NE(header.find("Cache-Control: no-cache"), sv_npos);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(header.find("Content-Length"), sv_npos);
}

TEST(SseResponseConfig, StreamingBodyImpliesChunkedFraming) {
    http_response response;
    response.status = http_status::ok;
    response.stream_body = [](function<bool(string_view)> /*write*/) {};

    const string serialized = response.to_string();
    EXPECT_NE(serialized.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(serialized.find("Content-Length"), sv_npos);
    const size_t header_end = serialized.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    EXPECT_EQ(serialized.substr(header_end + 4), "0\r\n\r\n");
}

TEST(SseResponseConfig, HeadRequestKeepsHeadersWithoutRunningProducer) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    atomic<bool> produced{false};
    server.router().head("/events", [&produced](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([&produced](function<bool(string_view)> write) {
            produced = true;
            static_cast<void>(write(sse_event("unexpected").view()));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("HEAD /events HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string response = receive_until(client, "\r\n\r\n", milliseconds(2000));
    EXPECT_NE(response.find("HTTP/1.1 200 OK"), sv_npos);
    EXPECT_NE(response.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_EQ(response.find("\r\n\r\n") + 4, response.size());
    EXPECT_FALSE(produced);
    server.stop();
}

TEST(Http1SseStreaming, ChunkedEventsAreFramedAndTerminated) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    server.router().get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("one").view()));
            static_cast<void>(write(sse_event("two").view()));
            static_cast<void>(write(""));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\n\r\n"));

    const string raw = receive_until(client, "\r\n0\r\n\r\n", milliseconds(3000));
    const size_t header_end = raw.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    const string_view header = string_view(raw.data(), header_end);
    EXPECT_NE(header.find("HTTP/1.1 200 OK"), sv_npos);
    EXPECT_NE(header.find("Content-Type: text/event-stream"), sv_npos);
    EXPECT_NE(header.find("Cache-Control: no-cache"), sv_npos);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    EXPECT_EQ(header.find("Content-Length"), sv_npos);

    const string body = decode_chunked(string_view(raw.data() + header_end + 4, raw.size() - header_end - 4));
    EXPECT_EQ(body, sse_event("one") + sse_event("two"));
    client.disconnect();
    server.stop();
}

TEST(Http1SseStreaming, AsyncEventDrivenPathStreamsChunked) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.enable_async_http1 = true;
    server.body_read_timeout = milliseconds(500);
    server.router().get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("alpha").view()));
            static_cast<void>(write(sse_event("beta").view()));
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\nConnection: close\r\n\r\n"));

    const string raw = receive_until(client, "\r\n0\r\n\r\n", milliseconds(3000));
    const size_t header_end = raw.find("\r\n\r\n");
    ASSERT_NE(header_end, sv_npos);
    const string_view header = string_view(raw.data(), header_end);
    EXPECT_NE(header.find("Transfer-Encoding: chunked"), sv_npos);
    const string body = decode_chunked(string_view(raw.data() + header_end + 4, raw.size() - header_end - 4));
    EXPECT_EQ(body, sse_event("alpha") + sse_event("beta"));
    client.disconnect();
    server.stop();
}

TEST(Http1SseStreaming, ProducerStopsWhenClientDisconnects) {
    reactor ctx;
    http_server server(ports(0), ctx, 1);
    server.body_read_timeout = milliseconds(500);
    atomic<int> produced{0};
    atomic<bool> aborted{false};
    const string large_payload(8192, 'x');
    const string large_event = sse_event(large_payload.view());
    server.router().get("/events", [&produced, &aborted, &large_event](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([&produced, &aborted, &large_event](function<bool(string_view)> write) {
            for (int i = 0; i < 2000; ++i) {
                if (!write(large_event.view())) {
                    aborted = true;
                    return;
                }
                produced.fetch_add(1);
                this_thread::sleep_for(milliseconds(2));
            }
        });
    });
    if (!server.start()) {
        GTEST_SKIP() << "http_server failed to bind local port";
    }

    reactor client_ctx;
    tcp_client client(client_ctx);
    client.set_recv_timeout(milliseconds(2000));
    ASSERT_TRUE(client.connect("127.0.0.1", server.port()));
    ASSERT_TRUE(client.send_all("GET /events HTTP/1.1\r\nHost: test\r\n\r\n"));

    const string first = receive_until(client, "data: ", milliseconds(3000));
    ASSERT_NE(first.find("data: "), sv_npos);
    client.socket().shutdown_both();
    client.disconnect();

    for (int i = 0; i < 500 && !aborted; ++i) {
        this_thread::sleep_for(milliseconds(10));
    }
    EXPECT_TRUE(aborted) << "producer wrote " << produced.load() << " chunks after the client disconnected";
    EXPECT_LT(produced.load(), 2000);
    server.stop();
}

TEST(Http2Streaming, SendsHeadersThenDataThenEndStream) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    router.get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.set_sse_stream([](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("one").view()));
            static_cast<void>(write(sse_event("two").view()));
        });
    });
    harness.conn->set_router(&router);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers(), true));

    const auto frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    EXPECT_EQ(frames[0].flags & http2_flag::end_stream, http2_flag::none);
    EXPECT_EQ(frames[0].stream_id, 1u);

    hpack_decoder decoder;
    hpack_error decode_error = hpack_error::none;
    vector<hpack_header_field> response_headers;
    ASSERT_TRUE(decoder.decode(frames[0].payload.data(), frames[0].payload.size(), response_headers, decode_error));
    bool has_status = false;
    bool has_content_type = false;
    for (const auto& header: response_headers) {
        if (header.name == ":status") {
            has_status = header.value == "200";
        } else if (header.name == "content-type") {
            has_content_type = header.value == "text/event-stream";
        }
        EXPECT_NE(header.name, "content-length");
        EXPECT_NE(header.name, "transfer-encoding");
    }
    EXPECT_TRUE(has_status);
    EXPECT_TRUE(has_content_type);

    string body;
    size_t data_frames = 0;
    bool saw_end_stream = false;
    for (size_t i = 1; i < frames.size(); ++i) {
        if (frames[i].type != http2_frame_type::data) {
            continue;
        }
        ++data_frames;
        body.append(frames[i].payload.begin(), frames[i].payload.end());
        saw_end_stream = saw_end_stream || (frames[i].flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_GE(data_frames, 2u);
    EXPECT_EQ(body, sse_event("one") + sse_event("two"));
    EXPECT_TRUE(saw_end_stream);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2Streaming, StopsProducerAtFlowControlBackpressureAndResumesOnWindowUpdate) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    vector<bool> write_results;
    const string chunk(6, 'a');
    router.get("/events", [&write_results, &chunk](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [&write_results, &chunk](function<bool(string_view)> write) {
            for (int i = 0; i < 20; ++i) {
                const bool accepted = write(chunk.view());
                write_results.push_back(accepted);
                if (!accepted) {
                    return;
                }
            }
        };
    });
    harness.conn->set_router(&router);
    harness.conn->set_stream_backpressure_limit(4_B);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());
    harness.feed(make_settings({{http2_settings_id::initial_window_size, 8}}));
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers(), true));

    auto frames = harness.take_frames();
    size_t data_bytes = 0;
    bool saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type != http2_frame_type::data) {
            continue;
        }
        data_bytes += frame.payload.size();
        saw_end_stream = saw_end_stream || (frame.flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_EQ(data_bytes, 8u);
    EXPECT_FALSE(saw_end_stream);
    ASSERT_EQ(write_results.size(), 3u);
    EXPECT_TRUE(write_results[0]);
    EXPECT_TRUE(write_results[1]);
    EXPECT_FALSE(write_results[2]);
    EXPECT_FALSE(harness.conn->is_closed());

    harness.feed(make_window_update(1, 100_B));
    frames = harness.take_frames();
    size_t remaining_bytes = 0;
    saw_end_stream = false;
    for (const auto& frame: frames) {
        if (frame.type != http2_frame_type::data) {
            continue;
        }
        remaining_bytes += frame.payload.size();
        saw_end_stream = saw_end_stream || (frame.flags & http2_flag::end_stream) != http2_flag::none;
    }
    EXPECT_EQ(remaining_bytes, 10u);
    EXPECT_TRUE(saw_end_stream);
    EXPECT_FALSE(harness.conn->is_closed());
}

TEST(Http2Streaming, ProducerExceptionResetsStream) {
    reactor ctx;
    connection_harness harness;
    http_router router;
    router.get("/events", [](http_request&, http_response& response) {
        response.status = http_status::ok;
        response.stream_body = [](function<bool(string_view)> write) {
            static_cast<void>(write(sse_event("partial").view()));
            NEFORCE_THROW_EXCEPTION(value_exception("producer failed"));
        };
    });
    harness.conn->set_router(&router);
    harness.start();
    static_cast<void>(harness.take_frames());
    harness.feed(handshake());
    static_cast<void>(harness.take_frames());

    harness.feed(make_headers_frame(1, request_headers(), true));

    const auto frames = harness.take_frames();
    ASSERT_FALSE(frames.empty());
    EXPECT_EQ(frames[0].type, http2_frame_type::headers);
    bool saw_reset = false;
    for (const auto& frame: frames) {
        if (frame.type == http2_frame_type::rst_stream) {
            saw_reset = true;
            ASSERT_GE(frame.payload.size(), 4u);
            const uint32_t error =
                    (static_cast<uint32_t>(frame.payload[0]) << 24) | (static_cast<uint32_t>(frame.payload[1]) << 16) |
                    (static_cast<uint32_t>(frame.payload[2]) << 8) | static_cast<uint32_t>(frame.payload[3]);
            EXPECT_EQ(error, static_cast<uint32_t>(http2_error::internal_error));
        }
    }
    EXPECT_TRUE(saw_reset);
    EXPECT_FALSE(harness.conn->is_closed());
}
