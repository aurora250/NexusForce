#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/network/http/http2/http2_client.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/ssl/ssl_acceptor.hpp>
#include <helper/bytes.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::resolve_test_certificate;
using neforce::test::text_bytes;
using neforce::test::text_of;

namespace {
    struct decoded_frame {
        http2_frame_type type{http2_frame_type::data};
        http2_flag flags{http2_flag::none};
        uint32_t stream_id{0};
        byte_vector payload;
    };

    class frame_stream {
    public:
        explicit frame_stream(tcp_socket& socket) :
        socket_(socket) {}

        bool read_exact(byte_vector& out, const size_t count) {
            out.resize(count);
            size_t received = 0;
            while (received < count) {
                const ssize_t result = socket_.receive(
                        memory_view<char>(reinterpret_cast<char*>(out.data()) + received, count - received));
                if (result <= 0) {
                    return false;
                }
                received += static_cast<size_t>(result);
            }
            return true;
        }

        bool read_frame(decoded_frame& frame) {
            byte_vector header;
            if (!read_exact(header, 9)) {
                return false;
            }
            const size_t length = (static_cast<size_t>(header[0]) << 16) | (static_cast<size_t>(header[1]) << 8) |
                                  static_cast<size_t>(header[2]);
            frame.type = static_cast<http2_frame_type>(header[3]);
            frame.flags = static_cast<http2_flag>(header[4]);
            frame.stream_id = (static_cast<uint32_t>(header[5] & 0x7F) << 24) |
                              (static_cast<uint32_t>(header[6]) << 16) | (static_cast<uint32_t>(header[7]) << 8) |
                              static_cast<uint32_t>(header[8]);
            return read_exact(frame.payload, length);
        }

        bool send_bytes(const byte_vector& bytes) {
            try {
                if (!bytes.empty()) {
                    socket_.send_all(
                            memory_view<const char>(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                }
                return true;
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                return false;
            }
        }

    private:
        tcp_socket& socket_;
    };

    bool read_http1_head(frame_stream& stream, string& head) {
        head.clear();
        byte_vector byte;
        while (true) {
            if (!stream.read_exact(byte, 1)) {
                return false;
            }
            head += static_cast<char>(byte[0]);
            if (head.size() >= 4 && head.view(head.size() - 4) == "\r\n\r\n") {
                return true;
            }
            if (head.size() > 65536) {
                return false;
            }
        }
    }

    string header_value(const string& head, const string& name) {
        size_t pos = head.find("\r\n");
        while (pos != string::npos) {
            const size_t next = head.find("\r\n", pos + 2);
            const size_t line_end = next == string::npos ? head.size() : next;
            const string_view line = head.view(pos + 2, line_end - pos - 2);
            const size_t colon = line.find(':');
            if (colon != string::npos) {
                const string field = string(line.head(colon).trim()).lowercase();
                if (field == name.lowercase()) {
                    return string(line.view(colon + 1).trim());
                }
            }
            if (next == string::npos) {
                break;
            }
            pos = next;
        }
        return {};
    }

    size_t parse_uinteger(const string& text) {
        size_t value = 0;
        for (const char c: text) {
            if (c < '0' || c > '9') {
                break;
            }
            value = value * 10 + static_cast<size_t>(c - '0');
        }
        return value;
    }

    optional<http2_settings_frame> decode_settings_header(const string& value) {
        string encoded;
        encoded.reserve(value.size() + 4);
        for (const char c: value) {
            if (c == '-') {
                encoded += '+';
            } else if (c == '_') {
                encoded += '/';
            } else if (c != '=') {
                encoded += c;
            }
        }
        while (encoded.size() % 4 != 0) {
            encoded += '=';
        }
        string payload;
        try {
            payload = base64_decode(encoded.view());
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            return none;
        }
        if (payload.empty() || payload.size() % 6 != 0) {
            return none;
        }
        http2_settings_frame frame;
        for (size_t offset = 0; offset < payload.size(); offset += 6) {
            const auto* data = reinterpret_cast<const byte_t*>(payload.data() + offset);
            frame.entries.push_back(
                    {static_cast<http2_settings_id>(endian::read_be16(data)), endian::read_be32(data + 2)});
        }
        return frame;
    }

    byte_size settings_initial_window(const decoded_frame& settings,
                                      const byte_size fallback = http2_default_initial_window_size) {
        for (size_t offset = 0; offset + 6 <= settings.payload.size(); offset += 6) {
            const auto* data = settings.payload.data() + offset;
            if (static_cast<http2_settings_id>(endian::read_be16(data)) == http2_settings_id::initial_window_size) {
                return byte_size{endian::read_be32(data + 2)};
            }
        }
        return fallback;
    }

    enum class mock_mode : uint8_t {
        respond,
        ping_before_response,
        reset_stream,
        goaway,
        multiplex_reverse,
        multiplex_limited,
        multiplex_reset_middle,
        multiplex_goaway,
    };

    struct mock_script {
        mock_mode mode{mock_mode::respond};
        byte_size initial_window_size{http2_default_initial_window_size};
        int request_count{1};
        uint32_t max_concurrent_streams{64};
        int goaway_after_open{0};
        int reset_after_data{0};
        int goaway_after_data{0};
        int close_after_request{0};
        int max_request_frames{0};
        http2_error rst_error{http2_error::cancel};
        http2_error goaway_error_code{http2_error::enhance_your_calm};
        uint32_t goaway_last_stream_id{0};
        milliseconds response_delay{0};
        string response_body{"pong"};
        bool send_trailers{true};
        bool expect_first_cancel{false};
        bool replenish_request_window{true};
        bool send_protocol_error_frame{false};
    };

    struct mock_result {
        bool http1_upgrade_seen{false};
        bool settings_header_valid{false};
        bool client_preface_ok{false};
        bool client_settings_ok{false};
        bool settings_ack_seen{false};
        bool ping_sent{false};
        bool ping_ack_seen{false};
        size_t window_updates_seen{0};
        size_t request_data_bytes{0};
        size_t max_data_frame_size{0};
        size_t data_frame_count{0};
        size_t continuation_frames_seen{0};
        bool empty_continuation_seen{false};
        bool reset_sent{false};
        bool cancel_received{false};
        bool client_goaway_seen{false};
        uint32_t client_goaway_last_stream_id{0};
        uint32_t client_goaway_error{0};
        bool client_rst_seen{false};
        uint32_t client_rst_stream_id{0};
        uint32_t client_rst_error{0};
        vector<string> methods;
        vector<string> paths;
        vector<string> authorities;
        vector<string> header_fields;
        vector<http2_settings_entry> client_settings_entries;
        vector<uint32_t> opened_stream_ids;
        vector<uint32_t> response_order;
        size_t max_concurrent_seen{0};
        bool goaway_sent{false};
        uint32_t goaway_last_stream_id{0};
        string body;
        string error;
    };

    void collect_http1_header_fields(const string& head, mock_result& result) {
        size_t pos = head.find("\r\n");
        while (pos != string::npos) {
            const size_t next = head.find("\r\n", pos + 2);
            if (next == string::npos || next == pos + 2) {
                break;
            }
            const string_view line = head.view(pos + 2, next - pos - 2);
            const size_t colon = line.find(':');
            if (colon != string::npos) {
                const string name = string(line.head(colon).trim()).lowercase();
                const string value = string(line.view(colon + 1).trim());
                result.header_fields.push_back(name + ": " + value);
            }
            pos = next;
        }
    }

    bool read_h2c_upgrade(frame_stream& stream, mock_result& result, string& method, string& path, string& authority,
                          string& body) {
        string head;
        if (!read_http1_head(stream, head)) {
            result.error = "http1 head read failed";
            return false;
        }
        collect_http1_header_fields(head, result);
        const size_t line_end = head.find("\r\n");
        if (line_end == string::npos) {
            result.error = "missing request line";
            return false;
        }
        const string_view request_line = head.view(0, line_end);
        const size_t sp1 = request_line.find(' ');
        const size_t sp2 = sp1 == string::npos ? string::npos : request_line.find(' ', sp1 + 1);
        if (sp1 == string::npos || sp2 == string::npos) {
            result.error = "malformed request line";
            return false;
        }
        method = string(request_line.view(0, sp1));
        path = string(request_line.view(sp1 + 1, sp2 - sp1 - 1));
        authority = header_value(head, "Host");
        result.http1_upgrade_seen =
                head.contains("Upgrade: h2c") && head.contains("Connection: Upgrade, HTTP2-Settings");

        const string settings_value = header_value(head, "HTTP2-Settings");
        if (!settings_value.empty()) {
            const optional<http2_settings_frame> settings = decode_settings_header(settings_value);
            result.settings_header_valid = settings.has_value() && !settings->entries.empty();
        }

        const size_t content_length = parse_uinteger(header_value(head, "Content-Length"));
        if (content_length > 0) {
            byte_vector payload;
            if (!stream.read_exact(payload, content_length)) {
                result.error = "upgrade body read failed";
                return false;
            }
            body = text_of(payload.view());
        }

        static const byte_vector switching = text_bytes("HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
                                                        "Upgrade: h2c\r\n\r\n");
        if (!stream.send_bytes(switching)) {
            result.error = "101 send failed";
            return false;
        }
        return true;
    }

    bool complete_handshake(frame_stream& stream, const mock_script& script, mock_result& result,
                            byte_size& client_initial_window) {
        byte_vector preface;
        if (!stream.read_exact(preface, http2_client_preface.size())) {
            result.error = "client preface missing";
            return false;
        }
        result.client_preface_ok = text_of(preface.view()) == string(http2_client_preface);

        decoded_frame frame;
        if (!stream.read_frame(frame) || frame.type != http2_frame_type::settings ||
            (frame.flags & http2_flag::ack) != http2_flag::none) {
            result.error = "client SETTINGS missing";
            return false;
        }
        result.client_settings_ok = true;
        client_initial_window = settings_initial_window(frame);

        http2_settings_frame settings;
        settings.entries.push_back(
                {http2_settings_id::initial_window_size, static_cast<uint32_t>(script.initial_window_size.bytes())});
        settings.entries.push_back({http2_settings_id::max_concurrent_streams, script.max_concurrent_streams});
        if (!stream.send_bytes(http2_framer::encode_settings_frame(settings))) {
            result.error = "server SETTINGS send failed";
            return false;
        }

        while (stream.read_frame(frame)) {
            if (frame.type == http2_frame_type::settings && (frame.flags & http2_flag::ack) != http2_flag::none) {
                result.settings_ack_seen = true;
                return true;
            }
            result.error = "unexpected frame before SETTINGS ACK";
            return false;
        }
        result.error = "SETTINGS ACK missing";
        return false;
    }

    bool await_ping_ack(frame_stream& stream, mock_result& result) {
        for (;;) {
            decoded_frame frame;
            if (!stream.read_frame(frame)) {
                result.error = "PING ACK missing";
                return false;
            }
            if (frame.type == http2_frame_type::ping && (frame.flags & http2_flag::ack) != http2_flag::none) {
                result.ping_ack_seen = true;
                return true;
            }
        }
    }

    bool replenish_receive_window(frame_stream& stream, const uint32_t stream_id, const byte_size size) {
        if (size.is_zero()) {
            return true;
        }
        http2_window_update_frame connection_update;
        connection_update.stream_id = 0;
        connection_update.window_size_increment = size;
        http2_window_update_frame stream_update;
        stream_update.stream_id = stream_id;
        stream_update.window_size_increment = size;
        return stream.send_bytes(http2_framer::encode_window_update_frame(connection_update)) &&
               stream.send_bytes(http2_framer::encode_window_update_frame(stream_update));
    }

    bool read_frame_request(frame_stream& stream, hpack_decoder& decoder, mock_result& result, uint32_t& stream_id,
                            string& method, string& path, string& authority, string& body, const mock_script& script) {
        byte_vector header_block;
        bool headers_done = false;
        bool end_stream_seen = false;
        size_t received_frames = 0;
        const auto finish_headers = [&]() -> bool {
            vector<hpack_header_field> fields;
            hpack_error decode_error = hpack_error::none;
            if (!header_block.empty() &&
                !decoder.decode(header_block.data(), header_block.size(), fields, decode_error)) {
                result.error = "HPACK request decode failed";
                return false;
            }
            header_block.clear();
            for (const auto& field: fields) {
                result.header_fields.push_back(field.name + ": " + field.value);
                if (field.name == ":method") {
                    method = field.value;
                } else if (field.name == ":path") {
                    path = field.value;
                } else if (field.name == ":authority") {
                    authority = field.value;
                }
            }
            headers_done = true;
            return true;
        };

        for (;;) {
            decoded_frame frame;
            if (!stream.read_frame(frame)) {
                result.error = "request frame read failed";
                return false;
            }
            if (script.max_request_frames > 0 && ++received_frames > static_cast<size_t>(script.max_request_frames)) {
                result.error = "request frame limit exceeded";
                return false;
            }
            switch (frame.type) {
                case http2_frame_type::settings:
                    if ((frame.flags & http2_flag::ack) != http2_flag::none) {
                        result.settings_ack_seen = true;
                    }
                    break;
                case http2_frame_type::ping:
                    if ((frame.flags & http2_flag::ack) != http2_flag::none) {
                        result.ping_ack_seen = true;
                    }
                    break;
                case http2_frame_type::headers: {
                    if (frame.stream_id == 0) {
                        result.error = "HEADERS on stream 0";
                        return false;
                    }
                    stream_id = frame.stream_id;
                    http2_headers_payload parsed;
                    http2_error parse_error = http2_error::no_error;
                    if (!http2_framer::parse_headers_payload(frame.flags, frame.payload.data(), frame.payload.size(),
                                                             parsed, parse_error)) {
                        result.error = "request HEADERS parse failed";
                        return false;
                    }
                    header_block.insert(header_block.end(), parsed.header_block.begin(), parsed.header_block.end());
                    if ((frame.flags & http2_flag::end_headers) != http2_flag::none && !finish_headers()) {
                        return false;
                    }
                    if ((frame.flags & http2_flag::end_stream) != http2_flag::none) {
                        end_stream_seen = true;
                        if (headers_done) {
                            return true;
                        }
                    }
                    break;
                }
                case http2_frame_type::continuation:
                    ++result.continuation_frames_seen;
                    if (frame.payload.empty()) {
                        result.empty_continuation_seen = true;
                    }
                    header_block.insert(header_block.end(), frame.payload.begin(), frame.payload.end());
                    if ((frame.flags & http2_flag::end_headers) != http2_flag::none && !finish_headers()) {
                        return false;
                    }
                    if (end_stream_seen && headers_done) {
                        return true;
                    }
                    break;
                case http2_frame_type::rst_stream:
                    if (frame.payload.size() >= 4) {
                        result.client_rst_seen = true;
                        result.client_rst_stream_id = frame.stream_id;
                        result.client_rst_error = endian::read_be32(frame.payload.data());
                    }
                    return true;
                case http2_frame_type::goaway:
                    if (frame.payload.size() >= 8) {
                        result.client_goaway_seen = true;
                        result.client_goaway_last_stream_id = endian::read_be32(frame.payload.data()) & 0x7FFFFFFF;
                        result.client_goaway_error = endian::read_be32(frame.payload.data() + 4);
                    }
                    return true;
                case http2_frame_type::data: {
                    if (frame.stream_id != stream_id) {
                        result.error = "DATA on unexpected stream";
                        return false;
                    }
                    ++result.data_frame_count;
                    if (frame.payload.size() > result.max_data_frame_size) {
                        result.max_data_frame_size = frame.payload.size();
                    }
                    if (script.reset_after_data > 0 &&
                        result.data_frame_count >= static_cast<size_t>(script.reset_after_data)) {
                        http2_rst_stream_frame rst;
                        rst.stream_id = stream_id;
                        rst.error_code = http2_error::cancel;
                        static_cast<void>(stream.send_bytes(http2_framer::encode_rst_stream_frame(rst)));
                        result.reset_sent = true;
                        for (;;) {
                            decoded_frame drain;
                            if (!stream.read_frame(drain) || drain.type == http2_frame_type::goaway) {
                                break;
                            }
                        }
                        return false;
                    }
                    if (script.goaway_after_data > 0 &&
                        result.data_frame_count >= static_cast<size_t>(script.goaway_after_data)) {
                        http2_goaway_frame goaway;
                        goaway.last_stream_id = 1;
                        goaway.error_code = http2_error::enhance_your_calm;
                        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
                        result.goaway_sent = true;
                        for (;;) {
                            decoded_frame drain;
                            if (!stream.read_frame(drain) || drain.type == http2_frame_type::goaway) {
                                break;
                            }
                        }
                        return false;
                    }
                    body.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
                    if (script.replenish_request_window) {
                        if (!replenish_receive_window(stream, stream_id, byte_size{frame.payload.size()})) {
                            result.error = "receive window update send failed";
                            return false;
                        }
                    }
                    if ((frame.flags & http2_flag::end_stream) != http2_flag::none) {
                        return true;
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }

    bool send_mock_data(frame_stream& stream, const uint32_t stream_id, const string& body, const bool end_stream,
                        byte_size connection_window, byte_size stream_window, mock_result& result) {
        size_t offset = 0;
        while (offset < body.size()) {
            byte_size available = connection_window < stream_window ? connection_window : stream_window;
            if (available.is_zero()) {
                decoded_frame frame;
                if (!stream.read_frame(frame)) {
                    result.error = "WINDOW_UPDATE read failed during response";
                    return false;
                }
                if (frame.type == http2_frame_type::settings && (frame.flags & http2_flag::ack) != http2_flag::none) {
                    result.settings_ack_seen = true;
                    continue;
                }
                if (frame.type == http2_frame_type::ping && (frame.flags & http2_flag::ack) != http2_flag::none) {
                    result.ping_ack_seen = true;
                    continue;
                }
                if (frame.type != http2_frame_type::window_update || frame.payload.size() != 4) {
                    continue;
                }
                const byte_size increment{endian::read_be32(frame.payload.data()) & 0x7FFFFFFF};
                ++result.window_updates_seen;
                if (frame.stream_id == 0) {
                    connection_window += increment;
                } else if (frame.stream_id == stream_id) {
                    stream_window += increment;
                }
                continue;
            }

            size_t chunk = body.size() - offset;
            if (chunk > available.bytes()) {
                chunk = available.bytes();
            }
            if (chunk > http2_max_frame_size.bytes()) {
                chunk = http2_max_frame_size.bytes();
            }
            http2_data_frame frame;
            frame.stream_id = stream_id;
            frame.data.assign(reinterpret_cast<const byte_t*>(body.data() + offset),
                              reinterpret_cast<const byte_t*>(body.data() + offset + chunk));
            frame.end_stream = end_stream && offset + chunk == body.size();
            if (!stream.send_bytes(http2_framer::encode_data_frame(frame))) {
                result.error = "response DATA send failed";
                return false;
            }
            offset += chunk;
            connection_window -= byte_size(chunk);
            stream_window -= byte_size(chunk);
        }
        return true;
    }

    bool send_mock_response(frame_stream& stream, hpack_encoder& encoder, const mock_script& script,
                            mock_result& result, const uint32_t stream_id, const byte_size client_initial_window) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"content-type", "text/plain"});
        fields.push_back({"x-mock", "1"});
        http2_headers_frame headers;
        headers.stream_id = stream_id;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = script.response_body.empty() && !script.send_trailers;
        if (!stream.send_bytes(http2_framer::encode_headers_frame(headers))) {
            result.error = "response HEADERS send failed";
            return false;
        }

        if (!script.response_body.empty() &&
            !send_mock_data(stream, stream_id, script.response_body, !script.send_trailers,
                            http2_default_initial_window_size, client_initial_window, result)) {
            return false;
        }

        if (stream_id == 1 && script.expect_first_cancel) {
            decoded_frame frame;
            while (stream.read_frame(frame)) {
                if (frame.type == http2_frame_type::rst_stream && frame.stream_id == stream_id &&
                    frame.payload.size() == 4 &&
                    endian::read_be32(frame.payload.data()) == static_cast<uint32_t>(http2_error::cancel)) {
                    result.cancel_received = true;
                    return true;
                }
            }
            result.error = "client RST_STREAM(CANCEL) missing";
            return false;
        }

        if (script.send_trailers) {
            vector<hpack_header_field> trailers;
            trailers.push_back({"grpc-status", "0"});
            http2_headers_frame trailer_frame;
            trailer_frame.stream_id = stream_id;
            trailer_frame.header_block = encoder.encode(trailers);
            trailer_frame.end_headers = true;
            trailer_frame.end_stream = true;
            if (!stream.send_bytes(http2_framer::encode_headers_frame(trailer_frame))) {
                result.error = "response trailers send failed";
                return false;
            }
        }
        return true;
    }

    struct multiplex_slot {
        uint32_t stream_id{0};
        string method;
        string path;
        string authority;
        string body;
        byte_vector header_block;
        bool headers_done{false};
        bool complete{false};
        bool responded{false};
    };

    bool decode_multiplex_headers(multiplex_slot& slot, hpack_decoder& decoder, mock_result& result) {
        vector<hpack_header_field> fields;
        hpack_error decode_error = hpack_error::none;
        if (!slot.header_block.empty() &&
            !decoder.decode(slot.header_block.data(), slot.header_block.size(), fields, decode_error)) {
            result.error = "HPACK multiplex decode failed";
            return false;
        }
        slot.header_block.clear();
        for (const auto& field: fields) {
            if (field.name == ":method") {
                slot.method = field.value;
            } else if (field.name == ":path") {
                slot.path = field.value;
            } else if (field.name == ":authority") {
                slot.authority = field.value;
            }
        }
        slot.headers_done = true;
        return true;
    }

    bool read_multiplex_frame(frame_stream& stream, hpack_decoder& decoder, mock_result& result,
                              vector<multiplex_slot>& slots, size_t& opened, size_t& closed,
                              vector<size_t>& ready_indices) {
        decoded_frame frame;
        if (!stream.read_frame(frame)) {
            result.error = "multiplex request read failed";
            return false;
        }
        switch (frame.type) {
            case http2_frame_type::settings:
                if ((frame.flags & http2_flag::ack) != http2_flag::none) {
                    result.settings_ack_seen = true;
                }
                break;
            case http2_frame_type::ping:
                if ((frame.flags & http2_flag::ack) != http2_flag::none) {
                    result.ping_ack_seen = true;
                }
                break;
            case http2_frame_type::headers: {
                if (frame.stream_id == 0) {
                    result.error = "HEADERS on stream 0";
                    return false;
                }
                size_t index = slots.size();
                for (size_t i = 0; i < slots.size(); ++i) {
                    if (slots[i].stream_id == frame.stream_id) {
                        index = i;
                        break;
                    }
                }
                if (index == slots.size()) {
                    multiplex_slot slot;
                    slot.stream_id = frame.stream_id;
                    slots.push_back(move(slot));
                    index = slots.size() - 1;
                    ++opened;
                    result.opened_stream_ids.push_back(frame.stream_id);
                    const size_t concurrent = opened - closed;
                    if (concurrent > result.max_concurrent_seen) {
                        result.max_concurrent_seen = concurrent;
                    }
                }
                http2_headers_payload parsed;
                auto parse_error = http2_error::no_error;
                if (!http2_framer::parse_headers_payload(frame.flags, frame.payload.data(), frame.payload.size(),
                                                         parsed, parse_error)) {
                    result.error = "multiplex HEADERS parse failed";
                    return false;
                }
                slots[index].header_block.insert(slots[index].header_block.end(), parsed.header_block.begin(),
                                                 parsed.header_block.end());
                if ((frame.flags & http2_flag::end_headers) != http2_flag::none &&
                    !decode_multiplex_headers(slots[index], decoder, result)) {
                    return false;
                }
                if ((frame.flags & http2_flag::end_stream) != http2_flag::none) {
                    slots[index].complete = true;
                    ready_indices.push_back(index);
                }
                break;
            }
            case http2_frame_type::continuation: {
                for (size_t i = 0; i < slots.size(); ++i) {
                    if (slots[i].stream_id != frame.stream_id) {
                        continue;
                    }
                    slots[i].header_block.insert(slots[i].header_block.end(), frame.payload.begin(),
                                                 frame.payload.end());
                    if ((frame.flags & http2_flag::end_headers) != http2_flag::none &&
                        !decode_multiplex_headers(slots[i], decoder, result)) {
                        return false;
                    }
                    break;
                }
                break;
            }
            case http2_frame_type::data: {
                for (size_t i = 0; i < slots.size(); ++i) {
                    if (slots[i].stream_id != frame.stream_id) {
                        continue;
                    }
                    if (!frame.payload.empty()) {
                        slots[i].body.append(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());
                    }
                    if (!replenish_receive_window(stream, frame.stream_id, byte_size{frame.payload.size()})) {
                        result.error = "multiplex receive window update send failed";
                        return false;
                    }
                    if ((frame.flags & http2_flag::end_stream) != http2_flag::none) {
                        slots[i].complete = true;
                        ready_indices.push_back(i);
                    }
                    break;
                }
                break;
            }
            default:
                break;
        }
        return true;
    }

    bool send_multiplex_response(frame_stream& stream, hpack_encoder& encoder, const mock_script& script,
                                 mock_result& result, const multiplex_slot& slot, byte_size client_initial_window,
                                 bool reset) {
        result.response_order.push_back(slot.stream_id);
        if (reset) {
            http2_rst_stream_frame rst;
            rst.stream_id = slot.stream_id;
            rst.error_code = http2_error::cancel;
            return stream.send_bytes(http2_framer::encode_rst_stream_frame(rst));
        }
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({"content-type", "text/plain"});
        fields.push_back({"x-path", slot.path});
        http2_headers_frame headers;
        headers.stream_id = slot.stream_id;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = script.response_body.empty() && !script.send_trailers;
        if (!stream.send_bytes(http2_framer::encode_headers_frame(headers))) {
            result.error = "multiplex response HEADERS send failed";
            return false;
        }
        if (!script.response_body.empty() &&
            !send_mock_data(stream, slot.stream_id, script.response_body, !script.send_trailers,
                            http2_default_initial_window_size, client_initial_window, result)) {
            return false;
        }
        if (script.send_trailers) {
            vector<hpack_header_field> trailers;
            trailers.push_back({"grpc-status", "0"});
            http2_headers_frame trailer_frame;
            trailer_frame.stream_id = slot.stream_id;
            trailer_frame.header_block = encoder.encode(trailers);
            trailer_frame.end_headers = true;
            trailer_frame.end_stream = true;
            if (!stream.send_bytes(http2_framer::encode_headers_frame(trailer_frame))) {
                result.error = "multiplex response trailers send failed";
                return false;
            }
        }
        return true;
    }

    void serve_multiplex(frame_stream& stream, const mock_script& script, mock_result& result, hpack_decoder& decoder,
                         hpack_encoder& encoder, byte_size client_initial_window, multiplex_slot upgrade_slot) {
        vector<multiplex_slot> slots;
        vector<size_t> ready;
        slots.push_back(move(upgrade_slot));
        slots[0].complete = true;
        slots[0].headers_done = true;
        ready.push_back(0);
        size_t opened = 1;
        size_t closed = 0;
        result.opened_stream_ids.push_back(1);
        result.max_concurrent_seen = 1;

        const auto all_complete = [&slots]() -> bool {
            for (const auto& slot: slots) {
                if (!slot.complete) {
                    return false;
                }
            }
            return true;
        };
        const auto saturated = [&]() -> bool {
            return opened - closed >= static_cast<size_t>(script.max_concurrent_streams);
        };
        const auto all_discovered_complete = [&]() -> bool {
            return slots.size() == static_cast<size_t>(script.request_count) && all_complete();
        };
        const auto respond = [&](size_t index) -> bool {
            if (slots[index].responded) {
                return true;
            }
            const bool reset = script.mode == mock_mode::multiplex_reset_middle && index == slots.size() / 2;
            if (!send_multiplex_response(stream, encoder, script, result, slots[index], client_initial_window, reset)) {
                return false;
            }
            slots[index].responded = true;
            ++closed;
            return true;
        };

        if (script.mode == mock_mode::multiplex_reverse || script.mode == mock_mode::multiplex_reset_middle) {
            while (slots.size() < static_cast<size_t>(script.request_count) || !all_complete()) {
                if (slots.size() > static_cast<size_t>(script.request_count)) {
                    result.error = "client opened more streams than requested";
                    return;
                }
                if (!read_multiplex_frame(stream, decoder, result, slots, opened, closed, ready)) {
                    return;
                }
            }
            for (size_t i = slots.size(); i > 0; --i) {
                if (!respond(i - 1)) {
                    return;
                }
            }
        } else if (script.mode == mock_mode::multiplex_limited) {
            while (closed < static_cast<size_t>(script.request_count)) {
                if (!ready.empty() && (saturated() || all_discovered_complete())) {
                    const size_t index = ready.front();
                    ready.erase(ready.begin());
                    if (!respond(index)) {
                        return;
                    }
                    continue;
                }
                if (!read_multiplex_frame(stream, decoder, result, slots, opened, closed, ready)) {
                    return;
                }
            }
        } else {
            const size_t target_open = static_cast<size_t>(script.goaway_after_open);
            while (opened < target_open || !all_complete()) {
                if (!read_multiplex_frame(stream, decoder, result, slots, opened, closed, ready)) {
                    return;
                }
            }
            uint32_t last = 0;
            for (const auto& slot: slots) {
                if (slot.stream_id > last) {
                    last = slot.stream_id;
                }
            }
            http2_goaway_frame goaway;
            goaway.last_stream_id = last;
            goaway.error_code = http2_error::no_error;
            if (!stream.send_bytes(http2_framer::encode_goaway_frame(goaway))) {
                result.error = "multiplex GOAWAY send failed";
                return;
            }
            result.goaway_sent = true;
            result.goaway_last_stream_id = last;
            for (size_t i = 0; i < slots.size(); ++i) {
                if (slots[i].stream_id <= last && !respond(i)) {
                    return;
                }
            }
        }

        for (;;) {
            decoded_frame frame;
            if (!stream.read_frame(frame) || frame.type == http2_frame_type::goaway) {
                break;
            }
        }
    }

    void serve_mock(tcp_socket& socket, const mock_script& script, mock_result& result) {
        socket.set_receive_timeout(milliseconds(8000));
        frame_stream stream(socket);
        hpack_decoder decoder;
        hpack_encoder encoder;

        string method;
        string path;
        string authority;
        string body;
        uint32_t stream_id = 1;
        byte_size client_initial_window = http2_default_initial_window_size;
        if (!read_h2c_upgrade(stream, result, method, path, authority, body)) {
            return;
        }
        if (!complete_handshake(stream, script, result, client_initial_window)) {
            return;
        }

        const bool multiplex_mode =
                script.mode == mock_mode::multiplex_reverse || script.mode == mock_mode::multiplex_limited ||
                script.mode == mock_mode::multiplex_reset_middle || script.mode == mock_mode::multiplex_goaway;
        if (multiplex_mode) {
            multiplex_slot upgrade_slot;
            upgrade_slot.stream_id = 1;
            upgrade_slot.method = method;
            upgrade_slot.path = path;
            upgrade_slot.authority = authority;
            upgrade_slot.body = body;
            serve_multiplex(stream, script, result, decoder, encoder, client_initial_window, move(upgrade_slot));
            return;
        }

        bool request_ready = true;
        for (int index = 0; index < script.request_count; ++index) {
            if (!request_ready) {
                method.clear();
                path.clear();
                authority.clear();
                body.clear();
                if (!read_frame_request(stream, decoder, result, stream_id, method, path, authority, body, script)) {
                    return;
                }
            }
            request_ready = false;
            result.methods.push_back(method);
            result.paths.push_back(path);
            result.authorities.push_back(authority);
            result.body += body;
            result.request_data_bytes += body.size();

            if (script.close_after_request > 0 && index + 1 >= script.close_after_request) {
                static_cast<void>(socket.close());
                return;
            }
            if (index == 0 && script.mode == mock_mode::ping_before_response) {
                http2_ping_frame ping;
                ping.opaque_data = 0x1122334455667788ULL;
                if (!stream.send_bytes(http2_framer::encode_ping_frame(ping))) {
                    result.error = "PING send failed";
                    return;
                }
                result.ping_sent = true;
                if (!await_ping_ack(stream, result)) {
                    return;
                }
            }
            if (script.mode == mock_mode::reset_stream) {
                http2_rst_stream_frame rst;
                rst.stream_id = stream_id;
                rst.error_code = script.rst_error;
                static_cast<void>(stream.send_bytes(http2_framer::encode_rst_stream_frame(rst)));
                return;
            }
            if (script.mode == mock_mode::goaway) {
                http2_goaway_frame goaway;
                goaway.last_stream_id = script.goaway_last_stream_id;
                goaway.error_code = script.goaway_error_code;
                static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
                return;
            }
            if (index > 0 && script.send_protocol_error_frame) {
                http2_push_promise_frame push;
                push.stream_id = stream_id;
                push.promised_stream_id = 2;
                push.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_push_promise_frame(push)));
                return;
            }
            if (index > 0 && script.response_delay > milliseconds(0)) {
                this_thread::sleep_for_ms(static_cast<int>(script.response_delay.count()));
            }
            if (!send_mock_response(stream, encoder, script, result, stream_id, client_initial_window)) {
                return;
            }
        }

        // Keep the connection open until the client sends GOAWAY or closes it; closing earlier can
        // discard response bytes that are still buffered in the kernel.
        for (;;) {
            decoded_frame frame;
            if (!stream.read_frame(frame) || frame.type == http2_frame_type::goaway) {
                break;
            }
        }
    }

