#ifndef NEFORCE_TESTS_HTTP2_HELPER_HPP__
#define NEFORCE_TESTS_HTTP2_HELPER_HPP__
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/core/memory/shared_ptr.hpp>
#include <NeForce/network/http/http2/http2_connection.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <helper/bytes.hpp>
namespace test {
    using namespace neforce;
    using namespace neforce::http;

    struct decoded_frame {
        http2_frame_type type{};
        http2_flag flags{};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    inline vector<decoded_frame> split_frames(const byte_vector& bytes) {
        vector<decoded_frame> frames;
        byte_reader reader(bytes.data(), bytes.size());
        while (reader.remaining() >= 9) {
            const auto length = reader.read_be24();
            const auto type = reader.read_u8();
            const auto flags = reader.read_u8();
            const auto stream_id = reader.read_be32();
            if (!length || !type || !flags || !stream_id) {
                break;
            }
            const auto payload = reader.read_bytes(*length);
            if (!payload) {
                break;
            }
            decoded_frame frame;
            frame.type = static_cast<http2_frame_type>(*type);
            frame.flags = static_cast<http2_flag>(*flags);
            frame.stream_id = *stream_id & 0x7FFFFFFFu;
            frame.payload.assign(payload->begin(), payload->end());
            frames.push_back(move(frame));
        }
        return frames;
    }

    inline vector<hpack_header_field> request_headers(const string_view method, const string_view path) {
        return {{":method", string(method)},
                {":scheme", "https"},
                {":path", string(path)},
                {":authority", "example.com"}};
    }

    inline vector<hpack_header_field> request_headers(const string_view path = "/") {
        return request_headers("GET", path);
    }

    inline byte_vector make_settings(const vector<http2_settings_entry>& entries) {
        http2_settings_frame frame;
        frame.entries = entries;
        return http2_framer::encode_settings_frame(frame);
    }

    inline byte_vector handshake(const vector<http2_settings_entry>& entries = {}) {
        return concat(to_bytes(http2_client_preface), make_settings(entries));
    }

    inline byte_vector raw_frame_header(const uint32_t length, const http2_frame_type type, const http2_flag flags,
                                        const uint32_t stream_id) {
        byte_vector bytes;
        byte_writer writer(bytes);
        writer.write_be24(length);
        writer.write_u8(static_cast<uint8_t>(type));
        writer.write_u8(static_cast<uint8_t>(flags));
        writer.write_be32(stream_id & 0x7FFFFFFFu);
        return bytes;
    }

    inline byte_vector make_data_frame(const uint32_t stream_id, const string_view data, const bool end_stream) {
        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = to_bytes(data);
        frame.end_stream = end_stream;
        return http2_framer::encode_data_frame(frame);
    }

    inline byte_vector make_window_update(const uint32_t stream_id, const byte_size increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http2_framer::encode_window_update_frame(frame);
    }

    inline byte_vector make_headers_frame(const uint32_t stream_id, const vector<hpack_header_field>& headers,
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
} // namespace test
#endif // NEFORCE_TESTS_HTTP2_HELPER_HPP__
