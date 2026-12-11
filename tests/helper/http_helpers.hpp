#ifndef NEFORCE_TESTS_HELPER_HTTP_HELPERS_HPP__
#define NEFORCE_TESTS_HELPER_HTTP_HELPERS_HPP__
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/memory/byte_reader.hpp>
#include <NeForce/core/memory/byte_writer.hpp>
#include <NeForce/network/http/http2/http2_protocol.hpp>
#include <NeForce/network/http/http_server_message.hpp>
#include <NeForce/network/tcp/tcp_socket.hpp>
#include "bytes.hpp"
namespace neforce::test {
    inline string read_text_file(const path& file_path) {
        const file handle(file_path);
        return handle.read();
    }

    inline bool resolve_test_certificate(path& certificate, path& key) {
        path base = path::current_path();
        for (int depth = 0; depth < 5; ++depth) {
            const path cert_candidate = base / "tests/resource/test-server.crt";
            const path key_candidate = base / "tests/resource/test-server.key";
            if (cert_candidate.exists() && key_candidate.exists()) {
                certificate = cert_candidate;
                key = key_candidate;
                return true;
            }
            base = base.parent_path();
        }
        return false;
    }

    inline http::http_request make_request(const http::http_method& method, const string& path,
                                           const string& query = {}) {
        http::http_request request;
        request.method = method;
        request.path = path;
        request.query = query;
        request.remote_address = "127.0.0.1";
        return request;
    }

    inline byte_vector concat(const byte_vector& lhs, const byte_vector& rhs) {
        byte_vector result = lhs;
        result.insert(result.end(), rhs.view());
        return result;
    }

    struct decoded_frame {
        http::http2_frame_type type{};
        http::http2_flag flags{};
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
            if (!length.has_value() || !type.has_value() || !flags.has_value() || !stream_id.has_value()) {
                break;
            }
            const auto payload = reader.read_bytes(*length);
            if (!payload.has_value()) {
                break;
            }
            decoded_frame frame;
            frame.type = static_cast<http::http2_frame_type>(*type);
            frame.flags = static_cast<http::http2_flag>(*flags);
            frame.stream_id = *stream_id & 0x7FFFFFFF;
            frame.payload.assign(payload->begin(), payload->end());
            frames.push_back(move(frame));
        }
        return frames;
    }

    inline size_t data_bytes(const vector<decoded_frame>& frames, const uint32_t stream_id) {
        size_t total = 0;
        for (const auto& frame: frames) {
            if (frame.type == http::http2_frame_type::data && frame.stream_id == stream_id) {
                total += frame.payload.size();
            }
        }
        return total;
    }

    inline byte_vector make_settings(const vector<http::http2_settings_entry>& entries) {
        http::http2_settings_frame frame;
        frame.entries = entries;
        return http::http2_framer::encode_settings_frame(frame);
    }

    inline byte_vector handshake(const vector<http::http2_settings_entry>& entries = {}) {
        return concat(text_bytes(http::http2_client_preface), make_settings(entries));
    }

    inline byte_vector make_headers_frame(const uint32_t stream_id, const vector<http::hpack_header_field>& headers,
                                          const bool end_stream, const bool has_priority = false,
                                          const http::http2_priority& priority = {}) {
        http::hpack_encoder encoder;
        http::http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = encoder.encode(headers);
        frame.end_stream = end_stream;
        frame.end_headers = true;
        frame.has_priority = has_priority;
        frame.priority = priority;
        return http::http2_framer::encode_headers_frame(frame);
    }

    inline byte_vector make_data_frame(const uint32_t stream_id, const string_view data, const bool end_stream) {
        http::http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data = text_bytes(data);
        frame.end_stream = end_stream;
        return http::http2_framer::encode_data_frame(frame);
    }

    inline byte_vector make_window_update(const uint32_t stream_id, const byte_size increment) {
        http::http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = increment;
        return http::http2_framer::encode_window_update_frame(frame);
    }

    inline byte_vector raw_frame_header(uint32_t length, http::http2_frame_type type, http::http2_flag flags,
                                        uint32_t stream_id) {
        byte_writer writer(9);
        writer.write_be24(length);
        writer.write_u8(static_cast<uint8_t>(type));
        writer.write_u8(static_cast<uint8_t>(flags));
        writer.write_be32(stream_id & 0x7FFFFFFF);
        return writer.buffer();
    }

    inline string read_request_head(tcp_socket& socket) {
        string request;
        char buffer[512];
        while (request.find("\r\n\r\n") == string::npos) {
            const ssize_t received = socket.receive(memory_view<char>(buffer, sizeof(buffer)));
            if (received <= 0) {
                break;
            }
            request.append(buffer, static_cast<size_t>(received));
        }
        return request;
    }

    inline vector<http::hpack_header_field> request_headers(const string_view path = "/") {
        return {{":method", "GET"}, {":scheme", "https"}, {":path", string(path)}, {":authority", "example.com"}};
    }
} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_HTTP_HELPERS_HPP__