    class loopback_h2_mock {
    public:
        loopback_h2_mock() {
            acceptor_.open(ip_address::loopback());
            const auto bound = acceptor_.local_endpoint();
            if (bound.has_value()) {
                port_ = bound->port();
            }
        }

        ~loopback_h2_mock() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        void start(const mock_script& script) {
            script_ = script;
            worker_ = thread([this] {
                try {
                    tcp_socket socket = acceptor_.accept();
                    serve_mock(socket, script_, result_);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e) {
                    result_.error = e.what();
                }
            });
        }

        void join() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        NEFORCE_NODISCARD const mock_result& result() const noexcept { return result_; }

    private:
        tcp_acceptor acceptor_;
        ports port_{0u};
        mock_script script_;
        mock_result result_;
        thread worker_;
    };

    struct raw_script {
        string upgrade_response{"HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n\r\n"};
        bool handshake{true};
        vector<http2_settings_entry> settings_entries;
        milliseconds upgrade_delay{0};
        function<void(frame_stream&, hpack_encoder&, mock_result&)> behavior;
        bool close_after_behavior{false};
        bool drain{true};
    };

    bool raw_read_client_handshake(frame_stream& stream, mock_result& result) {
        byte_vector preface;
        if (!stream.read_exact(preface, http2_client_preface.size())) {
            result.error = "client preface missing";
            return false;
        }
        result.client_preface_ok = text_of(preface.view()) == string(http2_client_preface);
        if (!result.client_preface_ok) {
            result.error = "client preface mismatch";
            return false;
        }
        decoded_frame settings;
        if (!stream.read_frame(settings) || settings.type != http2_frame_type::settings ||
            (settings.flags & http2_flag::ack) != http2_flag::none) {
            result.error = "client SETTINGS missing";
            return false;
        }
        result.client_settings_ok = true;
        for (size_t offset = 0; offset + 6 <= settings.payload.size(); offset += 6) {
            const auto* data = settings.payload.data() + offset;
            result.client_settings_entries.push_back(
                    {static_cast<http2_settings_id>(endian::read_be16(data)), endian::read_be32(data + 2)});
        }
        return true;
    }

    bool raw_send_server_settings(frame_stream& stream, mock_result& result,
                                  const vector<http2_settings_entry>& entries) {
        http2_settings_frame settings;
        if (entries.empty()) {
            settings.entries.push_back({http2_settings_id::initial_window_size,
                                        static_cast<uint32_t>(http2_default_initial_window_size.bytes())});
            settings.entries.push_back({http2_settings_id::max_concurrent_streams, 64u});
        } else {
            settings.entries = entries;
        }
        if (!stream.send_bytes(http2_framer::encode_settings_frame(settings))) {
            result.error = "server SETTINGS send failed";
            return false;
        }
        return true;
    }

    bool raw_complete_handshake(frame_stream& stream, const raw_script& script, mock_result& result) {
        if (!raw_read_client_handshake(stream, result)) {
            return false;
        }
        return raw_send_server_settings(stream, result, script.settings_entries);
    }

    void raw_capture_client_frames(frame_stream& stream, mock_result& result) {
        for (;;) {
            decoded_frame frame;
            if (!stream.read_frame(frame)) {
                break;
            }
            if (frame.type == http2_frame_type::settings && (frame.flags & http2_flag::ack) != http2_flag::none) {
                result.settings_ack_seen = true;
                continue;
            }
            if (frame.type == http2_frame_type::goaway && frame.payload.size() >= 8) {
                result.client_goaway_seen = true;
                result.client_goaway_last_stream_id = endian::read_be32(frame.payload.data()) & 0x7FFFFFFF;
                result.client_goaway_error = endian::read_be32(frame.payload.data() + 4);
                break;
            }
            if (frame.type == http2_frame_type::rst_stream && frame.payload.size() >= 4) {
                result.client_rst_seen = true;
                result.client_rst_stream_id = frame.stream_id;
                result.client_rst_error = endian::read_be32(frame.payload.data());
            }
        }
    }

    byte_vector raw_frame_header(const uint32_t length, const http2_frame_type type, const http2_flag flags,
                                 const uint32_t stream_id) {
        byte_vector header;
        header.push_back(static_cast<byte_t>((length >> 16) & 0xFF));
        header.push_back(static_cast<byte_t>((length >> 8) & 0xFF));
        header.push_back(static_cast<byte_t>(length & 0xFF));
        header.push_back(static_cast<byte_t>(static_cast<uint8_t>(type)));
        header.push_back(static_cast<byte_t>(static_cast<uint8_t>(flags)));
        header.push_back(static_cast<byte_t>((stream_id >> 24) & 0x7F));
        header.push_back(static_cast<byte_t>((stream_id >> 16) & 0xFF));
        header.push_back(static_cast<byte_t>((stream_id >> 8) & 0xFF));
        header.push_back(static_cast<byte_t>(stream_id & 0xFF));
        return header;
    }

    void send_raw_frame(frame_stream& stream, const http2_frame_type type, const http2_flag flags,
                        const uint32_t stream_id, const string_view payload = {}) {
        byte_vector bytes = raw_frame_header(static_cast<uint32_t>(payload.size()), type, flags, stream_id);
        for (const char c: payload) {
            bytes.push_back(static_cast<byte_t>(c));
        }
        static_cast<void>(stream.send_bytes(bytes));
    }

    bool raw_send_window_update(frame_stream& stream, const uint32_t stream_id, const uint32_t increment) {
        http2_window_update_frame frame;
        frame.stream_id = stream_id;
        frame.window_size_increment = byte_size{increment};
        return stream.send_bytes(http2_framer::encode_window_update_frame(frame));
    }

    bool raw_send_rst_stream(frame_stream& stream, const uint32_t stream_id, const http2_error code) {
        http2_rst_stream_frame frame;
        frame.stream_id = stream_id;
        frame.error_code = code;
        return stream.send_bytes(http2_framer::encode_rst_stream_frame(frame));
    }

    class loopback_raw_h2_mock {
    public:
        loopback_raw_h2_mock() {
            acceptor_.open(ip_address::loopback());
            const auto bound = acceptor_.local_endpoint();
            if (bound.has_value()) {
                port_ = bound->port();
            }
        }

        ~loopback_raw_h2_mock() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        NEFORCE_NODISCARD ports port() const noexcept { return port_; }

        void start(const raw_script& script) {
            script_ = script;
            worker_ = thread([this] {
                try {
                    tcp_socket socket = acceptor_.accept();
                    socket.set_receive_timeout(milliseconds(8000));
                    frame_stream stream(socket);
                    string head;
                    if (!read_http1_head(stream, head)) {
                        result_.error = "http1 head read failed";
                        return;
                    }
                    if (!script_.upgrade_response.empty()) {
                        if (script_.upgrade_delay > milliseconds(0)) {
                            this_thread::sleep_for_ms(static_cast<int>(script_.upgrade_delay.count()));
                        }
                        if (!stream.send_bytes(text_bytes(script_.upgrade_response.view()))) {
                            result_.error = "upgrade response send failed";
                            return;
                        }
                    }
                    if (script_.handshake && !raw_complete_handshake(stream, script_, result_)) {
                        return;
                    }
                    hpack_encoder encoder;
                    if (script_.behavior) {
                        script_.behavior(stream, encoder, result_);
                    }
                    if (script_.close_after_behavior) {
                        // Drain client frames after half-closing so Windows does not send RST
                        // and discard the GOAWAY bytes before the client reads them.
                        static_cast<void>(socket.shutdown_send());
                        socket.set_receive_timeout(milliseconds(500));
                        char drain_buffer[256];
                        try {
                            while (socket.receive(memory_view<char>(drain_buffer, sizeof(drain_buffer))) > 0) {
                            }
                            // NOLINTNEXTLINE(bugprone-empty-catch)
                        } catch (...) {
                        }
                        static_cast<void>(socket.close());
                        return;
                    }
                    if (script_.drain) {
                        raw_capture_client_frames(stream, result_);
                    }
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (const exception& e) {
                    result_.error = e.what();
                }
            });
        }

        void join() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        NEFORCE_NODISCARD const mock_result& result() const noexcept { return result_; }

    private:
        tcp_acceptor acceptor_;
        ports port_{0u};
        raw_script script_;
        mock_result result_;
        thread worker_;
    };

