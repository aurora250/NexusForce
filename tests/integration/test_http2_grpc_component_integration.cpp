#include <gtest/gtest.h>
#include <NeForce/network/http/grpc/grpc.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/http/http_router.hpp>

using namespace neforce;
using namespace neforce::http;

namespace {
    byte_vector to_bytes(const string& value) {
        byte_vector result;
        result.reserve(value.size());
        for (const char c: value) {
            result.push_back(static_cast<byte_t>(c));
        }
        return result;
    }

    byte_vector h2_handshake() {
        byte_vector bytes = to_bytes(http2_client_preface);
        http2_settings_frame settings;
        const auto frame = http2_framer::encode_settings_frame(settings);
        bytes.insert(bytes.end(), frame.begin(), frame.end());
        return bytes;
    }

    byte_vector h2_headers(const uint32_t stream_id, const vector<hpack_header_field>& fields, const bool end_stream) {
        hpack_encoder encoder;
        http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = encoder.encode(fields);
        frame.end_stream = end_stream;
        frame.end_headers = true;
        return http2_framer::encode_headers_frame(frame);
    }

    byte_vector h2_data(const uint32_t stream_id, const byte_vector& data, const bool end_stream) {
        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = data;
        frame.end_stream = end_stream;
        return http2_framer::encode_data_frame(frame);
    }

    struct frame_view {
        uint8_t type{0};
        uint8_t flags{0};
        uint32_t stream_id{0};
        string payload;
    };

    vector<frame_view> split_frames(const byte_vector& bytes) {
        vector<frame_view> frames;
        size_t offset = 0;
        while (offset + 9 <= bytes.size()) {
            const size_t length = (static_cast<size_t>(bytes[offset]) << 16) |
                                  (static_cast<size_t>(bytes[offset + 1]) << 8) |
                                  static_cast<size_t>(bytes[offset + 2]);
            if (offset + 9 + length > bytes.size()) {
                break;
            }
            frame_view frame;
            frame.type = bytes[offset + 3];
            frame.flags = bytes[offset + 4];
            frame.stream_id = (static_cast<uint32_t>(bytes[offset + 5] & 0x7F) << 24) |
                              (static_cast<uint32_t>(bytes[offset + 6]) << 16) |
                              (static_cast<uint32_t>(bytes[offset + 7]) << 8) |
                              static_cast<uint32_t>(bytes[offset + 8]);
            frame.payload = string(reinterpret_cast<const char*>(bytes.data() + offset + 9), length);
            frames.push_back(move(frame));
            offset += 9 + length;
        }
        return frames;
    }

    vector<hpack_header_field> decode_headers(const string& payload) {
        hpack_decoder decoder;
        return decoder.decode(reinterpret_cast<const byte_t*>(payload.data()), payload.size());
    }

    int to_int(const string& value) {
        int result = 0;
        for (const char c: value) {
            if (c < '0' || c > '9') {
                break;
            }
            result = result * 10 + (c - '0');
        }
        return result;
    }

    struct h2_harness {
        reactor ctx;
        http_router router;
        byte_vector output;
        shared_ptr<http2_connection> connection;

        h2_harness() {
            connection = make_shared<http2_connection>(ctx);
            connection->set_router(&router);
            connection->set_output_sink([this](const byte_t* data, size_t len) {
                if (data != nullptr && len > 0) {
                    output.insert(output.end(), data, data + len);
                }
            });
        }

        void start() {
            connection->start();
            const auto handshake = h2_handshake();
            connection->process_input(handshake.data(), handshake.size());
            output.clear();
        }

        void feed(const byte_vector& bytes) { connection->process_input(bytes.data(), bytes.size()); }
    };

    vector<hpack_header_field> request_fields(const string& method, const string& path,
                                              const vector<pair<string, string>>& extra = {}) {
        vector<hpack_header_field> fields;
        fields.push_back({":method", method});
        fields.push_back({":scheme", "http"});
        fields.push_back({":path", path});
        fields.push_back({":authority", "localhost"});
        for (const auto& header: extra) {
            fields.push_back({header.first, header.second});
        }
        return fields;
    }
} // namespace

TEST(Http2GrpcComponentIntegration, RouterResponseUsesHeadersAndDataFrames) {
    h2_harness harness;
    harness.router.get("/hello", [](http_request&, http_response& response) { response.body = "hello-h2"; });
    harness.start();

    harness.feed(h2_headers(1, request_fields("GET", "/hello"), true));
    const auto frames = split_frames(harness.output);

    int status = 0;
    string body;
    for (const auto& frame: frames) {
        if (frame.type == 1 && frame.stream_id == 1) {
            for (const auto& header: decode_headers(frame.payload)) {
                if (header.name == ":status") {
                    status = to_int(header.value);
                }
            }
        }
        if (frame.type == 0 && frame.stream_id == 1) {
            body += frame.payload;
        }
    }
    EXPECT_EQ(status, 200);
    EXPECT_EQ(body, "hello-h2");
}

TEST(Http2GrpcComponentIntegration, UnaryGrpcProducesTrailers) {
    h2_harness harness;
    harness.router.post("/helloworld.Greeter/SayHello", [](http_request& request, http_response& response) {
        grpc_framer framer;
        vector<grpc_message> messages;
        if (framer.decode(reinterpret_cast<const byte_t*>(request.body.data()), request.body.size(), messages) <= 0 ||
            messages.empty()) {
            grpc_handler::send_error(response, grpc_status::invalid_argument, "bad frame");
            return;
        }
        grpc_message reply;
        const string name(reinterpret_cast<const char*>(messages[0].payload.data()), messages[0].payload.size());
        const string text = "Hello, " + name + "!";
        reply.payload.assign(text.begin(), text.end());
        const auto encoded = grpc_framer::encode(reply);
        response.body = string(reinterpret_cast<const char*>(encoded.data()), encoded.size());
        response.set_content_type("application/grpc");
        response.trailers["grpc-status"] = "0";
        response.trailers["grpc-message"] = "";
    });
    harness.start();

    grpc_message message;
    const string name = "Nexus";
    message.payload.assign(name.begin(), name.end());
    const auto encoded = grpc_framer::encode(message);

    harness.feed(h2_headers(1,
                            request_fields("POST", "/helloworld.Greeter/SayHello",
                                           {{"content-type", "application/grpc"}, {"te", "trailers"}}),
                            false));
    harness.feed(h2_data(1, encoded, true));

    const auto frames = split_frames(harness.output);
    int status = 0;
    string body;
    string grpc_status;
    for (const auto& frame: frames) {
        if (frame.type == 1 && frame.stream_id == 1) {
            for (const auto& header: decode_headers(frame.payload)) {
                if (header.name == ":status") {
                    status = to_int(header.value);
                }
                if (header.name == "grpc-status") {
                    grpc_status = header.value;
                }
            }
        }
        if (frame.type == 0 && frame.stream_id == 1) {
            body += frame.payload;
        }
    }
    EXPECT_EQ(status, 200);
    EXPECT_EQ(grpc_status, "0");

    grpc_framer framer;
    vector<grpc_message> replies;
    ASSERT_GT(framer.decode(reinterpret_cast<const byte_t*>(body.data()), body.size(), replies), 0);
    ASSERT_EQ(replies.size(), 1u);
    EXPECT_EQ(string(reinterpret_cast<const char*>(replies[0].payload.data()), replies[0].payload.size()),
              "Hello, Nexus!");
}
