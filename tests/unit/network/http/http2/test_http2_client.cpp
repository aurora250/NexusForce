#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/network/http/http2/http2_client.hpp>
#include <NeForce/network/http/http_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <gtest/gtest.h>
#include "../../../../helper/bytes.hpp"
#include "../../../../helper/http_helpers.hpp"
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
        milliseconds response_delay{0};
        string response_body{"pong"};
        bool send_trailers{true};
        bool expect_first_cancel{false};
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
        bool reset_sent{false};
        bool cancel_received{false};
        vector<string> methods;
        vector<string> paths;
        vector<string> authorities;
        vector<uint32_t> opened_stream_ids;
        vector<uint32_t> response_order;
        size_t max_concurrent_seen{0};
        bool goaway_sent{false};
        uint32_t goaway_last_stream_id{0};
        string body;
        string error;
    };

    bool read_h2c_upgrade(frame_stream& stream, mock_result& result, string& method, string& path, string& authority,
                          string& body) {
        string head;
        if (!read_http1_head(stream, head)) {
            result.error = "http1 head read failed";
            return false;
        }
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
                        if (!headers_done) {
                            result.error = "END_STREAM before END_HEADERS";
                            return false;
                        }
                        return true;
                    }
                    break;
                }
                case http2_frame_type::continuation:
                    header_block.insert(header_block.end(), frame.payload.begin(), frame.payload.end());
                    if ((frame.flags & http2_flag::end_headers) != http2_flag::none && !finish_headers()) {
                        return false;
                    }
                    break;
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
                    if (!replenish_receive_window(stream, stream_id, byte_size{frame.payload.size()})) {
                        result.error = "receive window update send failed";
                        return false;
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
                rst.error_code = http2_error::cancel;
                static_cast<void>(stream.send_bytes(http2_framer::encode_rst_stream_frame(rst)));
                return;
            }
            if (script.mode == mock_mode::goaway) {
                http2_goaway_frame goaway;
                goaway.last_stream_id = 0;
                goaway.error_code = http2_error::enhance_your_calm;
                static_cast<void>(stream.send_bytes(http2_framer::encode_goaway_frame(goaway)));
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