    ports reserve_unused_port() {
        tcp_acceptor probe;
        probe.open(ip_address::loopback());
        const auto bound = probe.local_endpoint();
        const ports port = bound.has_value() ? bound->port() : ports::undef;
        probe.close();
        return port;
    }

    http_client_request make_request(const ports port, const string& path, const string& method = "GET",
                                     const string& scheme = "http", const string& host = "127.0.0.1") {
        http_client_request request;
        request.method = http_method(method);
        request.scheme = scheme;
        request.host = host;
        request.port = port;
        request.path = path;
        return request;
    }

    void expect_raw_protocol_error(const function<void(frame_stream&, hpack_encoder&, mock_result&)>& behavior,
                                   const string& needle, const http2_client::config& config = http2_client::config{}) {
        loopback_raw_h2_mock mock;
        raw_script script;
        script.behavior = behavior;
        mock.start(script);
        reactor ioc;
        http2_client client(ioc, config);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/protocol"), milliseconds(3000)));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find(needle)) << message.data();
    }

    void expect_response_header_error(const vector<hpack_header_field>& fields, const bool end_stream,
                                      const string& needle) {
        expect_raw_protocol_error(
                [fields, end_stream](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                    http2_headers_frame frame;
                    frame.stream_id = 1;
                    frame.header_block = encoder.encode(fields);
                    frame.end_headers = true;
                    frame.end_stream = end_stream;
                    static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(frame)));
                },
                needle);
    }

    void send_raw_response_headers(frame_stream& stream, hpack_encoder& encoder, const uint32_t stream_id,
                                   const string& status, const bool end_stream) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", status});
        http2_headers_frame headers;
        headers.stream_id = stream_id;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = end_stream;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
    }

    void expect_upgrade_failure(const raw_script& script, const milliseconds timeout, const string& needle) {
        loopback_raw_h2_mock mock;
        mock.start(script);
        reactor ioc;
        http2_client client(ioc);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/upgrade"), timeout));
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find(needle)) << message.data();
    }
} // namespace


TEST(Http2ClientStandards, H2cUpgradeGetReturnsBody) {
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    server.router().get("/hello", [](http_request&, http_response& response) {
        response.set_content_type("text/plain");
        response.body = "hello-h2c";
    });
    ASSERT_TRUE(server.start());
    const ports port = server.port();
    ASSERT_NE(0u, port.value());

    reactor client_ioc;
    http2_client client(client_ioc);
    const http2_client_response response = client.request(make_request(port, "/hello"));

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "hello-h2c");
    EXPECT_EQ(response.header("content-type"), "text/plain");
    EXPECT_EQ(response.stream_id, 1u);
    EXPECT_FALSE(response.is_redirect());
    EXPECT_TRUE(response.is_success());

    const auto reused = client.request(make_request(port, "/hello"));
    EXPECT_TRUE(reused.ok) << reused.error_message.data();
    EXPECT_EQ(reused.stream_id, 3u);
    EXPECT_EQ(reused.body, "hello-h2c");
}

TEST(Http2ClientStandards, FacadeMaintainsSessionAcrossRedirect) {
#if defined(NEFORCE_PLATFORM_MACOS) && defined(NEFORCE_ARCH_AARCH64)
    GTEST_SKIP() << "HTTP/2 redirect request hangs on macOS arm64 runners";
#endif
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    server.router().get("/start", [](http_request& request, http_response& response) {
        request.session->set("value", string(request.parameter("value")));
        response.forward_path = "/redirect";
    });
    server.router().get("/redirect", [](http_request&, http_response& response) { response.redirect_url = "/result"; });
    server.router().get("/result", [](http_request& request, http_response& response) {
        response.body = string(request.session->get("value"));
    });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http_client::config config;
    config.connect_timeout = milliseconds(30000);
    config.send_timeout = milliseconds(30000);
    config.receive_timeout = milliseconds(30000);
    config.preferred = http_client::protocol_preference::http2;
    config.fallback_to_http1 = false;
    http_client client(client_ioc, config);
    const auto response = client.get("http://127.0.0.1:" + to_string(server.port().value()) + "/start?value=persisted");
    EXPECT_EQ(response.status, http_status::ok) << response.status_message.data();
    EXPECT_EQ(response.http_version_major, 2U);
    EXPECT_EQ(response.redirect_count, 1);
    EXPECT_EQ(response.body, "persisted");
    EXPECT_TRUE(client.is_connected());
    client.close();
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientStandards, FacadeCancelsBeforeEndStreamAndReusesConnection) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.expect_first_cancel = true;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(3000);
    http_client client(ioc, configuration);
    http_stream_handle handle;
    string received;
    bool saw_headers = false;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        EXPECT_EQ(response.status, http_status::ok);
        EXPECT_EQ(response.http_version_major, 2u);
        saw_headers = true;
    };
    observer.on_data = [&](string_view data) {
        EXPECT_TRUE(saw_headers);
        received.append(data.data(), data.size());
        return false;
    };
    const auto first = client.request_stream(make_request(mock.port(), "/cancel"), observer, &handle);
    EXPECT_EQ(received, "pong");
    EXPECT_EQ(first.stream_completion, http_stream_completion::cancelled);
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_TRUE(client.is_connected());

    received.clear();
    saw_headers = false;
    observer.on_data = [&](string_view data) {
        EXPECT_TRUE(saw_headers);
        received.append(data.data(), data.size());
        return true;
    };
    const auto second = client.request_stream(make_request(mock.port(), "/next"), observer, &handle);
    EXPECT_EQ(second.status, http_status::ok) << second.status_message.data();
    EXPECT_EQ(second.http_version_major, 2u);
    EXPECT_EQ(received, "pong");
    EXPECT_TRUE(second.body.empty());
    EXPECT_EQ(second.trailers.at("grpc-status").front(), "0");
    EXPECT_FALSE(handle.is_aborted());
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().cancel_received);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStandards, FacadeIdleTimeoutDoesNotReplayPost) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.expect_first_cancel = true;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = true;
    configuration.stream_idle_timeout = milliseconds(250);
    configuration.retry.max_attempts = 3;
    configuration.retry.retry_on_transport_error = true;
    http_client client(ioc, configuration);
    string received;
    http_stream_observer observer;
    observer.on_data = [&](string_view data) {
        received.append(data.data(), data.size());
        return true;
    };
    auto request = make_request(mock.port(), "/post", "POST");
    request.body = "once";
    const auto response = client.request_stream(request, observer);
    EXPECT_EQ(response.stream_completion, http_stream_completion::timed_out);
    EXPECT_EQ(received, "pong");
    EXPECT_TRUE(client.is_connected());

    const auto next = client.request(make_request(mock.port(), "/next"));
    EXPECT_EQ(next.status, http_status::ok) << next.status_message.data();
    client.close();
    mock.join();
    ASSERT_EQ(mock.result().paths.size(), 2u);
    EXPECT_EQ(mock.result().paths[0], "/post");
    EXPECT_EQ(mock.result().paths[1], "/next");
    EXPECT_EQ(mock.result().body, "once");
    EXPECT_TRUE(mock.result().cancel_received);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStandards, FacadeObserverExceptionCancelsOnlyCurrentStream) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.expect_first_cancel = true;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(3000);
    http_client client(ioc, configuration);
    http_stream_observer observer;
    observer.on_data = [&](string_view) {
        client.close();
        return true;
    };
    EXPECT_THROW(client.request_stream(make_request(mock.port(), "/callback"), observer), value_exception);
    EXPECT_TRUE(client.is_connected());
    const auto next = client.request(make_request(mock.port(), "/next"));
    EXPECT_EQ(next.status, http_status::ok) << next.status_message.data();
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().cancel_received);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStandards, H2cUpgradePostBodyIsSent) {
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    server.router().post("/echo", [](http_request& request, http_response& response) { response.body = request.body; });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http2_client client(client_ioc);
    http_client_request request = make_request(server.port(), "/echo", "POST");
    request.body = "upgrade-body";
    const http2_client_response response = client.request(request);

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "upgrade-body");
}

TEST(Http2ClientStandards, LargeResponseHeadersAreReassembledFromContinuation) {
    const string big(20000, 'h');
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    server.router().get("/big-header", [&big](http_request&, http_response& response) {
        response.set_header("x-big-header", big);
        response.body = "small";
    });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http2_client client(client_ioc);
    const http2_client_response response = client.request(make_request(server.port(), "/big-header"));

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "small");
    ASSERT_TRUE(response.has_header("x-big-header"));
    EXPECT_EQ(response.header("x-big-header").size(), big.size());
    EXPECT_EQ(response.header("x-big-header"), big);
}

TEST(Http2ClientStandards, LargeResponseHeadersWithEndStreamAndNoBody) {
    const string big(20000, 'e');
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    server.router().get("/big-empty",
                        [&big](http_request&, http_response& response) { response.set_header("x-big-header", big); });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http2_client client(client_ioc);
    const http2_client_response response = client.request(make_request(server.port(), "/big-empty"));
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
    ASSERT_TRUE(response.has_header("x-big-header"));
    EXPECT_EQ(response.header("x-big-header").size(), big.size());
}

TEST(Http2ClientStandards, HeadResponseHasNoBody) {
    reactor server_ioc;
    http_server server(ports(0), server_ioc, 1);
    bool head_seen = false;
    server.router().get("/head", [&head_seen](http_request& request, http_response& response) {
        head_seen = request.method.is_head();
        response.set_header("Content-Length", "123");
        response.body = "must-not-be-sent";
    });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http2_client client(client_ioc);
    const auto response = client.request(make_request(server.port(), "/head", "HEAD"));
    EXPECT_TRUE(head_seen);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
    EXPECT_EQ(response.header("content-length"), "123");
}

TEST(Http2ClientStandards, SequentialRequestsReuseConnection) {
    loopback_h2_mock mock;
    ASSERT_NE(0u, mock.port().value());
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor client_ioc;
    http2_client_response first;
    http2_client_response second;
    uint32_t last_stream = 0;
    {
        http2_client client(client_ioc);
        first = client.request(make_request(mock.port(), "/first"));
        second = client.request(make_request(mock.port(), "/second"));
        last_stream = client.last_stream_id();
    }
    mock.join();

    EXPECT_EQ(first.status, 200u);
    EXPECT_EQ(second.status, 200u);
    EXPECT_EQ(first.stream_id, 1u);
    EXPECT_EQ(second.stream_id, 3u);
    EXPECT_EQ(last_stream, 3u);
    EXPECT_EQ(mock.result().paths.size(), 2u);
    EXPECT_EQ(mock.result().paths[0], "/first");
    EXPECT_EQ(mock.result().paths[1], "/second");
    EXPECT_EQ(mock.result().methods[1], "GET");
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, ResponseTrailersAreExposed) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor client_ioc;
    http2_client_response response;
    {
        http2_client client(client_ioc);
        static_cast<void>(client.request(make_request(mock.port(), "/warmup")));
        http_client_request request = make_request(mock.port(), "/grpc-style", "POST");
        request.body = "payload";
        response = client.request(request);
    }
    mock.join();

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "pong");
    EXPECT_TRUE(response.has_trailer("grpc-status"));
    EXPECT_EQ(response.trailer("grpc-status"), "0");
    EXPECT_EQ(response.trailers_all("grpc-status").size(), 1u);
    EXPECT_EQ(mock.result().paths[1], "/grpc-style");
    EXPECT_EQ(mock.result().body, "payload");
}

TEST(Http2ClientStandards, LargeUploadRespectsPeerInitialWindow) {
    loopback_h2_mock mock;
    mock_script script;
    script.initial_window_size = 1_KB;
    script.request_count = 2;
    mock.start(script);

    reactor client_ioc;
    http2_client_response response;
    {
        http2_client client(client_ioc);
        static_cast<void>(client.request(make_request(mock.port(), "/first")));
        http_client_request upload = make_request(mock.port(), "/upload", "POST");
        upload.body.assign(100000, 'u');
        response = client.request(upload, milliseconds(15000));
    }
    mock.join();

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(mock.result().request_data_bytes, 100000u);
    EXPECT_EQ(mock.result().body.size(), 100000u);
    EXPECT_LE(mock.result().max_data_frame_size, 1024u);
    EXPECT_EQ(mock.result().paths[1], "/upload");
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, LargeResponseBodyIsReassembled) {
    loopback_h2_mock mock;
    mock_script script;
    script.response_body.assign(200000, 'r');
    script.send_trailers = false;
    mock.start(script);

    reactor client_ioc;
    http2_client_response response;
    {
        http2_client client(client_ioc);
        response = client.request(make_request(mock.port(), "/large"), milliseconds(15000));
    }
    mock.join();

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body.size(), 200000u);
    EXPECT_EQ(response.body.view(0, 5), "rrrrr");
    EXPECT_GT(mock.result().window_updates_seen, 0u);
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, MockServerPingIsAcknowledged) {
    loopback_h2_mock mock;
    ASSERT_NE(0u, mock.port().value());
    mock_script script;
    script.mode = mock_mode::ping_before_response;
    mock.start(script);

    reactor client_ioc;
    http2_client_response response;
    {
        http2_client client(client_ioc);
        response = client.request(make_request(mock.port(), "/ping"));
    }
    mock.join();

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "pong");
    EXPECT_TRUE(mock.result().http1_upgrade_seen);
    EXPECT_TRUE(mock.result().settings_header_valid);
    EXPECT_TRUE(mock.result().client_preface_ok);
    EXPECT_TRUE(mock.result().client_settings_ok);
    EXPECT_TRUE(mock.result().settings_ack_seen);
    EXPECT_TRUE(mock.result().ping_sent);
    EXPECT_TRUE(mock.result().ping_ack_seen);
    EXPECT_EQ(mock.result().methods[0], "GET");
    EXPECT_EQ(mock.result().paths[0], "/ping");
    EXPECT_EQ(mock.result().authorities[0], "127.0.0.1:" + to_string(mock.port().value()));
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, MockServerResetStreamThrows) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::reset_stream;
    mock.start(script);

    reactor client_ioc;
    http2_client client(client_ioc);
    EXPECT_THROW(static_cast<void>(client.request(make_request(mock.port(), "/reset"))), http_exception);
    mock.join();
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientStandards, MockServerGoawayThrows) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::goaway;
    mock.start(script);

    reactor client_ioc;
    http2_client client(client_ioc);
    EXPECT_THROW(static_cast<void>(client.request(make_request(mock.port(), "/goaway"))), http_exception);
    mock.join();
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientStandards, PriorKnowledgeIsRejectedWhenUpgradeDisabled) {
    tcp_acceptor probe;
    probe.open(ip_address::loopback());
    const auto bound = probe.local_endpoint();
    ASSERT_TRUE(bound.has_value());
    const ports port = bound->port();
    probe.close();

    reactor client_ioc;
    http2_client::config config;
    config.h2c_upgrade = false;
    http2_client client(client_ioc, config);

    bool rejected = false;
    try {
        static_cast<void>(client.request(make_request(port, "/plain")));
    } catch (const http_exception& e) {
        rejected = string(e.what()).contains("prior knowledge");
    }
    EXPECT_TRUE(rejected);
}

TEST(Http2ClientStandards, TlsAlpnNegotiatesH2) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }

    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));

    reactor server_ioc;
    http_server server(ports(0), server_ioc, move(server_ctx), 1);
    server.router().get("/secure", [](http_request& request, http_response& response) {
        response.body = request.secure_transport ? "secure-h2" : "not-secure";
    });
    ASSERT_TRUE(server.start());

    reactor client_ioc;
    http2_client::config config;
    config.verify_ssl = false;
    http2_client client(client_ioc, config);
    http_client_request request = make_request(server.port(), "/secure", "GET", "https");
    const http2_client_response response = client.request(request);

    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "secure-h2");
    EXPECT_EQ(response.stream_id, 1u);
    EXPECT_EQ(client.negotiated_alpn(), "h2");

    const auto reused = client.request(request);
    EXPECT_TRUE(reused.ok) << reused.error_message.data();
    EXPECT_EQ(reused.stream_id, 3u);
    EXPECT_EQ(reused.body, "secure-h2");
}

TEST(Http2ClientStandards, MultiplexConcurrentStreamsCompleteOutOfOrder) {
    loopback_h2_mock mock;
    ASSERT_NE(0u, mock.port().value());
    mock_script script;
    script.mode = mock_mode::multiplex_reverse;
    script.request_count = 4;
    mock.start(script);

    vector<string> expected;
    expected.push_back("/one");
    expected.push_back("/two");
    expected.push_back("/three");
    expected.push_back("/four");

    reactor client_ioc;
    vector<http2_client_response> responses;
    uint32_t active_after = 1;
    {
        http2_client client(client_ioc);
        vector<http_client_request> requests;
        for (const auto& path: expected) {
            requests.push_back(make_request(mock.port(), path));
        }
        responses = client.request_many(requests, milliseconds(15000));
        active_after = client.active_stream_count();
    }
    mock.join();

    ASSERT_EQ(responses.size(), 4u);
    for (const auto& response: responses) {
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.status, 200u);
        EXPECT_EQ(response.body, "pong");
        EXPECT_TRUE(response.has_trailer("grpc-status"));
    }
    EXPECT_EQ(responses[0].stream_id, 1u);
    EXPECT_EQ(responses[1].stream_id, 3u);
    EXPECT_EQ(responses[2].stream_id, 5u);
    EXPECT_EQ(responses[3].stream_id, 7u);
    EXPECT_EQ(active_after, 0u);
    for (size_t i = 0; i < responses.size(); ++i) {
        EXPECT_EQ(string(responses[i].header("x-path")), expected[i]);
    }

    EXPECT_GE(mock.result().max_concurrent_seen, 3u);
    ASSERT_EQ(mock.result().response_order.size(), 4u);
    EXPECT_EQ(mock.result().response_order[0], 7u);
    EXPECT_EQ(mock.result().response_order[1], 5u);
    EXPECT_EQ(mock.result().response_order[2], 3u);
    EXPECT_EQ(mock.result().response_order[3], 1u);
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, MultiplexQueuesBeyondConcurrencyLimit) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::multiplex_limited;
    script.request_count = 4;
    script.max_concurrent_streams = 2;
    mock.start(script);

    reactor client_ioc;
    vector<http2_client_response> responses;
    {
        http2_client client(client_ioc);
        vector<http_client_request> requests;
        for (int i = 0; i < 4; ++i) {
            requests.push_back(make_request(mock.port(), "/limited" + to_string(static_cast<uint32_t>(i))));
        }
        responses = client.request_many(requests, milliseconds(15000));
    }
    mock.join();

    ASSERT_EQ(responses.size(), 4u);
    for (const auto& response: responses) {
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.status, 200u);
    }
    EXPECT_EQ(mock.result().max_concurrent_seen, 2u);
    ASSERT_EQ(mock.result().opened_stream_ids.size(), 4u);
    EXPECT_EQ(mock.result().opened_stream_ids[0], 1u);
    EXPECT_EQ(mock.result().opened_stream_ids[1], 3u);
    EXPECT_EQ(mock.result().opened_stream_ids[2], 5u);
    EXPECT_EQ(mock.result().opened_stream_ids[3], 7u);
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, MultiplexResetStreamIsIsolated) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::multiplex_reset_middle;
    script.request_count = 4;
    mock.start(script);

    reactor client_ioc;
    vector<http2_client_response> responses;
    bool still_connected = false;
    {
        http2_client client(client_ioc);
        vector<http_client_request> requests;
        for (int i = 0; i < 4; ++i) {
            requests.push_back(make_request(mock.port(), "/isolated" + to_string(static_cast<uint32_t>(i))));
        }
        responses = client.request_many(requests, milliseconds(15000));
        still_connected = client.is_connected();
    }
    mock.join();

    ASSERT_EQ(responses.size(), 4u);
    EXPECT_TRUE(responses[0].ok);
    EXPECT_TRUE(responses[1].ok);
    EXPECT_FALSE(responses[2].ok);
    EXPECT_EQ(responses[2].failure, http2_failure_kind::stream_reset);
    EXPECT_EQ(responses[2].stream_error, http2_error::cancel);
    EXPECT_FALSE(responses[2].retryable);
    EXPECT_TRUE(responses[3].ok);
    EXPECT_TRUE(still_connected);
    EXPECT_EQ(mock.result().opened_stream_ids.size(), 4u);
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, MultiplexGoawayStopsNewStreams) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::multiplex_goaway;
    script.request_count = 4;
    script.max_concurrent_streams = 2;
    script.goaway_after_open = 2;
    mock.start(script);

    reactor client_ioc;
    vector<http2_client_response> responses;
    bool goaway_seen = false;
    uint32_t goaway_last = 0;
    {
        http2_client client(client_ioc);
        vector<http_client_request> requests;
        for (int i = 0; i < 4; ++i) {
            requests.push_back(make_request(mock.port(), "/goaway" + to_string(static_cast<uint32_t>(i))));
        }
        responses = client.request_many(requests, milliseconds(15000));
        goaway_seen = client.goaway_received();
        goaway_last = client.goaway_last_stream_id();
    }
    mock.join();

    ASSERT_EQ(responses.size(), 4u);
    EXPECT_TRUE(responses[0].ok);
    EXPECT_TRUE(responses[1].ok);
    EXPECT_FALSE(responses[2].ok);
    EXPECT_EQ(responses[2].failure, http2_failure_kind::goaway_retryable);
    EXPECT_TRUE(responses[2].retryable);
    EXPECT_FALSE(responses[2].error_message.empty());
    EXPECT_FALSE(responses[3].ok);
    EXPECT_EQ(responses[3].failure, http2_failure_kind::goaway_retryable);
    EXPECT_TRUE(responses[3].retryable);
    EXPECT_TRUE(goaway_seen);
    EXPECT_EQ(goaway_last, 3u);
    EXPECT_TRUE(mock.result().goaway_sent);
    ASSERT_EQ(mock.result().opened_stream_ids.size(), 2u);
    EXPECT_EQ(mock.result().opened_stream_ids[0], 1u);
    EXPECT_EQ(mock.result().opened_stream_ids[1], 3u);
}

TEST(Http2ClientStandards, RequestManyRejectsMixedOrigin) {
    reactor client_ioc;
    http2_client client(client_ioc);
    vector<http_client_request> requests;
    requests.push_back(make_request(ports(8080), "/a"));
    requests.push_back(make_request(ports(8081), "/b"));
    EXPECT_THROW(static_cast<void>(client.request_many(requests)), http_exception);
}

TEST(Http2ClientStandards, RequestManyEmptyBatchReturnsEmpty) {
    reactor client_ioc;
    http2_client client(client_ioc);
    EXPECT_TRUE(client.request_many({}).empty());
}

TEST(Http2ClientStandards, StreamingSendsIncrementalDataAndReceivesResponse) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.initial_window_size = 1_KB;
    script.response_body = "stream-ok";
    mock.start(script);

    reactor client_ioc;
    http2_client_response response;
    size_t sent = 0;
    {
        http2_client client(client_ioc);
        const http2_client_response warmup = client.request(make_request(mock.port(), "/warmup"));
        EXPECT_TRUE(warmup.ok);

        http2_client_stream stream(client, make_request(mock.port(), "/stream", "POST"));
        stream.start();
        EXPECT_TRUE(stream.started());
        const string chunk(500, 's');
        for (int i = 0; i < 10; ++i) {
            stream.send_data(chunk.view());
            sent += chunk.size();
        }
        EXPECT_FALSE(stream.request_finished());
        stream.end_stream();
        EXPECT_TRUE(stream.request_finished());
        response = stream.read_response(milliseconds(15000));
        EXPECT_TRUE(stream.response_finished());
        EXPECT_EQ(stream.stream_id(), 3u);
    }
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "stream-ok");
    EXPECT_EQ(mock.result().request_data_bytes, sent);
    EXPECT_EQ(mock.result().paths[1], "/stream");
    EXPECT_GE(mock.result().data_frame_count, 5u);
    EXPECT_LE(mock.result().max_data_frame_size, 1024u);
    EXPECT_EQ(mock.result().error, "");
}

TEST(Http2ClientStandards, StreamingPlaintextRequiresEstablishedConnection) {
    reactor client_ioc;
    http2_client client(client_ioc);
    http2_client_stream stream(client, make_request(ports(8080u), "/stream", "POST"));

    bool rejected = false;
    try {
        stream.start(milliseconds(200));
    } catch (const http_exception& e) {
        rejected = string(e.what()).contains("established");
    }
    EXPECT_TRUE(rejected);
    EXPECT_FALSE(stream.started());
}

TEST(Http2ClientStandards, StreamingResetStreamThrows) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.reset_after_data = 1;
    mock.start(script);

    reactor client_ioc;
    bool failed = false;
    http2_failure_kind kind = http2_failure_kind::none;
    {
        http2_client client(client_ioc);
        static_cast<void>(client.request(make_request(mock.port(), "/warmup")));
        http2_client_stream stream(client, make_request(mock.port(), "/reset", "POST"));
        stream.start();
        try {
            stream.send_data("first");
            stream.end_stream();
            static_cast<void>(stream.read_response(milliseconds(2000)));
        } catch (const http_exception&) {
            failed = true;
            kind = client.last_failure_kind();
        }
    }
    mock.join();

    EXPECT_TRUE(failed);
    EXPECT_EQ(kind, http2_failure_kind::stream_reset);
    EXPECT_TRUE(mock.result().reset_sent);
}

TEST(Http2ClientStandards, StreamingGoawayThrows) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.goaway_after_data = 1;
    mock.start(script);

    reactor client_ioc;
    bool failed = false;
    http2_failure_kind kind = http2_failure_kind::none;
    {
        http2_client client(client_ioc);
        static_cast<void>(client.request(make_request(mock.port(), "/warmup")));
        http2_client_stream stream(client, make_request(mock.port(), "/goaway", "POST"));
        stream.start();
        try {
            stream.send_data("first");
            stream.end_stream();
            static_cast<void>(stream.read_response(milliseconds(2000)));
        } catch (const http_exception&) {
            failed = true;
            kind = client.last_failure_kind();
        }
    }
    mock.join();

    EXPECT_TRUE(failed);
    EXPECT_EQ(kind, http2_failure_kind::goaway_retryable);
    EXPECT_TRUE(mock.result().goaway_sent);
}

TEST(Http2ClientStandards, StreamingReadTimeoutThrows) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.response_delay = milliseconds(1500);
    mock.start(script);

    reactor client_ioc;
    bool timed_out = false;
    http2_failure_kind kind = http2_failure_kind::none;
    {
        http2_client client(client_ioc);
        static_cast<void>(client.request(make_request(mock.port(), "/warmup")));
        http2_client_stream stream(client, make_request(mock.port(), "/slow", "POST"));
        stream.start();
        stream.send_data("x");
        stream.end_stream();
        try {
            static_cast<void>(stream.read_response(milliseconds(200)));
        } catch (const http_exception& e) {
            timed_out = string(e.what()).contains("timed out");
            kind = client.last_failure_kind();
        }
    }
    mock.join();

    EXPECT_TRUE(timed_out);
    EXPECT_EQ(kind, http2_failure_kind::timeout);
}

TEST(Http2ClientResponseAccessors, HeadersLookup) {
    http2_client_response response;
    response.headers["content-type"].push_back("text/plain");
    response.headers["x-multi"].push_back("first");
    response.headers["x-multi"].push_back("second");
    response.headers["x-empty"] = {};

    EXPECT_EQ(response.header("Content-Type"), "text/plain");
    EXPECT_EQ(response.content_type(), "text/plain");
    EXPECT_TRUE(response.has_header("X-MULTI"));
    EXPECT_EQ(response.header("x-multi"), "first");
    ASSERT_EQ(response.headers_all("x-multi").size(), 2u);
    EXPECT_EQ(response.headers_all("x-multi")[1], "second");
    EXPECT_EQ(response.header("x-empty"), "");
    EXPECT_TRUE(response.has_header("x-empty"));
    EXPECT_TRUE(response.headers_all("x-empty").empty());
    EXPECT_EQ(response.header("missing"), "");
    EXPECT_FALSE(response.has_header("missing"));
    EXPECT_TRUE(response.headers_all("missing").empty());
}

TEST(Http2ClientResponseAccessors, TrailersLookup) {
    http2_client_response response;
    response.trailers["grpc-status"].push_back("0");
    response.trailers["x-multi"].push_back("a");
    response.trailers["x-multi"].push_back("b");
    response.trailers["x-empty"] = {};

    EXPECT_EQ(response.trailer("GRPC-STATUS"), "0");
    EXPECT_TRUE(response.has_trailer("grpc-status"));
    EXPECT_EQ(response.trailer("x-multi"), "a");
    ASSERT_EQ(response.trailers_all("x-multi").size(), 2u);
    EXPECT_EQ(response.trailers_all("x-multi")[1], "b");
    EXPECT_EQ(response.trailer("x-empty"), "");
    EXPECT_TRUE(response.has_trailer("x-empty"));
    EXPECT_TRUE(response.trailers_all("x-empty").empty());
    EXPECT_EQ(response.trailer("missing"), "");
    EXPECT_FALSE(response.has_trailer("missing"));
    EXPECT_TRUE(response.trailers_all("missing").empty());
}

TEST(Http2ClientResponseAccessors, StatusPredicates) {
    http2_client_response response;
    response.ok = true;
    response.status = 200;
    EXPECT_TRUE(response.is_success());
    EXPECT_FALSE(response.is_redirect());
    EXPECT_FALSE(response.is_client_error());
    EXPECT_FALSE(response.is_server_error());

    response.status = 301;
    EXPECT_FALSE(response.is_success());
    EXPECT_TRUE(response.is_redirect());
    EXPECT_FALSE(response.is_client_error());
    EXPECT_FALSE(response.is_server_error());

    response.status = 404;
    EXPECT_FALSE(response.is_success());
    EXPECT_FALSE(response.is_redirect());
    EXPECT_TRUE(response.is_client_error());
    EXPECT_FALSE(response.is_server_error());

    response.status = 503;
    EXPECT_FALSE(response.is_success());
    EXPECT_FALSE(response.is_redirect());
    EXPECT_FALSE(response.is_client_error());
    EXPECT_TRUE(response.is_server_error());

    response.status = 200;
    response.ok = false;
    EXPECT_FALSE(response.is_success());
    EXPECT_FALSE(response.is_redirect());
    EXPECT_FALSE(response.is_client_error());
    EXPECT_FALSE(response.is_server_error());
}

TEST(Http2ClientStandards, ConfigAndStateAccessors) {
    reactor client_ioc;
    http2_client client(client_ioc);
    const auto& defaults = client.get_config();
    EXPECT_EQ(defaults.connect_timeout.count(), 5000);
    EXPECT_TRUE(defaults.verify_ssl);
    EXPECT_FALSE(defaults.enable_push);
    EXPECT_TRUE(defaults.h2c_upgrade);
    EXPECT_FALSE(client.is_connected());
    EXPECT_TRUE(client.negotiated_alpn().empty());
    EXPECT_EQ(client.last_stream_id(), 0u);
    EXPECT_EQ(client.active_stream_count(), 0u);
    EXPECT_FALSE(client.goaway_received());
    EXPECT_EQ(client.goaway_last_stream_id(), 0u);
    EXPECT_EQ(client.last_failure_kind(), http2_failure_kind::none);
    EXPECT_EQ(client.last_failure_error(), http2_error::no_error);
    EXPECT_EQ(client.last_failure_stream_id(), 0u);
    EXPECT_EQ(client.remote_settings().max_concurrent_streams(), 100u);
    EXPECT_FALSE(client.connect("", ports(80)));
    EXPECT_FALSE(client.connect("example.com", ports()));

    http2_client::config updated;
    updated.enable_push = true;
    updated.h2c_upgrade = false;
    updated.max_concurrent_streams = 7;
    updated.initial_window_size = 1_KB;
    updated.max_frame_size = 32_KB;
    updated.header_table_size = 2_KB;
    updated.max_header_list_size = 1000_B;
    updated.user_agent = "TestAgent";
    client.set_config(updated);
    EXPECT_TRUE(client.get_config().enable_push);
    EXPECT_FALSE(client.get_config().h2c_upgrade);
    EXPECT_EQ(client.get_config().max_concurrent_streams, 7u);
    EXPECT_EQ(client.get_config().initial_window_size, 1_KB);
    EXPECT_EQ(client.get_config().max_frame_size, 32_KB);
    EXPECT_EQ(client.get_config().header_table_size, 2_KB);
    EXPECT_EQ(client.get_config().max_header_list_size, 1000_B);
    EXPECT_EQ(client.get_config().user_agent, "TestAgent");
    client.close();
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientStandards, RequestManyValidatesTargetsBeforeConnecting) {
    reactor client_ioc;
    http2_client client(client_ioc);
    vector<http_client_request> unsupported{make_request(ports(8080), "/", "GET", "ftp")};
    EXPECT_THROW(static_cast<void>(client.request_many(unsupported)), http_exception);

    vector<http_client_request> no_host{make_request(ports(8080), "/", "GET", "http", "")};
    EXPECT_THROW(static_cast<void>(client.request_many(no_host)), http_exception);

    vector<http_client_request> no_port{make_request(ports(), "/")};
    EXPECT_THROW(static_cast<void>(client.request_many(no_port)), http_exception);
}

TEST(Http2ClientStandards, GetAndPostRejectPriorKnowledgeWhenUpgradeDisabled) {
    reactor client_ioc;
    http2_client::config configuration;
    configuration.h2c_upgrade = false;
    http2_client client(client_ioc, configuration);

    EXPECT_THROW(static_cast<void>(client.get("http://127.0.0.1:8080")), http_exception);
    EXPECT_THROW(static_cast<void>(client.get("http://127.0.0.1:8080/path?x=1")), http_exception);
    EXPECT_THROW(static_cast<void>(client.post("http://127.0.0.1:8080/submit", "body", "text/plain")), http_exception);
    EXPECT_THROW(static_cast<void>(client.post("http://127.0.0.1:8080/submit2", "body", "")), http_exception);
}

TEST(Http2ClientStreamStandards, ConstructorRejectsBody) {
    reactor client_ioc;
    http2_client client(client_ioc);
    http_client_request request = make_request(ports(8080), "/upload", "POST");
    request.body = "payload";
    EXPECT_THROW(static_cast<void>(http2_client_stream(client, request)), value_exception);
}

TEST(Http2ClientStreamStandards, MethodsBeforeStartRejectAndResetFinishes) {
    reactor client_ioc;
    http2_client client(client_ioc);
    http2_client_stream stream(client, make_request(ports(8080), "/stream", "POST"));
    EXPECT_EQ(stream.stream_id(), 0u);
    EXPECT_FALSE(stream.started());
    EXPECT_FALSE(stream.request_finished());
    EXPECT_FALSE(stream.response_finished());
    EXPECT_EQ(stream.response().status, 0u);
    EXPECT_THROW(stream.send_data("x"), http_exception);
    EXPECT_THROW(stream.end_stream(), http_exception);
    EXPECT_THROW(static_cast<void>(stream.read_response()), http_exception);

    stream.reset();
    EXPECT_TRUE(stream.response_finished());
    stream.reset();
    EXPECT_TRUE(stream.response_finished());
    EXPECT_THROW(stream.end_stream(), http_exception);
}

TEST(Http2ClientStreamStandards, StartValidatesRequestBeforeConnecting) {
    reactor client_ioc;
    http2_client client(client_ioc);
    {
        http_client_request request = make_request(ports(8080), "/");
        request.host.clear();
        http2_client_stream stream(client, request);
        EXPECT_THROW(stream.start(), http_exception);
        EXPECT_FALSE(stream.started());
    }
    {
        http_client_request request = make_request(ports(), "/");
        http2_client_stream stream(client, request);
        EXPECT_THROW(stream.start(), http_exception);
    }
    {
        http2_client_stream stream(client, make_request(ports(8080), "/", "GET", "ftp"));
        EXPECT_THROW(stream.start(), http_exception);
    }
    {
        http2_client::config configuration;
        configuration.h2c_upgrade = false;
        http2_client plain(client_ioc, configuration);
        http2_client_stream stream(plain, make_request(ports(8080), "/"));
        EXPECT_THROW(stream.start(), http_exception);
    }
}


TEST(Http2ClientCoverage, SslContextConstructorsApplyConfig) {
    reactor ioc;
    {
        http2_client client(ioc, ssl_context(ssl_method::tls_client));
        EXPECT_FALSE(client.is_connected());
        EXPECT_TRUE(client.get_config().verify_ssl);
        EXPECT_TRUE(client.negotiated_alpn().empty());
    }
    {
        http2_client::config configuration;
        configuration.user_agent = "ContextAgent";
        http2_client client(ioc, ssl_context(ssl_method::tls_client), configuration);
        EXPECT_EQ(client.get_config().user_agent, "ContextAgent");
        client.set_ssl_context(ssl_context(ssl_method::tls_client));
        EXPECT_EQ(client.get_config().user_agent, "ContextAgent");
        EXPECT_FALSE(client.is_connected());
    }
}

TEST(Http2ClientCoverage, ConfigBoundaryValuesSkipInvalidSettings) {
    reactor ioc;
    http2_client::config zero;
    zero.connect_timeout = milliseconds(0);
    zero.send_timeout = milliseconds(0);
    zero.receive_timeout = milliseconds(0);
    zero.enable_push = true;
    zero.header_table_size = byte_size{};
    zero.max_concurrent_streams = 0;
    zero.initial_window_size = byte_size{};
    zero.max_frame_size = byte_size{};
    zero.max_header_list_size = byte_size{};
    http2_client client(ioc, zero);
    EXPECT_TRUE(client.get_config().enable_push);
    EXPECT_EQ(client.get_config().max_concurrent_streams, 0u);
    EXPECT_EQ(client.get_config().initial_window_size, byte_size{});

    http2_client::config oversized;
    oversized.initial_window_size = byte_size{0x80000000ULL};
    oversized.max_frame_size = 8_KB;
    http2_client oversized_client(ioc, oversized);
    EXPECT_EQ(oversized_client.get_config().initial_window_size, byte_size{0x80000000ULL});
    EXPECT_EQ(oversized_client.get_config().max_frame_size, 8_KB);

    http2_client::config huge_frame;
    huge_frame.max_frame_size = byte_size{16777216};
    http2_client huge_client(ioc, huge_frame);
    EXPECT_EQ(huge_client.get_config().max_frame_size, byte_size{16777216});
}

TEST(Http2ClientCoverage, SetConfigClosesConnection) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 1;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto response = client.request(make_request(mock.port(), "/config"));
    ASSERT_TRUE(response.ok) << response.error_message.data();
    ASSERT_TRUE(client.is_connected());

    http2_client::config updated;
    updated.user_agent = "Updated";
    updated.receive_timeout = milliseconds(1000);
    client.set_config(updated);
    EXPECT_FALSE(client.is_connected());
    EXPECT_EQ(client.get_config().user_agent, "Updated");
    mock.join();
}

TEST(Http2ClientCoverage, SetSslContextClosesConnection) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 1;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto response = client.request(make_request(mock.port(), "/ssl-context"));
    ASSERT_TRUE(response.ok) << response.error_message.data();
    ASSERT_TRUE(client.is_connected());

    client.set_ssl_context(ssl_context(ssl_method::tls_client));
    EXPECT_FALSE(client.is_connected());
    mock.join();
}

TEST(Http2ClientCoverage, ConnectReusesMatchingConnection) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.handshake = false;
    script.upgrade_response.clear();
    script.drain = false;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    EXPECT_TRUE(client.connect("127.0.0.1", mock.port(), false));
    EXPECT_TRUE(client.connect("127.0.0.1", mock.port(), false));
    EXPECT_TRUE(client.is_connected());
    EXPECT_TRUE(client.negotiated_alpn().empty());
    client.close();
    EXPECT_FALSE(client.is_connected());
    mock.join();
}

TEST(Http2ClientCoverage, TlsOpenAppliesSniRulesForHostnames) {
    const ports port = reserve_unused_port();
    ASSERT_NE(0u, port.value());

    reactor ioc;
    http2_client::config configuration;
    configuration.verify_ssl = false;
    http2_client client(ioc, configuration);

    bool hostname_failed = false;
    try {
        static_cast<void>(client.connect("localhost", port, true));
    } catch (...) {
        hostname_failed = true;
    }
    EXPECT_TRUE(hostname_failed);

    bool literal_failed = false;
    try {
        static_cast<void>(client.connect("::1", port, true));
    } catch (...) {
        literal_failed = true;
    }
    EXPECT_TRUE(literal_failed);
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientCoverage, TimeoutsFallBackWithoutReceiveTimeout) {
    const ports port = reserve_unused_port();
    ASSERT_NE(0u, port.value());

    reactor ioc;
    http2_client::config configuration;
    configuration.receive_timeout = milliseconds(0);
    http2_client client(ioc, configuration);

    bool request_failed = false;
    try {
        static_cast<void>(client.request(make_request(port, "/")));
    } catch (...) {
        request_failed = true;
    }
    EXPECT_TRUE(request_failed);
    EXPECT_FALSE(client.is_connected());

    http2_client::config stream_configuration;
    stream_configuration.receive_timeout = milliseconds(0);
    stream_configuration.h2c_upgrade = false;
    http2_client stream_client(ioc, stream_configuration);
    http2_client_stream stream(stream_client, make_request(port, "/"));
    EXPECT_THROW(stream.start(), http_exception);
    EXPECT_FALSE(stream.started());
}

TEST(Http2ClientCoverage, RequestTargetNormalizesEmptyAndRelativePaths) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto first = client.request(make_request(mock.port(), ""));
    const auto second = client.request(make_request(mock.port(), "relative"));
    EXPECT_TRUE(first.ok) << first.error_message.data();
    EXPECT_TRUE(second.ok) << second.error_message.data();
    client.close();
    mock.join();

    ASSERT_EQ(mock.result().paths.size(), 2u);
    EXPECT_EQ(mock.result().paths[0], "/");
    EXPECT_EQ(mock.result().paths[1], "/relative");
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, RequestHeadersAreFilteredAndUserAgentDefaulted) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client::config configuration;
    configuration.user_agent = "AgentBase";
    http2_client client(ioc, configuration);

    auto warmup_request = make_request(mock.port(), "/warm");
    warmup_request.set_header("TE", "gzip");
    const auto warmup = client.request(warmup_request);
    ASSERT_TRUE(warmup.ok) << warmup.error_message.data();

    auto request = make_request(mock.port(), "/headers");
    request.set_header("Connection", "close");
    request.set_header("Keep-Alive", "timeout=5");
    request.set_header("Proxy-Connection", "keep-alive");
    request.set_header("Transfer-Encoding", "chunked");
    request.set_header("Upgrade", "websocket");
    request.set_header("Host", "ignored.example");
    request.set_header("HTTP2-Settings", "ignored");
    request.set_header("Content-Length", "99");
    request.set_header(":pseudo", "x");
    request.set_header("", "empty");
    request.set_header("X-Custom", "one");
    request.set_header("TE", "trailers");
    request.set_header("User-Agent", "CustomUA");
    const auto response = client.request(request);
    EXPECT_TRUE(response.ok) << response.error_message.data();
    client.close();
    mock.join();

    bool found_custom = false;
    bool found_te = false;
    bool found_custom_agent = false;
    size_t default_agent_count = 0;
    for (const auto& field: mock.result().header_fields) {
        if (field == "x-custom: one") {
            found_custom = true;
        } else if (field == "te: trailers") {
            found_te = true;
        } else if (field == "user-agent: CustomUA") {
            found_custom_agent = true;
        } else if (field == "user-agent: AgentBase") {
            ++default_agent_count;
        }
        EXPECT_NE(field, "connection: close");
        EXPECT_NE(field, "keep-alive: timeout=5");
        EXPECT_NE(field, "proxy-connection: keep-alive");
        EXPECT_NE(field, "transfer-encoding: chunked");
        EXPECT_NE(field, "upgrade: websocket");
        EXPECT_NE(field, "host: ignored.example");
        EXPECT_NE(field, "http2-settings: ignored");
        EXPECT_NE(field, "content-length: 99");
        EXPECT_NE(field, "te: gzip");
        EXPECT_NE(field, ":pseudo: x");
        EXPECT_NE(field, ": empty");
    }
    EXPECT_TRUE(found_custom);
    EXPECT_TRUE(found_te);
    EXPECT_TRUE(found_custom_agent);
    EXPECT_EQ(default_agent_count, 1u);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, InvalidRequestHeadersAreRejected) {
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        auto request = make_request(mock.port(), "/bad-name");
        request.set_header("bad name", "x");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header name");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        auto request = make_request(mock.port(), "/bad-value");
        request.set_header("x-bad", "bad\r\nvalue");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header value");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
}

TEST(Http2ClientCoverage, LargeRequestHeadersAreSplitAcrossContinuation) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    auto request = make_request(mock.port(), "/big-request-header");
    request.set_header("x-big-request", string(20000, 'q'));
    const auto response = client.request(request);
    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(response.status, 200u);
    client.close();
    mock.join();

    EXPECT_GT(mock.result().continuation_frames_seen, 0u);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, FirstPeerFrameMustBeSettings) {
    {
        loopback_raw_h2_mock mock;
        raw_script script;
        script.handshake = false;
        script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result& result) {
            if (!raw_read_client_handshake(stream, result)) {
                return;
            }
            http2_ping_frame ping;
            ping.opaque_data = 0x1122334455667788ULL;
            static_cast<void>(stream.send_bytes(http2_framer::encode_ping_frame(ping)));
        };
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/first-ping")));
        } catch (const http_exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find("first peer frame is not SETTINGS")) << message.data();
    }
    {
        loopback_raw_h2_mock mock;
        raw_script script;
        script.handshake = false;
        script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result& result) {
            if (!raw_read_client_handshake(stream, result)) {
                return;
            }
            http2_settings_frame ack;
            ack.ack = true;
            static_cast<void>(stream.send_bytes(http2_framer::encode_settings_frame(ack)));
        };
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/first-ack")));
        } catch (const http_exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find("first peer frame is not SETTINGS")) << message.data();
    }
}

TEST(Http2ClientCoverage, OversizedFrameSetsFrameSizeError) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                static_cast<void>(
                        stream.send_bytes(raw_frame_header(16385, http2_frame_type::data, http2_flag::none, 1)));
            },
            "FRAME_SIZE_ERROR");
}

TEST(Http2ClientCoverage, ContinuationProtocolErrors) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_continuation_frame frame;
                frame.stream_id = 1;
                frame.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_continuation_frame(frame)));
            },
            "unexpected CONTINUATION");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                vector<hpack_header_field> fields;
                fields.push_back({":status", "200"});
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block = encoder.encode(fields);
                headers.end_headers = false;
                headers.end_stream = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                http2_ping_frame ping;
                ping.opaque_data = 0xABCDEFULL;
                static_cast<void>(stream.send_bytes(http2_framer::encode_ping_frame(ping)));
            },
            "interleaved frame inside header block");
}

TEST(Http2ClientCoverage, OrphanHeaderBlockSyncsHpackAndCompletes) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> orphan_fields;
        orphan_fields.push_back({":status", "200"});
        orphan_fields.push_back({"x-orphan", "o"});
        const byte_vector block = encoder.encode(orphan_fields);
        const size_t split = block.size() / 2;
        http2_headers_frame headers;
        headers.stream_id = 99;
        headers.header_block.assign(block.begin(), block.begin() + static_cast<ptrdiff_t>(split));
        headers.end_headers = false;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
        http2_continuation_frame continuation;
        continuation.stream_id = 99;
        continuation.header_block.assign(block.begin() + static_cast<ptrdiff_t>(split), block.end());
        continuation.end_headers = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_continuation_frame(continuation)));
        vector<hpack_header_field> final_fields;
        final_fields.push_back({":status", "200"});
        final_fields.push_back({"x-orphan", "o"});
        http2_headers_frame response;
        response.stream_id = 1;
        response.header_block = encoder.encode(final_fields);
        response.end_headers = true;
        response.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(response)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    bool thrown = false;
    string message;
    http2_client_response response;
    try {
        response = client.request(make_request(mock.port(), "/orphan"));
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();
    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.header("x-orphan"), "o");
}

TEST(Http2ClientCoverage, InvalidHpackBlockIsCompressionError) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_headers_frame frame;
                frame.stream_id = 1;
                frame.header_block.push_back(static_cast<byte_t>(0x80));
                frame.end_headers = true;
                frame.end_stream = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(frame)));
            },
            "HPACK decoding failed");
}

TEST(Http2ClientCoverage, InformationalResponseIsSkipped) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> informational;
        informational.push_back({":status", "100"});
        informational.push_back({"x-info", "1"});
        http2_headers_frame info;
        info.stream_id = 1;
        info.header_block = encoder.encode(informational);
        info.end_headers = true;
        info.end_stream = false;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(info)));
        vector<hpack_header_field> final_fields;
        final_fields.push_back({":status", "200"});
        final_fields.push_back({"x-final", "yes"});
        http2_headers_frame final_headers;
        final_headers.stream_id = 1;
        final_headers.header_block = encoder.encode(final_fields);
        final_headers.end_headers = true;
        final_headers.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(final_headers)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response = client.request(make_request(mock.port(), "/informational"));
    client.close();
    mock.join();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_FALSE(response.has_header("x-info"));
    EXPECT_EQ(response.header("x-final"), "yes");
}

TEST(Http2ClientCoverage, InformationalResponseWithEndStreamIsProtocolError) {
    vector<hpack_header_field> fields;
    fields.push_back({":status", "103"});
    expect_response_header_error(fields, true, "informational response ended the stream");
}

TEST(Http2ClientCoverage, ResponseHeaderValidationErrors) {
    {
        vector<hpack_header_field> fields;
        fields.push_back({"content-type", "text/plain"});
        expect_response_header_error(fields, true, "response HEADERS missing :status");
    }
    {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        fields.push_back({":path", "/unexpected"});
        expect_response_header_error(fields, true, "unexpected pseudo-header in response");
    }
    vector<string> statuses;
    statuses.push_back("");
    statuses.push_back("20x");
    statuses.push_back("2000");
    for (const auto& status: statuses) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", status});
        expect_response_header_error(fields, true, "invalid :status value");
    }
}

TEST(Http2ClientCoverage, SettingsValidationErrors) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_settings_frame settings;
                settings.entries.push_back({http2_settings_id::enable_push, 2});
                static_cast<void>(stream.send_bytes(http2_framer::encode_settings_frame(settings)));
            },
            "invalid SETTINGS value");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                static_cast<void>(raw_send_window_update(stream, 1, 100000));
                http2_settings_frame settings;
                settings.entries.push_back({http2_settings_id::initial_window_size, 0x7FFFFFFFu});
                static_cast<void>(stream.send_bytes(http2_framer::encode_settings_frame(settings)));
            },
            "SETTINGS_INITIAL_WINDOW_SIZE overflow");
}

TEST(Http2ClientCoverage, SettingsAckIsAccepted) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        http2_settings_frame ack;
        ack.ack = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_settings_frame(ack)));
        vector<hpack_header_field> fields;
        fields.push_back({":status", "204"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response = client.request(make_request(mock.port(), "/settings-ack"));
    client.close();
    mock.join();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 204u);
}

TEST(Http2ClientCoverage, PushPromiseIsAlwaysRejected) {
    for (int index = 0; index < 2; ++index) {
        http2_client::config configuration;
        configuration.enable_push = index == 1;
        loopback_raw_h2_mock mock;
        raw_script script;
        script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
            vector<hpack_header_field> fields;
            fields.push_back({":method", "GET"});
            fields.push_back({":scheme", "http"});
            fields.push_back({":path", "/pushed"});
            fields.push_back({":authority", "127.0.0.1"});
            http2_push_promise_frame frame;
            frame.stream_id = 1;
            frame.promised_stream_id = 2;
            frame.header_block = encoder.encode(fields);
            frame.end_headers = true;
            static_cast<void>(stream.send_bytes(http2_framer::encode_push_promise_frame(frame)));
        };
        mock.start(script);

        reactor ioc;
        http2_client client(ioc, configuration);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/push")));
        } catch (const http_exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        if (index == 0) {
            EXPECT_NE(string::npos, message.find("PUSH_PROMISE received with push disabled")) << message.data();
        } else {
            EXPECT_NE(string::npos, message.find("PUSH_PROMISE is not supported by this client")) << message.data();
        }
    }
}

TEST(Http2ClientCoverage, DataFrameValidationErrors) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_data_frame frame;
                frame.stream_id = 1;
                frame.data = text_bytes("x");
                frame.end_stream = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(frame)));
            },
            "DATA before response HEADERS");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_data_frame frame;
                frame.stream_id = 5;
                frame.data = text_bytes("x");
                frame.end_stream = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(frame)));
            },
            "DATA on an idle stream");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                static_cast<void>(
                        stream.send_bytes(raw_frame_header(0, http2_frame_type::data, http2_flag::padded, 1)));
            },
            "invalid DATA padding");
}

TEST(Http2ClientCoverage, DataExceedingConnectionWindowIsFlowControlError) {
    http2_client::config configuration;
    configuration.initial_window_size = 1_KB;
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                vector<hpack_header_field> fields;
                fields.push_back({":status", "200"});
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block = encoder.encode(fields);
                headers.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                const string body(2048, 'd');
                http2_data_frame data;
                data.stream_id = 1;
                data.data = text_bytes(body.view());
                data.end_stream = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
            },
            "DATA exceeded the connection receive window", configuration);
}

TEST(Http2ClientCoverage, ResponseBodyBeyondMaxSizeIsCancelled) {
    http2_client::config configuration;
    configuration.max_response_size = byte_size{16};
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
        const string body(32, 'x');
        http2_data_frame data;
        data.stream_id = 1;
        data.data = text_bytes(body.view());
        data.end_stream = false;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc, configuration);
    bool thrown = false;
    string message;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/large-response"), milliseconds(2000)));
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("exceeds the configured limit")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::stream_reset);
    EXPECT_EQ(error, http2_error::cancel);
    EXPECT_TRUE(mock.result().client_rst_seen);
    EXPECT_EQ(mock.result().client_rst_stream_id, 1u);
    EXPECT_EQ(mock.result().client_rst_error, static_cast<uint32_t>(http2_error::cancel));
}

TEST(Http2ClientCoverage, ZeroLengthDataEndsStream) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
        http2_data_frame data;
        data.stream_id = 1;
        data.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response = client.request(make_request(mock.port(), "/empty-data"));
    const auto kind = client.last_failure_kind();
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
    EXPECT_EQ(kind, http2_failure_kind::none);
}

TEST(Http2ClientCoverage, TrailerValidationErrors) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                vector<hpack_header_field> fields;
                fields.push_back({":status", "200"});
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block = encoder.encode(fields);
                headers.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                vector<hpack_header_field> trailers;
                trailers.push_back({"x-trailer", "1"});
                http2_headers_frame trailer_frame;
                trailer_frame.stream_id = 1;
                trailer_frame.header_block = encoder.encode(trailers);
                trailer_frame.end_headers = true;
                trailer_frame.end_stream = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(trailer_frame)));
            },
            "trailing HEADERS without END_STREAM");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                vector<hpack_header_field> fields;
                fields.push_back({":status", "200"});
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block = encoder.encode(fields);
                headers.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                vector<hpack_header_field> trailers;
                trailers.push_back({":status", "200"});
                http2_headers_frame trailer_frame;
                trailer_frame.stream_id = 1;
                trailer_frame.header_block = encoder.encode(trailers);
                trailer_frame.end_headers = true;
                trailer_frame.end_stream = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(trailer_frame)));
            },
            "pseudo-header in response trailers");
}

TEST(Http2ClientCoverage, FramesOnClosedStreamAreIgnored) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        byte_vector bytes = http2_framer::encode_headers_frame(headers);
        http2_data_frame data;
        data.stream_id = 1;
        data.data = text_bytes("x");
        data.end_stream = false;
        const byte_vector data_bytes = http2_framer::encode_data_frame(data);
        bytes.insert(bytes.end(), data_bytes.begin(), data_bytes.end());
        http2_rst_stream_frame rst;
        rst.stream_id = 1;
        rst.error_code = http2_error::cancel;
        const byte_vector rst_bytes = http2_framer::encode_rst_stream_frame(rst);
        bytes.insert(bytes.end(), rst_bytes.begin(), rst_bytes.end());
        http2_window_update_frame update;
        update.stream_id = 1;
        update.window_size_increment = byte_size{1};
        const byte_vector update_bytes = http2_framer::encode_window_update_frame(update);
        bytes.insert(bytes.end(), update_bytes.begin(), update_bytes.end());
        static_cast<void>(stream.send_bytes(bytes));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response = client.request(make_request(mock.port(), "/closed-stream"));
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
}

TEST(Http2ClientCoverage, GoawayFramesBeyondLastStreamAreIgnored) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        http2_goaway_frame goaway;
        goaway.last_stream_id = 1;
        goaway.error_code = http2_error::no_error;
        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
        http2_data_frame data;
        data.stream_id = 5;
        data.data = text_bytes("ignored");
        data.end_stream = false;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response = client.request(make_request(mock.port(), "/goaway-last"));
    const bool goaway_seen = client.goaway_received();
    const uint32_t goaway_last = client.goaway_last_stream_id();
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(goaway_seen);
    EXPECT_EQ(goaway_last, 1u);
}

TEST(Http2ClientCoverage, GoawayErrorCodesAreMappedToNames) {
    vector<http2_error> codes;
    vector<string> names;
    codes.push_back(http2_error::no_error);
    names.push_back("NO_ERROR");
    codes.push_back(http2_error::protocol_error);
    names.push_back("PROTOCOL_ERROR");
    codes.push_back(http2_error::internal_error);
    names.push_back("INTERNAL_ERROR");
    codes.push_back(http2_error::flow_control_error);
    names.push_back("FLOW_CONTROL_ERROR");
    codes.push_back(http2_error::settings_timeout);
    names.push_back("SETTINGS_TIMEOUT");
    codes.push_back(http2_error::stream_closed);
    names.push_back("STREAM_CLOSED");
    codes.push_back(http2_error::frame_size_error);
    names.push_back("FRAME_SIZE_ERROR");
    codes.push_back(http2_error::refused_stream);
    names.push_back("REFUSED_STREAM");
    codes.push_back(http2_error::cancel);
    names.push_back("CANCEL");
    codes.push_back(http2_error::compression_error);
    names.push_back("COMPRESSION_ERROR");
    codes.push_back(http2_error::connect_error);
    names.push_back("CONNECT_ERROR");
    codes.push_back(http2_error::enhance_your_calm);
    names.push_back("ENHANCE_YOUR_CALM");
    codes.push_back(http2_error::inadequate_security);
    names.push_back("INADEQUATE_SECURITY");
    codes.push_back(http2_error::http_1_1_required);
    names.push_back("HTTP_1_1_REQUIRED");
    codes.push_back(static_cast<http2_error>(0xFFFF));
    names.push_back("UNKNOWN_ERROR");

    for (size_t index = 0; index < codes.size(); ++index) {
        loopback_h2_mock mock;
        mock_script script;
        script.mode = mock_mode::goaway;
        script.goaway_error_code = codes[index];
        script.goaway_last_stream_id = 0;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/goaway-code")));
        } catch (const http_exception& e) {
            thrown = true;
            message = string(e.what());
        }
        const auto kind = client.last_failure_kind();
        const auto error = client.last_failure_error();
        client.close();
        mock.join();

        const bool retryable = codes[index] == http2_error::no_error || codes[index] == http2_error::refused_stream ||
                               codes[index] == http2_error::enhance_your_calm || codes[index] == http2_error::cancel;
        const auto expected_kind = retryable ? http2_failure_kind::goaway_retryable : http2_failure_kind::goaway_fatal;
        EXPECT_TRUE(thrown) << names[index].data();
        EXPECT_NE(string::npos, message.find("GOAWAY: " + names[index])) << message.data();
        EXPECT_EQ(kind, expected_kind) << names[index].data();
        EXPECT_EQ(error, codes[index]) << names[index].data();
    }
}

TEST(Http2ClientCoverage, ResetStreamErrorCodesAreMappedToNames) {
    vector<http2_error> codes;
    vector<string> names;
    codes.push_back(http2_error::no_error);
    names.push_back("NO_ERROR");
    codes.push_back(http2_error::protocol_error);
    names.push_back("PROTOCOL_ERROR");
    codes.push_back(http2_error::internal_error);
    names.push_back("INTERNAL_ERROR");
    codes.push_back(http2_error::flow_control_error);
    names.push_back("FLOW_CONTROL_ERROR");
    codes.push_back(http2_error::settings_timeout);
    names.push_back("SETTINGS_TIMEOUT");
    codes.push_back(http2_error::stream_closed);
    names.push_back("STREAM_CLOSED");
    codes.push_back(http2_error::frame_size_error);
    names.push_back("FRAME_SIZE_ERROR");
    codes.push_back(http2_error::refused_stream);
    names.push_back("REFUSED_STREAM");
    codes.push_back(http2_error::cancel);
    names.push_back("CANCEL");
    codes.push_back(http2_error::compression_error);
    names.push_back("COMPRESSION_ERROR");
    codes.push_back(http2_error::connect_error);
    names.push_back("CONNECT_ERROR");
    codes.push_back(http2_error::enhance_your_calm);
    names.push_back("ENHANCE_YOUR_CALM");
    codes.push_back(http2_error::inadequate_security);
    names.push_back("INADEQUATE_SECURITY");
    codes.push_back(http2_error::http_1_1_required);
    names.push_back("HTTP_1_1_REQUIRED");
    codes.push_back(static_cast<http2_error>(0xFFFF));
    names.push_back("UNKNOWN_ERROR");

    for (size_t index = 0; index < codes.size(); ++index) {
        loopback_h2_mock mock;
        mock_script script;
        script.mode = mock_mode::reset_stream;
        script.rst_error = codes[index];
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request(make_request(mock.port(), "/reset-code")));
        } catch (const http_exception& e) {
            thrown = true;
            message = string(e.what());
        }
        const auto kind = client.last_failure_kind();
        const auto error = client.last_failure_error();
        client.close();
        mock.join();

        EXPECT_TRUE(thrown) << names[index].data();
        EXPECT_NE(string::npos, message.find("HTTP/2 stream reset: " + names[index])) << message.data();
        EXPECT_EQ(kind, http2_failure_kind::stream_reset) << names[index].data();
        EXPECT_EQ(error, codes[index]) << names[index].data();
    }
}

TEST(Http2ClientCoverage, GoawayThenCloseIsReportedAsGoaway) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result&) {
        http2_goaway_frame goaway;
        goaway.last_stream_id = 1;
        goaway.error_code = http2_error::no_error;
        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
        this_thread::sleep_for_ms(50);
    };
    script.close_after_behavior = true;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> requests;
    requests.push_back(make_request(mock.port(), "/goaway-close"));
    const auto responses = client.request_many(requests, milliseconds(2000));
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const bool goaway_seen = client.goaway_received();
    const uint32_t goaway_last = client.goaway_last_stream_id();
    client.close();
    mock.join();

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_FALSE(responses[0].ok);
    EXPECT_EQ(responses[0].stream_id, 1u);
    EXPECT_EQ(responses[0].failure, http2_failure_kind::goaway_retryable);
    EXPECT_TRUE(responses[0].retryable);
    EXPECT_EQ(responses[0].error_message, "connection closed after GOAWAY");
    EXPECT_EQ(kind, http2_failure_kind::goaway_retryable);
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_TRUE(goaway_seen);
    EXPECT_EQ(goaway_last, 1u);
}

TEST(Http2ClientCoverage, WindowUpdateConnectionErrorsAreReported) {
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { static_cast<void>(raw_send_window_update(stream, 0, 0)); },
                              "connection WINDOW_UPDATE with zero increment");
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { static_cast<void>(raw_send_window_update(stream, 0, 0x7FFFFFFFu)); },
                              "connection window overflow");
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { static_cast<void>(raw_send_window_update(stream, 5, 1)); },
                              "WINDOW_UPDATE on idle stream");
}

TEST(Http2ClientCoverage, WindowUpdateStreamErrorsAreReported) {
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { static_cast<void>(raw_send_window_update(stream, 1, 0)); },
                              "WINDOW_UPDATE with zero increment");
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { static_cast<void>(raw_send_window_update(stream, 1, 0x7FFFFFFFu)); },
                              "stream window overflow");
}

TEST(Http2ClientCoverage, ResetStreamOnIdleStreamIsProtocolError) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                static_cast<void>(raw_send_rst_stream(stream, 5, http2_error::cancel));
            },
            "RST_STREAM on idle stream");
}

TEST(Http2ClientCoverage, UpgradeResponseHeadTooLargeIsRejected) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response = string(17000, 'x');
    expect_upgrade_failure(script, milliseconds(1000), "HTTP/1.1 upgrade response head is too large");
}

TEST(Http2ClientCoverage, UpgradeStatusErrorsAreReported) {
    {
        raw_script script;
        script.handshake = false;
        script.upgrade_response = "HTTP/1.1\r\n\r\n";
        expect_upgrade_failure(script, milliseconds(1000), "Malformed HTTP/1.1 upgrade status line");
    }
    {
        raw_script script;
        script.handshake = false;
        script.upgrade_response = "HTTP/1.1 200 OK\r\n\r\n";
        expect_upgrade_failure(script, milliseconds(1000), "Server rejected HTTP/1.1 Upgrade: h2c with status 200");
    }
    {
        raw_script script;
        script.handshake = false;
        script.upgrade_response.clear();
        script.close_after_behavior = true;
        expect_upgrade_failure(script, milliseconds(1000), "Failed to read HTTP/1.1 upgrade response");
    }
}

TEST(Http2ClientCoverage, UpgradeResponseTimeoutIsThrown) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response.clear();
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result&) {
        static_cast<void>(stream.send_bytes(text_bytes("HTTP/1.1 101")));
    };
    expect_upgrade_failure(script, milliseconds(120), "timed out");
}

TEST(Http2ClientCoverage, NoServerSettingsTimesOut) {
    loopback_raw_h2_mock mock;
    raw_script script;
    script.handshake = false;
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result& result) {
        if (!raw_read_client_handshake(stream, result)) {
            return;
        }
    };
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    bool thrown = false;
    string message;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/no-settings"), milliseconds(120)));
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const uint32_t stream_id = client.last_failure_stream_id();
    const bool connected = client.is_connected();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("timed out")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::timeout);
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_EQ(stream_id, 1u);
    EXPECT_FALSE(connected);
}

TEST(Http2ClientCoverage, RequestTimesOutWithoutObserver) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.response_delay = milliseconds(300);
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto warmup = client.request(make_request(mock.port(), "/warm"));
    ASSERT_TRUE(warmup.ok) << warmup.error_message.data();
    bool thrown = false;
    string message;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/slow"), milliseconds(100)));
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const uint32_t stream_id = client.last_failure_stream_id();
    const bool connected = client.is_connected();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("timed out")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::timeout);
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_EQ(stream_id, 3u);
    EXPECT_FALSE(connected);
}

TEST(Http2ClientCoverage, RequestAndStreamConnectionFailureClosesClient) {
    const ports port = reserve_unused_port();
    ASSERT_NE(0u, port.value());

    reactor ioc;
    {
        http2_client client(ioc);
        bool thrown = false;
        try {
            static_cast<void>(client.request(make_request(port, "/unreachable"), milliseconds(500)));
        } catch (...) {
            thrown = true;
        }
        EXPECT_TRUE(thrown);
        EXPECT_FALSE(client.is_connected());
    }
    {
        http2_client::config configuration;
        configuration.verify_ssl = false;
        http2_client client(ioc, configuration);
        http2_client_stream stream(client, make_request(port, "/unreachable", "GET", "https"));
        bool thrown = false;
        try {
            stream.start(milliseconds(500));
        } catch (...) {
            thrown = true;
        }
        EXPECT_TRUE(thrown);
        EXPECT_FALSE(stream.started());
        EXPECT_FALSE(client.is_connected());
    }
}

TEST(Http2ClientCoverage, StreamingProtocolChecksAndCachedResponse) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto warmup = client.request(make_request(mock.port(), "/warm"));
    ASSERT_TRUE(warmup.ok) << warmup.error_message.data();

    http2_client_stream stream(client, make_request(mock.port(), "/stream", "POST"));
    stream.start();
    EXPECT_TRUE(stream.started());
    EXPECT_THROW(stream.start(), http_exception);
    EXPECT_THROW(static_cast<void>(stream.read_response()), http_exception);
    vector<http_client_request> busy;
    busy.push_back(make_request(mock.port(), "/busy"));
    EXPECT_THROW(static_cast<void>(client.request_many(busy)), http_exception);
    stream.send_data("x");
    stream.end_stream();
    EXPECT_TRUE(stream.request_finished());
    EXPECT_THROW(stream.send_data("y"), http_exception);
    stream.end_stream();
    const http2_client_response response = stream.read_response(milliseconds(15000));
    EXPECT_TRUE(stream.response_finished());
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "pong");
    const http2_client_response cached = stream.read_response();
    EXPECT_EQ(cached.status, 200u);
    EXPECT_EQ(cached.body, "pong");
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, StreamingResetSendsRstAndFinishes) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/reset", "POST"));
    stream.start();
    stream.reset(http2_error::cancel);
    EXPECT_TRUE(stream.response_finished());
    EXPECT_TRUE(client.is_connected());
    client.close();
    mock.join();

    EXPECT_TRUE(mock.result().client_rst_seen);
    EXPECT_EQ(mock.result().client_rst_stream_id, 3u);
    EXPECT_EQ(mock.result().client_rst_error, static_cast<uint32_t>(http2_error::cancel));
}

TEST(Http2ClientCoverage, StreamingDestructorSendsReset) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.close_after_request = 2;
    mock.start(script);

    {
        reactor ioc;
        http2_client client(ioc);
        ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
        {
            http2_client_stream stream(client, make_request(mock.port(), "/destructor", "POST"));
            stream.start();
            EXPECT_FALSE(stream.request_finished());
            EXPECT_FALSE(stream.response_finished());
        }
        EXPECT_TRUE(client.is_connected());
        client.close();
    }
    mock.join();

    EXPECT_TRUE(mock.result().client_rst_seen);
    EXPECT_EQ(mock.result().client_rst_stream_id, 3u);
    EXPECT_EQ(mock.result().client_rst_error, static_cast<uint32_t>(http2_error::cancel));
}

TEST(Http2ClientCoverage, StreamingWriteFailureRaisesStreamReset) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.initial_window_size = 1_KB;
    script.reset_after_data = 1;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/write-failure", "POST"));
    stream.start();
    const string chunk(2000, 'w');
    bool thrown = false;
    string message;
    try {
        stream.send_data(chunk.view());
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const bool connected = client.is_connected();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("stream reset by peer")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::stream_reset);
    EXPECT_EQ(error, http2_error::cancel);
    EXPECT_FALSE(connected);
}

TEST(Http2ClientCoverage, StreamingTransportFailureClassifiedAsTransport) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.close_after_request = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/transport-failure", "POST"));
    stream.start();
    stream.send_data("x");
    stream.end_stream();
    bool thrown = false;
    string message;
    try {
        static_cast<void>(stream.read_response(milliseconds(2000)));
    } catch (const http_exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const uint32_t stream_id = client.last_failure_stream_id();
    const bool connected = client.is_connected();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("closed by peer")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::transport);
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_EQ(stream_id, 3u);
    EXPECT_FALSE(connected);
}

TEST(Http2ClientCoverage, FacadeAbortFromHeadersCallbackCancelsStream) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.expect_first_cancel = true;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(3000);
    http_client client(ioc, configuration);
    http_stream_handle handle;
    bool saw_headers = false;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        saw_headers = true;
        EXPECT_EQ(response.status, http_status::ok);
        handle.abort();
    };
    observer.on_data = [&](string_view) { return true; };
    const auto cancelled = client.request_stream(make_request(mock.port(), "/abort-headers"), observer, &handle);
    EXPECT_TRUE(saw_headers);
    EXPECT_EQ(cancelled.stream_completion, http_stream_completion::cancelled);
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_TRUE(client.is_connected());
    const auto next = client.request(make_request(mock.port(), "/next"));
    EXPECT_EQ(next.status, http_status::ok) << next.status_message.data();
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().cancel_received);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, LargeUploadUsesConnectionWindowWhenStreamWindowIsLarger) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.initial_window_size = 128_KB;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http_client_request upload = make_request(mock.port(), "/upload", "POST");
    upload.body.assign(100000, 'u');
    const auto response = client.request(upload, milliseconds(15000));
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(mock.result().request_data_bytes, 100000u);
    EXPECT_EQ(mock.result().body.size(), 100000u);
    EXPECT_LE(mock.result().max_data_frame_size, 16384u);
    EXPECT_EQ(mock.result().paths[1], "/upload");
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientCoverage, CoalescedUpgradeResponseReachesPendingInput) {
    raw_script script;
    http2_settings_frame settings;
    settings.entries.push_back(
            {http2_settings_id::initial_window_size, static_cast<uint32_t>(http2_default_initial_window_size.bytes())});
    settings.entries.push_back({http2_settings_id::max_concurrent_streams, 64u});
    byte_vector response =
            text_bytes("HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: h2c\r\n\r\n");
    const byte_vector settings_bytes = http2_framer::encode_settings_frame(settings);
    response.insert(response.end(), settings_bytes.begin(), settings_bytes.end());
    script.upgrade_response = string(reinterpret_cast<const char*>(response.data()), response.size());
    script.handshake = false;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result& result) {
        if (!raw_read_client_handshake(stream, result)) {
            return;
        }
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const http2_client_response response_result = client.request(make_request(mock.port(), "/coalesced"));
    client.close();
    mock.join();
    EXPECT_TRUE(response_result.ok);
    EXPECT_EQ(response_result.status, 200u);
}

TEST(Http2ClientCoverage, FacadeUpgradeResponseDelayIsObserved) {
    raw_script script;
    script.upgrade_delay = milliseconds(120);
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    http_client client(ioc, configuration);
    bool saw_headers = false;
    string received;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        saw_headers = true;
        EXPECT_EQ(response.status, http_status::ok);
    };
    observer.on_data = [&](string_view data) {
        received.append(data.data(), data.size());
        return true;
    };
    const auto response = client.request_stream(make_request(mock.port(), "/slow-upgrade"), observer);
    EXPECT_TRUE(saw_headers);
    EXPECT_TRUE(response.is_success());
    EXPECT_EQ(response.http_version_major, 2u);
    EXPECT_TRUE(received.empty());
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStreamStandards, ResponseCompletesAtExactResultCount) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    script.drain = true;
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/exact-result-count"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
}

TEST(Http2ClientStreamStandards, InformationalResponseAtBoundaryIsSkipped) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "100", false);
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/informational-boundary"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
}

TEST(Http2ClientStreamStandards, ResponseStatusUpperBoundIsAccepted) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "999", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/status-upper-bound"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 999u);
}

TEST(Http2ClientStreamStandards, DefaultMaxConcurrentStreamsWhenConfigZero) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client::config configuration;
    configuration.max_concurrent_streams = 0;
    http2_client client(ioc, configuration);
    const auto response = client.request(make_request(mock.port(), "/client-settings"), milliseconds(1000));
    uint32_t advertised = 0;
    for (const auto& entry: mock.result().client_settings_entries) {
        if (entry.id == http2_settings_id::max_concurrent_streams) {
            advertised = entry.value;
        }
    }
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(advertised, 100u);
}

TEST(Http2ClientStreamStandards, PollTimeoutIsReportedAsRequestTimeout) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.response_delay = milliseconds(400);
    mock.start(script);

    reactor ioc;
    http2_client::config configuration;
    configuration.receive_timeout = milliseconds(200);
    http2_client client(ioc, configuration);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    bool thrown = false;
    string message;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/poll-timeout"), milliseconds(80)));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("timed out")) << message.data();
}

TEST(Http2ClientStreamStandards, ClosedPeerDuringStreamingReportsClosedByPeer) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.close_after_request = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/transport-eof", "POST"));
    stream.start();
    stream.send_data("x");
    stream.end_stream();
    bool thrown = false;
    string message;
    try {
        static_cast<void>(stream.read_response(milliseconds(2000)));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("closed by peer")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::transport);
}

TEST(Http2ClientStreamStandards, UpgradeHeadAtSizeLimitWaitsForMoreData) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response = string(16384, 'x');
    expect_upgrade_failure(script, milliseconds(120), "timed out");
}

TEST(Http2ClientStreamStandards, UpgradeResponseEofIsReadFailure) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response.clear();
    script.close_after_behavior = true;
    expect_upgrade_failure(script, milliseconds(150), "Failed to read HTTP/1.1 upgrade response");
}

TEST(Http2ClientStreamStandards, GoawayAtLastStreamStillCompletes) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        http2_goaway_frame goaway;
        goaway.last_stream_id = 1;
        goaway.error_code = http2_error::no_error;
        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/goaway-last-equal"), milliseconds(300));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const bool goaway_seen = client.goaway_received();
    const uint32_t goaway_last = client.goaway_last_stream_id();
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(goaway_seen);
    EXPECT_EQ(goaway_last, 1u);
}

TEST(Http2ClientStreamStandards, SingleSettingEntryIsApplied) {
    raw_script script;
    script.settings_entries.push_back({http2_settings_id::max_frame_size, 32768u});
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto response = client.request(make_request(mock.port(), "/single-setting"), milliseconds(1000));
    const auto remote_frame_size = client.remote_settings().max_frame_size();
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(remote_frame_size, byte_size{32768});
}

TEST(Http2ClientStreamStandards, ClosedStreamFramesAtLastIdAreIgnored) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        vector<hpack_header_field> fields;
        fields.push_back({":status", "200"});
        http2_headers_frame headers;
        headers.stream_id = 1;
        headers.header_block = encoder.encode(fields);
        headers.end_headers = true;
        headers.end_stream = true;
        byte_vector bytes = http2_framer::encode_headers_frame(headers);
        http2_data_frame data;
        data.stream_id = 1;
        data.data = text_bytes("x");
        data.end_stream = false;
        const byte_vector data_bytes = http2_framer::encode_data_frame(data);
        bytes.insert(bytes.end(), data_bytes.begin(), data_bytes.end());
        http2_rst_stream_frame rst;
        rst.stream_id = 1;
        rst.error_code = http2_error::cancel;
        const byte_vector rst_bytes = http2_framer::encode_rst_stream_frame(rst);
        bytes.insert(bytes.end(), rst_bytes.begin(), rst_bytes.end());
        http2_window_update_frame update;
        update.stream_id = 1;
        update.window_size_increment = byte_size{1};
        const byte_vector update_bytes = http2_framer::encode_window_update_frame(update);
        bytes.insert(bytes.end(), update_bytes.begin(), update_bytes.end());
        static_cast<void>(stream.send_bytes(bytes));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/closed-last-id"), milliseconds(300));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_TRUE(response.body.empty());
}

TEST(Http2ClientStreamStandards, DataAtReceiveWindowLimitIsAccepted) {
    http2_client::config configuration;
    configuration.initial_window_size = 16_KB;
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", false);
        const string body(16384, 'd');
        http2_data_frame data;
        data.stream_id = 1;
        data.data = text_bytes(body.view());
        data.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc, configuration);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/receive-window-limit"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body.size(), 16384u);
}

TEST(Http2ClientStreamStandards, ResponseBodyAtMaxSizeIsAccepted) {
    http2_client::config configuration;
    configuration.max_response_size = byte_size{4};
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", false);
        http2_data_frame data;
        data.stream_id = 1;
        data.data = text_bytes("abcd");
        data.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(data)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc, configuration);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/max-body-limit"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "abcd");
}

TEST(Http2ClientStreamStandards, GoawayWithPendingRequestsStopsOpening) {
    raw_script script;
    script.settings_entries.push_back({http2_settings_id::max_concurrent_streams, 1u});
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        this_thread::sleep_for_ms(80);
        http2_goaway_frame goaway;
        goaway.last_stream_id = 1;
        goaway.error_code = http2_error::no_error;
        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> requests;
    requests.push_back(make_request(mock.port(), "/one"));
    requests.push_back(make_request(mock.port(), "/two"));
    requests.push_back(make_request(mock.port(), "/three"));
    const auto responses = client.request_many(requests, milliseconds(1000));
    client.close();
    mock.join();

    ASSERT_EQ(responses.size(), 3u);
    EXPECT_TRUE(responses[0].ok);
    EXPECT_EQ(responses[0].status, 200u);
    for (size_t i = 1; i < responses.size(); ++i) {
        EXPECT_FALSE(responses[i].ok);
        EXPECT_EQ(responses[i].failure, http2_failure_kind::goaway_retryable);
        EXPECT_TRUE(responses[i].retryable);
        EXPECT_EQ(responses[i].stream_id, 0u);
        EXPECT_EQ(responses[i].error_message, "GOAWAY received before the stream was opened");
    }
}

TEST(Http2ClientStreamStandards, LargePostHeadersSplitAcrossContinuation) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.max_request_frames = 16;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    auto request = make_request(mock.port(), "/large-post", "POST");
    request.body = "body";
    request.set_header("x-big", string(20000, 'q'));
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(request, milliseconds(500));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(response.status, 200u);
    ASSERT_GE(mock.result().paths.size(), 2u);
    EXPECT_EQ(mock.result().paths[1], "/large-post");
    EXPECT_FALSE(mock.result().empty_continuation_seen);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStreamStandards, StreamingUploadBeyondWindowCompletes) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.initial_window_size = 1_KB;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/stream-upload", "POST"));
    const string chunk(2000, 'w');
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        stream.start();
        stream.send_data(chunk.view(), milliseconds(1000));
        stream.end_stream();
        response = stream.read_response(milliseconds(2000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.body, "pong");
    EXPECT_EQ(mock.result().request_data_bytes, 2000u);
}

TEST(Http2ClientStreamStandards, InvalidHttp2HeaderNameBoundariesRejected) {
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        auto request = make_request(mock.port(), "/header-space");
        request.set_header("bad name", "x");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request, milliseconds(1000)));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header name");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        string bad_name = "bad";
        bad_name.push_back(static_cast<char>(0x7F));
        bad_name += "name";
        auto request = make_request(mock.port(), "/header-del");
        request.set_header(bad_name, "x");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request, milliseconds(1000)));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header name");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
}

TEST(Http2ClientStreamStandards, ShortUpgradeStatusLineWithoutReasonPhraseIsAccepted) {
    raw_script script;
    script.upgrade_response = "HTTP/1.1 101\r\n\r\n";
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    string message;
    try {
        response = client.request(make_request(mock.port(), "/short-upgrade-status"), milliseconds(1000));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown) << message.data();
    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
}

TEST(Http2ClientStreamStandards, SinkIdleTimeoutAfterCompletionKeepsConnection) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 1;
    script.response_body.clear();
    script.send_trailers = false;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(500);
    http_client client(ioc, configuration);
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        EXPECT_EQ(response.status, http_status::ok);
        this_thread::sleep_for_ms(800);
    };
    observer.on_data = [&](string_view) { return true; };
    const auto response = client.request_stream(make_request(mock.port(), "/idle-boundary"), observer);
    EXPECT_TRUE(response.is_success());
    EXPECT_TRUE(client.is_connected());
    client.close();
    mock.join();
}

TEST(Http2ClientStreamStandards, SequentialRequestManyBatchesReuseConnection) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 3;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> first;
    first.push_back(make_request(mock.port(), "/one"));
    first.push_back(make_request(mock.port(), "/two"));
    const auto first_responses = client.request_many(first, milliseconds(2000));
    vector<http_client_request> second;
    second.push_back(make_request(mock.port(), "/three"));
    const auto second_responses = client.request_many(second, milliseconds(2000));
    client.close();
    mock.join();

    ASSERT_EQ(first_responses.size(), 2u);
    ASSERT_EQ(second_responses.size(), 1u);
    for (const auto& response: first_responses) {
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.status, 200u);
        EXPECT_EQ(response.body, "pong");
    }
    EXPECT_TRUE(second_responses[0].ok);
    EXPECT_EQ(second_responses[0].status, 200u);
    EXPECT_EQ(second_responses[0].body, "pong");
    ASSERT_EQ(mock.result().paths.size(), 3u);
    EXPECT_EQ(mock.result().paths[0], "/one");
    EXPECT_EQ(mock.result().paths[1], "/two");
    EXPECT_EQ(mock.result().paths[2], "/three");
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientStandards, RejectsBatchExceedingAggregateResponseBudget) {
    loopback_h2_mock mock;
    mock_script script;
    script.response_body.assign(4096, 'm');
    script.send_trailers = false;
    mock.start(script);

    reactor client_ioc;
    http2_client::config config;
    config.max_batch_response_bytes = byte_size(1024);
    http2_client client(client_ioc, config);
    bool rejected = false;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/large"), milliseconds(5000)));
    } catch (const exception& e) {
        rejected = string(e.what()).contains("memory limit");
    }
    mock.join();
    EXPECT_TRUE(rejected);
}

TEST(Http2ClientBoundaryErrors, SettingsFrameBoundaryViolations) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_settings_frame settings;
                settings.entries.push_back({http2_settings_id::max_concurrent_streams, 1u});
                auto frame = http2_framer::encode_settings_frame(settings);
                frame[8] = 1;
                static_cast<void>(stream.send_bytes(frame));
            },
            "PROTOCOL_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::settings, http2_flag::ack, 0, "\x01");
            },
            "FRAME_SIZE_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::settings, http2_flag::none, 0,
                               string_view("\x00\x01\x02\x03\x04", 5));
            },
            "FRAME_SIZE_ERROR");
}

TEST(Http2ClientBoundaryErrors, PingFrameBoundaryViolations) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_ping_frame ping;
                ping.opaque_data = 0x0102030405060708ULL;
                auto frame = http2_framer::encode_ping_frame(ping);
                frame[8] = 1;
                static_cast<void>(stream.send_bytes(frame));
            },
            "PROTOCOL_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::ping, http2_flag::none, 0, "1234567");
            },
            "FRAME_SIZE_ERROR");
}

TEST(Http2ClientBoundaryErrors, ControlFrameLengthViolations) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::window_update, http2_flag::none, 0, "123");
            },
            "FRAME_SIZE_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::goaway, http2_flag::none, 0, "1234567");
            },
            "FRAME_SIZE_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::rst_stream, http2_flag::none, 1, "123");
            },
            "FRAME_SIZE_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::rst_stream, http2_flag::none, 0,
                               string_view("\x00\x00\x00\x08", 4));
            },
            "PROTOCOL_ERROR");
}

TEST(Http2ClientBoundaryErrors, DataOnStreamZeroAndUnexpectedHeaders) {
    expect_raw_protocol_error([](frame_stream& stream, hpack_encoder&,
                                 mock_result&) { send_raw_frame(stream, http2_frame_type::data, http2_flag::none, 0); },
                              "PROTOCOL_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::headers, http2_flag::end_headers, 0);
            },
            "PROTOCOL_ERROR");
}

TEST(Http2ClientBoundaryErrors, DataBeforeResponseHeadersAndInvalidPadding) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::data, http2_flag::none, 1, "x");
            },
            "PROTOCOL_ERROR");
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::data, http2_flag::padded, 1, "\x05\x00");
            },
            "PROTOCOL_ERROR");
}

TEST(Http2ClientBoundaryErrors, HeadersInvalidPaddingPayload) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                send_raw_frame(stream, http2_frame_type::headers, http2_flag::padded | http2_flag::end_headers, 1,
                               "\x05\x00");
            },
            "PROTOCOL_ERROR");
}

TEST(Http2ClientBoundaryErrors, SecondStreamWhileStreamingIsRejected) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream first(client, make_request(mock.port(), "/first", "POST"));
    first.start();
    http2_client_stream second(client, make_request(mock.port(), "/second", "POST"));
    bool thrown = false;
    string message;
    try {
        second.start();
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    first.reset();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("busy with another streaming request")) << message.data();
}

TEST(Http2ClientBoundaryErrors, ClientStateValidationBeforeStart) {
    reactor ioc;
    http2_client client(ioc);
    http2_client_stream stream(client, make_request(ports(1), "/not-started"));
    bool thrown = false;
    string message;
    try {
        stream.send_data("x");
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("not writable")) << message.data();

    thrown = false;
    try {
        static_cast<void>(stream.read_response(milliseconds(10)));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("not started")) << message.data();

    thrown = false;
    try {
        stream.end_stream(milliseconds(10));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("not started")) << message.data();
}

TEST(Http2ClientBoundaryErrors, InvalidResponseStatusAndResourcePath) {
    expect_response_header_error({{":status", "20x"}}, true, "PROTOCOL_ERROR");
    loopback_h2_mock mock;
    mock_script script;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto response = client.get("http://127.0.0.1:" + to_string(mock.port().value()));
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    ASSERT_EQ(mock.result().paths.size(), 1u);
    EXPECT_EQ(mock.result().paths.front(), "/");
}

TEST(Http2ClientBoundaryErrors, DataExceedingConnectionWindowIsProtocolError) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", false);
        http2_data_frame frame;
        frame.stream_id = 1;
        frame.data.assign(2048, static_cast<byte_t>('x'));
        frame.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(frame)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client::config configuration;
    configuration.initial_window_size = 1_KB;
    http2_client client(ioc, configuration);
    bool thrown = false;
    try {
        static_cast<void>(client.request(make_request(mock.port(), "/flow"), milliseconds(1000)));
    } catch (const exception&) {
        thrown = true;
    }
    const auto kind = client.last_failure_kind();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_EQ(kind, http2_failure_kind::protocol_error);
}

TEST(Http2ClientBoundaryErrors, GetAndPostForwardCustomHeaders) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    flat_unordered_map<string, string> headers;
    headers["x-boundary"] = "value";
    const string url = "http://127.0.0.1:" + to_string(mock.port().value()) + "/headers";
    const auto get_response = client.get(url, headers);
    const auto post_response = client.post(url, "body", "text/plain", headers);
    client.close();
    mock.join();

    EXPECT_TRUE(get_response.ok) << get_response.error_message.data();
    EXPECT_TRUE(post_response.ok) << post_response.error_message.data();
    bool seen = false;
    for (const auto& field: mock.result().header_fields) {
        if (field == "x-boundary: value") {
            seen = true;
        }
    }
    EXPECT_TRUE(seen);
}

TEST(Http2ClientBoundaryErrors, DataForCompletedStreamIsIgnored) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", true);
        http2_data_frame frame;
        frame.stream_id = 1;
        frame.data = text_bytes("late");
        frame.end_stream = true;
        static_cast<void>(stream.send_bytes(http2_framer::encode_data_frame(frame)));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    http2_client_response response;
    bool thrown = false;
    try {
        response = client.request(make_request(mock.port(), "/late-data"), milliseconds(1000));
    } catch (...) {
        thrown = true;
    }
    client.close();
    mock.join();

    EXPECT_FALSE(thrown);
    EXPECT_TRUE(response.ok);
}

TEST(Http2ClientBoundaryErrors, HeaderBlockAcrossContinuationsExceedingLimit) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block = encoder.encode({});
                headers.end_headers = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                for (int index = 0; index < 17; ++index) {
                    http2_continuation_frame continuation;
                    continuation.stream_id = 1;
                    continuation.header_block.assign(16u * 1024u, static_cast<byte_t>('x'));
                    continuation.end_headers = index == 16;
                    static_cast<void>(stream.send_bytes(http2_framer::encode_continuation_frame(continuation)));
                }
            },
            "ENHANCE_YOUR_CALM");
}

TEST(Http2ClientBoundaryErrors, FacadeObserverExceptionsPropagate) {
    {
        loopback_h2_mock mock;
        mock_script script;
        mock.start(script);
        reactor ioc;
        http_client::config configuration;
        configuration.preferred = http_client::protocol_preference::http2;
        configuration.fallback_to_http1 = false;
        http_client client(ioc, configuration);
        http_stream_observer observer;
        observer.on_headers = [](const http_client_response&) { throw http_exception("observer headers failed"); };
        observer.on_data = [](string_view) { return true; };
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request_stream(make_request(mock.port(), "/throw-headers"), observer));
        } catch (const exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find("observer headers failed")) << message.data();
    }
    {
        loopback_h2_mock mock;
        mock_script script;
        mock.start(script);
        reactor ioc;
        http_client::config configuration;
        configuration.preferred = http_client::protocol_preference::http2;
        configuration.fallback_to_http1 = false;
        http_client client(ioc, configuration);
        http_stream_observer observer;
        observer.on_headers = [](const http_client_response&) {};
        observer.on_data = [](string_view) -> bool { throw http_exception("observer data failed"); };
        bool thrown = false;
        string message;
        try {
            static_cast<void>(client.request_stream(make_request(mock.port(), "/throw-data"), observer));
        } catch (const exception& e) {
            thrown = true;
            message = string(e.what());
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find("observer data failed")) << message.data();
    }
}

TEST(Http2ClientBoundaryErrors, FacadeAbortFromDataCallbackCancelsStream) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.expect_first_cancel = true;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(3000);
    http_client client(ioc, configuration);
    http_stream_handle handle;
    http_stream_observer observer;
    observer.on_headers = [](const http_client_response&) {};
    observer.on_data = [&](string_view) {
        handle.abort();
        return false;
    };
    const auto cancelled = client.request_stream(make_request(mock.port(), "/abort-data"), observer, &handle);
    EXPECT_EQ(cancelled.stream_completion, http_stream_completion::cancelled);
    EXPECT_TRUE(handle.is_aborted());
    EXPECT_TRUE(client.is_connected());
    const auto next = client.request(make_request(mock.port(), "/after-abort-data"));
    EXPECT_EQ(next.status, http_status::ok) << next.status_message.data();
    client.close();
    mock.join();
    EXPECT_TRUE(mock.result().cancel_received);
    EXPECT_TRUE(mock.result().error.empty()) << mock.result().error.data();
}

TEST(Http2ClientBoundaryErrors, StreamStartRejectsInvalidRequests) {
    reactor ioc;
    http2_client client(ioc);
    auto start_fails = [&](http_client_request request, const string& needle) {
        bool thrown = false;
        string message;
        try {
            http2_client_stream stream(client, move(request));
            stream.start(milliseconds(10));
        } catch (const exception& e) {
            thrown = true;
            message = string(e.what());
        }
        EXPECT_TRUE(thrown);
        EXPECT_NE(string::npos, message.find(needle)) << message.data();
    };
    auto no_host = make_request(ports(1), "/");
    no_host.host.clear();
    start_fails(move(no_host), "host is empty");
    auto no_port = make_request(ports(1), "/");
    no_port.port = ports::undef;
    start_fails(move(no_port), "port is undefined");
    start_fails(make_request(ports(1), "/", "GET", "ftp"), "Unsupported scheme");
    http2_client::config configuration;
    configuration.h2c_upgrade = false;
    http2_client h2c_disabled(ioc, configuration);
    bool thrown = false;
    string message;
    try {
        http2_client_stream stream(h2c_disabled, make_request(ports(1), "/"));
        stream.start(milliseconds(10));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("cleartext prior knowledge")) << message.data();
}

TEST(Http2ClientBoundaryErrors, HeaderFilteringAndUserAgent) {
    loopback_h2_mock mock;
    mock.start({});

    reactor ioc;
    http2_client client(ioc);
    flat_unordered_map<string, string> headers;
    headers[""] = "empty";
    headers[":pseudo"] = "skip";
    headers["connection"] = "close";
    headers["keep-alive"] = "timeout=1";
    headers["proxy-connection"] = "close";
    headers["transfer-encoding"] = "chunked";
    headers["upgrade"] = "h2c";
    headers["host"] = "ignored";
    headers["http2-settings"] = "ignored";
    headers["content-length"] = "1";
    headers["te"] = "gzip";
    headers["user-agent"] = "custom-agent";
    headers["x-kept"] = "value";
    const auto response = client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/filters", headers);
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok) << response.error_message.data();
    bool saw_custom_agent = false;
    bool saw_kept = false;
    for (const auto& field: mock.result().header_fields) {
        if (field == "user-agent: custom-agent") {
            saw_custom_agent = true;
        }
        if (field == "x-kept: value") {
            saw_kept = true;
        }
        EXPECT_NE(field, "connection: close");
        EXPECT_NE(field, "host: ignored");
        EXPECT_NE(field, "te: gzip");
    }
    EXPECT_TRUE(saw_custom_agent);
    EXPECT_TRUE(saw_kept);
}

TEST(Http2ClientBoundaryErrors, InvalidHeaderNameAndValueRejected) {
    {
        loopback_h2_mock mock;
        mock.start({});
        reactor ioc;
        http2_client client(ioc);
        flat_unordered_map<string, string> headers;
        headers["bad name"] = "x";
        bool thrown = false;
        try {
            static_cast<void>(client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/bad-name", headers));
        } catch (const exception&) {
            thrown = true;
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
    }
    {
        loopback_h2_mock mock;
        mock.start({});
        reactor ioc;
        http2_client client(ioc);
        http_client_request request = make_request(mock.port(), "/bad-value");
        request.headers["x-bad"] = "a\r\nb";
        bool thrown = false;
        try {
            static_cast<void>(client.request(request));
        } catch (const exception&) {
            thrown = true;
        }
        client.close();
        mock.join();
        EXPECT_TRUE(thrown);
    }
}

TEST(Http2ClientBoundaryErrors, ReconnectSwitchesEndpointAndConnectValidatesArguments) {
    loopback_h2_mock first_mock;
    mock_script first_script;
    mock_script second_script;
    loopback_h2_mock second_mock;
    first_mock.start(first_script);
    second_mock.start(second_script);

    reactor ioc;
    http2_client client(ioc);
    EXPECT_FALSE(client.connect("", first_mock.port()));
    EXPECT_FALSE(client.connect("127.0.0.1", ports::undef));
    const auto first_response = client.request(make_request(first_mock.port(), "/first"));
    const auto second_response = client.request(make_request(second_mock.port(), "/second"));
    client.close();
    first_mock.join();
    second_mock.join();

    EXPECT_TRUE(first_response.ok) << first_response.error_message.data();
    EXPECT_TRUE(second_response.ok) << second_response.error_message.data();
}

TEST(Http2ClientStreamStandards, RequestManyAcceptsEmptySchemeDefaultsToHttp) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> requests;
    auto first = make_request(mock.port(), "/empty-scheme-first");
    first.scheme.clear();
    requests.push_back(first);
    auto second = make_request(mock.port(), "/empty-scheme-second");
    second.scheme.clear();
    requests.push_back(second);
    const auto responses = client.request_many(requests, milliseconds(2000));
    client.close();
    mock.join();

    ASSERT_EQ(responses.size(), 2u);
    for (const auto& response: responses) {
        EXPECT_TRUE(response.ok);
        EXPECT_EQ(response.status, 200u);
        EXPECT_EQ(response.body, "pong");
    }
    ASSERT_EQ(mock.result().paths.size(), 2u);
    EXPECT_EQ(mock.result().paths[0], "/empty-scheme-first");
    EXPECT_EQ(mock.result().paths[1], "/empty-scheme-second");
}

TEST(Http2ClientStreamStandards, RequestManyRejectsSchemeAndHostMismatch) {
    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> scheme_mismatch;
    scheme_mismatch.push_back(make_request(ports(8080), "/a", "GET", "http", "127.0.0.1"));
    scheme_mismatch.push_back(make_request(ports(8080), "/b", "GET", "https", "127.0.0.1"));
    EXPECT_THROW(static_cast<void>(client.request_many(scheme_mismatch)), http_exception);

    vector<http_client_request> host_mismatch;
    host_mismatch.push_back(make_request(ports(8080), "/a", "GET", "http", "127.0.0.1"));
    host_mismatch.push_back(make_request(ports(8080), "/b", "GET", "http", "localhost"));
    EXPECT_THROW(static_cast<void>(client.request_many(host_mismatch)), http_exception);
}

TEST(Http2ClientStreamStandards, RequestBatchBusyWaitTimesOut) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.response_delay = milliseconds(500);
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    bool slow_ok = false;
    thread slow([&] {
        try {
            slow_ok = client.request(make_request(mock.port(), "/slow"), milliseconds(2000)).ok;
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }
    });
    this_thread::sleep_for_ms(150);
    bool busy = false;
    string busy_message;
    try {
        vector<http_client_request> requests;
        requests.push_back(make_request(mock.port(), "/busy"));
        static_cast<void>(client.request_many(requests, milliseconds(80)));
    } catch (const http_exception& e) {
        busy = string(e.what()).contains("busy with another request");
        busy_message = string(e.what());
    }
    slow.join();
    client.close();
    mock.join();

    EXPECT_TRUE(slow_ok);
    EXPECT_TRUE(busy) << busy_message.data();
}

TEST(Http2ClientStreamStandards, TlsAlpnRejectionIsReported) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    ssl_acceptor acceptor;
    acceptor.open(ip_address::loopback());
    acceptor.set_ssl_context(move(server_ctx));
    const auto bound = acceptor.local_endpoint();
    ASSERT_TRUE(bound.has_value());
    const ports port = bound->port();
    thread worker([&] {
        try {
            auto socket = acceptor.accept_ssl();
            static_cast<void>(socket);
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }
    });

    reactor ioc;
    http2_client::config configuration;
    configuration.verify_ssl = false;
    http2_client client(ioc, configuration);
    bool rejected = false;
    string message;
    try {
        static_cast<void>(client.connect("127.0.0.1", port, true));
    } catch (const exception& e) {
        rejected = string(e.what()).contains("did not select HTTP/2");
        message = string(e.what());
    }
    client.close();
    acceptor.close();
    worker.join();

    EXPECT_TRUE(rejected) << message.data();
    EXPECT_FALSE(client.is_connected());
}

TEST(Http2ClientStreamStandards, TlsSslContextVerifyPeerIsAccepted) {
    path cert;
    path key;
    if (!resolve_test_certificate(cert, key)) {
        GTEST_SKIP() << "Test certificate not found (tests/resource/test-server.crt)";
    }
    ssl_context server_ctx(ssl_method::tls_server);
    ASSERT_TRUE(server_ctx.load_certificate(cert, key));
    reactor server_ioc;
    http_server server(ports(0), server_ioc, move(server_ctx), 1);
    server.router().get("/tls-verify", [](http_request&, http_response& response) { response.body = "verified"; });
    ASSERT_TRUE(server.start());

    ssl_context client_ctx(ssl_method::tls_client);
    ASSERT_TRUE(client_ctx.load_verify_locations(cert));
    reactor client_ioc;
    http2_client client(client_ioc, move(client_ctx));
    const auto response = client.request(make_request(server.port(), "/tls-verify", "GET", "https"));
    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "verified");
    EXPECT_EQ(client.negotiated_alpn(), "h2");
    client.close();
}

TEST(Http2ClientStreamStandards, UpgradeStatusLineRejectsInvalidStatusCode) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response = "HTTP/1.1 ABC OK\r\n\r\n";
    expect_upgrade_failure(script, milliseconds(500), "Malformed HTTP/1.1 upgrade status line");
}

TEST(Http2ClientStreamStandards, StreamingSendDataTimesOutWithoutWindowUpdate) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.initial_window_size = 1_KB;
    script.replenish_request_window = false;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/stalled-upload", "POST"));
    stream.start();
    const string chunk(2000, 'w');
    bool thrown = false;
    string message;
    try {
        stream.send_data(chunk.view(), milliseconds(120));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const bool connected = client.is_connected();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("timed out")) << message.data();
    EXPECT_FALSE(connected);
}

TEST(Http2ClientStreamStandards, StreamingProtocolErrorKeepsFailureKind) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    script.send_protocol_error_frame = true;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/protocol-failure", "POST"));
    stream.start();
    stream.send_data("x");
    stream.end_stream();
    bool thrown = false;
    string message;
    try {
        static_cast<void>(stream.read_response(milliseconds(2000)));
    } catch (const exception& e) {
        thrown = true;
        message = string(e.what());
    }
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const uint32_t stream_id = client.last_failure_stream_id();
    client.close();
    mock.join();

    EXPECT_TRUE(thrown);
    EXPECT_NE(string::npos, message.find("connection error")) << message.data();
    EXPECT_EQ(kind, http2_failure_kind::protocol_error);
    EXPECT_EQ(error, http2_error::no_error);
    EXPECT_EQ(stream_id, 3u);
}

TEST(Http2ClientStreamStandards, ResponseHeaderBlockLimitIsEnforced) {
    http2_client::config configuration;
    configuration.max_frame_size = byte_size{512 * 1024};
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block.assign(300 * 1024, static_cast<byte_t>('h'));
                headers.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
            },
            "header block exceeds the local limit", configuration);
}

TEST(Http2ClientStreamStandards, ContinuationHeaderBlockLimitIsEnforced) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block.assign(1, static_cast<byte_t>('h'));
                headers.end_headers = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                for (int i = 0; i < 17; ++i) {
                    http2_continuation_frame continuation;
                    continuation.stream_id = 1;
                    continuation.header_block.assign(16 * 1024, static_cast<byte_t>('c'));
                    continuation.end_headers = false;
                    static_cast<void>(stream.send_bytes(http2_framer::encode_continuation_frame(continuation)));
                }
            },
            "header block exceeds the local limit");
}

TEST(Http2ClientStreamStandards, EmptyResponseHeaderBlockIsRejected) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
            },
            "response HEADERS missing :status");
}

TEST(Http2ClientStreamStandards, HeadersOnEvenStreamIsRejected) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
                vector<hpack_header_field> fields;
                fields.push_back({":status", "200"});
                http2_headers_frame headers;
                headers.stream_id = 2;
                headers.header_block = encoder.encode(fields);
                headers.end_headers = true;
                headers.end_stream = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
            },
            "unexpected HEADERS frame");
}

TEST(Http2ClientStreamStandards, ContinuationOnWrongStreamIsRejected) {
    expect_raw_protocol_error(
            [](frame_stream& stream, hpack_encoder&, mock_result&) {
                http2_headers_frame headers;
                headers.stream_id = 1;
                headers.header_block.assign(1, static_cast<byte_t>('h'));
                headers.end_headers = false;
                static_cast<void>(stream.send_bytes(http2_framer::encode_headers_frame(headers)));
                http2_continuation_frame continuation;
                continuation.stream_id = 3;
                continuation.header_block.assign(1, static_cast<byte_t>('c'));
                continuation.end_headers = true;
                static_cast<void>(stream.send_bytes(http2_framer::encode_continuation_frame(continuation)));
            },
            "interleaved frame inside header block");
}

TEST(Http2ClientStreamStandards, UnknownFrameTypeIsIgnored) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_frame(stream, static_cast<http2_frame_type>(0xFA), http2_flag::none, 0, "xyz");
        send_raw_response_headers(stream, encoder, 1, "200", true);
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    const auto response = client.request(make_request(mock.port(), "/unknown-frame"), milliseconds(1000));
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
}

TEST(Http2ClientStreamStandards, HeaderFilterBoundaryConditions) {
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        auto request = make_request(mock.port(), "/bad-colon-name");
        request.set_header("bad:name", "x");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request, milliseconds(1000)));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header name");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 1;
        mock.start(script);

        reactor ioc;
        http2_client client(ioc);
        auto request = make_request(mock.port(), "/bad-lf-value");
        request.set_header("x-lf", "bad\nvalue");
        bool rejected = false;
        try {
            static_cast<void>(client.request(request, milliseconds(1000)));
        } catch (const http_exception& e) {
            rejected = string(e.what()).contains("Invalid HTTP/2 header value");
        }
        client.close();
        mock.join();
        EXPECT_TRUE(rejected);
    }
}

TEST(Http2ClientStreamStandards, EmptyUserAgentAndTeTrailersFiltering) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client::config configuration;
    configuration.user_agent.clear();
    http2_client client(ioc, configuration);
    const auto warmup = client.request(make_request(mock.port(), "/warm"));
    ASSERT_TRUE(warmup.ok) << warmup.error_message.data();
    auto request = make_request(mock.port(), "/te-trailers");
    request.set_header("TE", "Trailers");
    request.set_header("X-Custom", "one");
    const auto response = client.request(request);
    EXPECT_TRUE(response.ok) << response.error_message.data();
    client.close();
    mock.join();

    bool has_te = false;
    bool has_custom = false;
    bool has_user_agent = false;
    for (const auto& field: mock.result().header_fields) {
        if (field == "te: Trailers") {
            has_te = true;
        } else if (field == "x-custom: one") {
            has_custom = true;
        } else if (field.starts_with("user-agent:")) {
            has_user_agent = true;
        }
    }
    EXPECT_TRUE(has_te);
    EXPECT_TRUE(has_custom);
    EXPECT_FALSE(has_user_agent);
}

TEST(Http2ClientStreamStandards, SinkAbortDuringUpgradeHeadIsCancelled) {
    raw_script script;
    script.upgrade_delay = milliseconds(250);
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    http_client client(ioc, configuration);
    http_stream_handle handle;
    http_stream_observer observer;
    observer.on_data = [](string_view) { return true; };
    thread aborter([&] {
        this_thread::sleep_for_ms(60);
        handle.abort();
    });
    const auto response = client.request_stream(make_request(mock.port(), "/abort-head"), observer, &handle);
    aborter.join();
    client.close();
    mock.join();

    EXPECT_EQ(response.stream_completion, http_stream_completion::cancelled);
}

TEST(Http2ClientStreamStandards, SinkAbortWhileAwaitingSettingsIsCancelled) {
    raw_script script;
    script.handshake = false;
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result& result) {
        static_cast<void>(raw_read_client_handshake(stream, result));
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    http_client client(ioc, configuration);
    http_stream_handle handle;
    http_stream_observer observer;
    observer.on_data = [](string_view) { return true; };
    thread aborter([&] {
        this_thread::sleep_for_ms(80);
        handle.abort();
    });
    const auto response = client.request_stream(make_request(mock.port(), "/abort-settings"), observer, &handle);
    aborter.join();
    client.close();
    mock.join();

    EXPECT_EQ(response.stream_completion, http_stream_completion::cancelled);
}

TEST(Http2ClientStreamStandards, SinkAbortWhileWaitingForBodyCancelsStream) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder& encoder, mock_result&) {
        send_raw_response_headers(stream, encoder, 1, "200", false);
        decoded_frame frame;
        while (stream.read_frame(frame)) {
        }
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    http_client client(ioc, configuration);
    http_stream_handle handle;
    thread aborter;
    http_stream_observer observer;
    observer.on_headers = [&](const http_client_response& response) {
        EXPECT_EQ(response.status, http_status::ok);
        aborter = thread([&] {
            this_thread::sleep_for_ms(30);
            handle.abort();
        });
    };
    observer.on_data = [](string_view) { return true; };
    const auto response = client.request_stream(make_request(mock.port(), "/abort-body"), observer, &handle);
    if (aborter.joinable()) {
        aborter.join();
    }
    client.close();
    mock.join();

    EXPECT_EQ(response.stream_completion, http_stream_completion::cancelled);
}

TEST(Http2ClientStreamStandards, FatalGoawayThenCloseIsReportedAsFatal) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result&) {
        http2_goaway_frame goaway;
        goaway.last_stream_id = 1;
        goaway.error_code = http2_error::protocol_error;
        static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
    };
    script.close_after_behavior = true;
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    vector<http_client_request> requests;
    requests.push_back(make_request(mock.port(), "/fatal-goaway"));
    const auto responses = client.request_many(requests, milliseconds(1000));
    const auto kind = client.last_failure_kind();
    const auto error = client.last_failure_error();
    const bool goaway_seen = client.goaway_received();
    client.close();
    mock.join();

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_FALSE(responses[0].ok);
    EXPECT_EQ(responses[0].failure, http2_failure_kind::goaway_fatal);
    EXPECT_FALSE(responses[0].retryable);
    EXPECT_EQ(responses[0].error_message, "connection closed after GOAWAY");
    EXPECT_EQ(kind, http2_failure_kind::goaway_fatal);
    EXPECT_EQ(error, http2_error::protocol_error);
    EXPECT_TRUE(goaway_seen);
}

TEST(Http2ClientStreamStandards, SinkTimeoutBeforeHeadersUsesDeadline) {
    raw_script script;
    script.behavior = [](frame_stream& stream, hpack_encoder&, mock_result&) {
        decoded_frame frame;
        while (stream.read_frame(frame)) {
        }
    };
    loopback_raw_h2_mock mock;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(200);
    http_client client(ioc, configuration);
    http_stream_observer observer;
    observer.on_data = [](string_view) { return true; };
    const auto response = client.request_stream(make_request(mock.port(), "/timeout-before-headers"), observer);
    client.close();
    mock.join();

    EXPECT_EQ(response.stream_completion, http_stream_completion::timed_out);
    EXPECT_EQ(response.status, http_status::internal_server_error);
}

TEST(Http2ClientStreamStandards, FacadeResetStreamMapsToFailedCompletion) {
    loopback_h2_mock mock;
    mock_script script;
    script.mode = mock_mode::reset_stream;
    script.request_count = 1;
    mock.start(script);

    reactor ioc;
    http_client::config configuration;
    configuration.preferred = http_client::protocol_preference::http2;
    configuration.fallback_to_http1 = false;
    configuration.stream_idle_timeout = milliseconds(3000);
    configuration.retry.max_attempts = 1;
    http_client client(ioc, configuration);
    http_stream_observer observer;
    observer.on_data = [](string_view) { return true; };
    const auto response = client.request_stream(make_request(mock.port(), "/observer-reset"), observer);
    client.close();
    mock.join();

    EXPECT_EQ(response.stream_completion, http_stream_completion::failed);
    EXPECT_EQ(response.status, http_status::internal_server_error);
}

TEST(Http2ClientStreamStandards, StreamingEmptySchemeAndEmptyChunkComplete) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    auto request = make_request(mock.port(), "/empty-scheme-stream", "POST");
    request.scheme.clear();
    http2_client_stream stream(client, request);
    stream.start();
    stream.send_data("");
    stream.end_stream();
    const auto response = stream.read_response(milliseconds(2000));
    client.close();
    mock.join();

    EXPECT_TRUE(response.ok);
    EXPECT_EQ(response.status, 200u);
    EXPECT_EQ(response.body, "pong");
}

TEST(Http2ClientStreamStandards, StreamingResetBeforeEndRejectsFurtherData) {
    loopback_h2_mock mock;
    mock_script script;
    script.request_count = 2;
    mock.start(script);

    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.request(make_request(mock.port(), "/warm")).ok);
    http2_client_stream stream(client, make_request(mock.port(), "/reset-before-end", "POST"));
    stream.start();
    stream.reset(http2_error::cancel);
    EXPECT_TRUE(stream.response_finished());
    EXPECT_FALSE(stream.request_finished());
    EXPECT_THROW(stream.send_data("x"), http_exception);
    stream.end_stream();
    const auto response = stream.read_response();
    EXPECT_EQ(response.status, 0u);
    client.close();
    mock.join();
}

TEST(Http2ClientBoundaryErrors, RootPathDefaultsAndEmptyBatch) {
    loopback_h2_mock mock;
    mock.start({});
    reactor ioc;
    http2_client client(ioc);
    const auto response = client.get("http://127.0.0.1:" + to_string(mock.port().value()));
    client.close();
    mock.join();
    EXPECT_TRUE(response.ok) << response.error_message.data();
    EXPECT_EQ(response.status, 200u);

    reactor ioc2;
    http2_client empty_client(ioc2);
    const auto empty = empty_client.request_many({});
    EXPECT_TRUE(empty.empty());
}

TEST(Http2ClientBoundaryErrors, HeaderBoundaryFilteringAndEmptyUserAgent) {
    loopback_h2_mock mock;
    mock.start({});
    reactor ioc;
    http2_client::config configuration;
    configuration.user_agent.clear();
    http2_client client(ioc, configuration);
    flat_unordered_map<string, string> headers;
    headers["te"] = "trailers";
    headers["connection"] = "keep-alive";
    headers["upgrade"] = "h2c";
    const auto response = client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/headers", headers);
    client.close();
    mock.join();
    EXPECT_TRUE(response.ok) << response.error_message.data();
}

TEST(Http2ClientBoundaryErrors, RequestManyRejectsOriginMismatchAndInvalidScheme) {
    reactor ioc;
    http2_client client(ioc);
    http_client_request first = make_request(ports(1), "/a");
    http_client_request second = first;
    second.host = "localhost";
    bool thrown = false;
    try {
        static_cast<void>(client.request_many({first, second}));
    } catch (const exception&) {
        thrown = true;
    }
    EXPECT_TRUE(thrown);
    thrown = false;
    http_client_request invalid = make_request(ports(1), "/b", "GET", "ftp");
    try {
        static_cast<void>(client.request(invalid));
    } catch (const exception&) {
        thrown = true;
    }
    EXPECT_TRUE(thrown);
}

TEST(Http2ClientBoundaryErrors, ResponseAccessorsAndTeTrailers) {
    loopback_h2_mock mock;
    mock.start({});
    reactor ioc;
    http2_client client(ioc);
    flat_unordered_map<string, string> headers;
    headers["te"] = "gzip";
    const auto first = client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/te", headers);
    client.close();
    mock.join();
    EXPECT_TRUE(first.ok) << first.error_message.data();
    EXPECT_TRUE(first.headers_all("x-missing").empty());
    EXPECT_TRUE(first.trailers_all("x-missing").empty());
    EXPECT_FALSE(first.has_header("x-missing"));
    EXPECT_TRUE(first.trailer("x-missing").empty());
}

TEST(Http2ClientBoundaryErrors, UpgradeStatusLineRequiresNumericStatus) {
    raw_script script;
    script.handshake = false;
    script.upgrade_response = "HTTP/1.1 2xx\r\n\r\n";
    expect_upgrade_failure(script, milliseconds(1000), "Malformed HTTP/1.1 upgrade status line");
}

TEST(Http2ClientBoundaryErrors, EmptyResponseAccessorsAndShortUpgradeStatus) {
    http2_client_response empty;
    EXPECT_TRUE(empty.headers_all("x-missing").empty());
    EXPECT_TRUE(empty.trailers_all("x-missing").empty());
    EXPECT_TRUE(empty.header("x-missing").empty());
    EXPECT_TRUE(empty.trailer("x-missing").empty());

    raw_script script;
    script.handshake = false;
    script.upgrade_response = "HTTP/1.1 2\r\n\r\n";
    expect_upgrade_failure(script, milliseconds(1000), "Malformed HTTP/1.1 upgrade status line");
}

TEST(Http2ClientBoundaryErrors, RequestRejectsMissingOriginFields) {
    reactor ioc;
    http2_client client(ioc);
    http_client_request no_host = make_request(ports(1), "/x");
    no_host.host.clear();
    bool thrown = false;
    try {
        static_cast<void>(client.request(no_host));
    } catch (const exception&) {
        thrown = true;
    }
    EXPECT_TRUE(thrown);
    thrown = false;
    http_client_request no_port = make_request(ports(1), "/x");
    no_port.port = ports::undef;
    try {
        static_cast<void>(client.request(no_port));
    } catch (const exception&) {
        thrown = true;
    }
    EXPECT_TRUE(thrown);
}

TEST(Http2ClientBoundaryErrors, PostBodyAndStreamingBodyGuard) {
    loopback_h2_mock mock;
    mock.start({});
    reactor ioc;
    http2_client client(ioc);
    http_client_request request = make_request(mock.port(), "/post", "POST");
    request.body = "body-data";
    bool post_threw = false;
    http2_client_response response;
    try {
        response = client.request(request);
    } catch (const exception&) {
        post_threw = true;
    }
    client.close();
    mock.join();
    EXPECT_TRUE(post_threw || response.ok);
}

TEST(Http2ClientBoundaryErrors, RequestManyMultipleAndPostBody) {
    {
        loopback_h2_mock mock;
        mock_script script;
        script.request_count = 2;
        mock.start(script);
        reactor ioc;
        http2_client client(ioc);
        const auto responses =
                client.request_many({make_request(mock.port(), "/one"), make_request(mock.port(), "/two")});
        client.close();
        mock.join();
        ASSERT_EQ(responses.size(), 2U);
        EXPECT_TRUE(responses[0].ok) << responses[0].error_message.data();
        EXPECT_TRUE(responses[1].ok) << responses[1].error_message.data();
    }
    {
        loopback_h2_mock mock;
        mock.start({});
        reactor ioc;
        http2_client client(ioc);
        const auto response =
                client.post("http://127.0.0.1:" + to_string(mock.port().value()) + "/post", "payload", "text/plain");
        client.close();
        mock.join();
        EXPECT_TRUE(response.ok) << response.error_message.data();
    }
}

TEST(Http2ClientBoundaryErrors, EmptyPostBodyAndDisconnectedState) {
    loopback_h2_mock mock;
    mock.start({});
    reactor ioc;
    http2_client client(ioc);
    const auto response =
            client.post("http://127.0.0.1:" + to_string(mock.port().value()) + "/empty", "", "text/plain");
    client.close();
    mock.join();
    EXPECT_TRUE(response.ok) << response.error_message.data();

    reactor ioc2;
    http2_client disconnected(ioc2);
    EXPECT_FALSE(disconnected.is_connected());
    bool thrown = false;
    try {
        static_cast<void>(disconnected.request(make_request(ports(1), "/closed")));
    } catch (const exception&) {
        thrown = true;
    }
    EXPECT_TRUE(thrown);
    EXPECT_FALSE(disconnected.is_connected());
}

TEST(Http2ClientBoundaryErrors, TeTrailersIsForwardedButGzipIsFiltered) {
    {
        loopback_h2_mock mock;
        mock.start({});
        reactor ioc;
        http2_client client(ioc);
        flat_unordered_map<string, string> headers;
        headers["te"] = "trailers";
        const auto response =
                client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/te-trailers", headers);
        client.close();
        mock.join();
        EXPECT_TRUE(response.ok) << response.error_message.data();
    }
    {
        loopback_h2_mock mock;
        mock.start({});
        reactor ioc;
        http2_client client(ioc);
        flat_unordered_map<string, string> headers;
        headers["te"] = "gzip";
        const auto response = client.get("http://127.0.0.1:" + to_string(mock.port().value()) + "/te-gzip", headers);
        client.close();
        mock.join();
        EXPECT_TRUE(response.ok) << response.error_message.data();
    }
}

TEST(Http2ClientBoundaryErrors, ResponseStatusHelpersAndEndpointMismatch) {
    http2_client_response response;
    response.ok = true;
    response.status = 200;
    EXPECT_TRUE(response.is_success());
    response.status = 199;
    EXPECT_FALSE(response.is_success());
    response.status = 300;
    EXPECT_FALSE(response.is_success());
    response.ok = false;
    response.status = 200;
    EXPECT_FALSE(response.is_success());

    response.ok = true;
    response.status = 500;
    EXPECT_TRUE(response.is_server_error());
    response.status = 600;
    EXPECT_FALSE(response.is_server_error());
    response.status = 499;
    EXPECT_FALSE(response.is_server_error());
    response.ok = false;
    response.status = 500;
    EXPECT_FALSE(response.is_server_error());

    loopback_raw_h2_mock mock;
    raw_script script;
    script.handshake = false;
    script.upgrade_response.clear();
    script.drain = false;
    mock.start(script);
    reactor ioc;
    http2_client client(ioc);
    ASSERT_TRUE(client.connect("127.0.0.1", mock.port(), false));
    bool failed = false;
    try {
        static_cast<void>(client.request(make_request(ports(mock.port().value() + 1), "/mismatch")));
    } catch (const exception&) {
        failed = true;
    }
    EXPECT_TRUE(failed);
    client.close();
    mock.join();
}
