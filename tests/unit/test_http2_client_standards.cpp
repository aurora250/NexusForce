#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/http2/http2_client.hpp>
#include <NeForce/network/http/http_server.hpp>
#include <NeForce/network/tcp/tcp_acceptor.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    byte_vector to_bytes(const string_view view) {
        byte_vector bytes;
        bytes.reserve(view.size());
        for (const char c: view) {
            bytes.push_back(static_cast<byte_t>(c));
        }
        return bytes;
    }

    string to_string_of(const byte_vector& bytes) {
        return string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    uint16_t read_be16(const byte_t* data) { return static_cast<uint16_t>((data[0] << 8) | data[1]); }

    uint32_t read_be32(const byte_t* data) {
        return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
               (static_cast<uint32_t>(data[2]) << 8) | static_cast<uint32_t>(data[3]);
    }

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
            frame.entries.push_back({static_cast<http2_settings_id>(read_be16(data)), read_be32(data + 2)});
        }
        return frame;
    }

    byte_size settings_initial_window(const decoded_frame& settings,
                                      const byte_size fallback = http2_default_initial_window_size) {
        for (size_t offset = 0; offset + 6 <= settings.payload.size(); offset += 6) {
            const auto* data = settings.payload.data() + offset;
            if (static_cast<http2_settings_id>(read_be16(data)) == http2_settings_id::initial_window_size) {
                return byte_size{read_be32(data + 2)};
            }
        }
        return fallback;
    }

    enum class mock_mode : uint8_t {
        respond,
        ping_before_response,
        reset_stream,
        goaway,
    };

    struct mock_script {
        mock_mode mode{mock_mode::respond};
        byte_size initial_window_size{http2_default_initial_window_size};
        int request_count{1};
        string response_body{"pong"};
        bool send_trailers{true};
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
        vector<string> methods;
        vector<string> paths;
        vector<string> authorities;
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
            body = to_string_of(payload);
        }

        static const byte_vector switching = to_bytes("HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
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
        result.client_preface_ok = to_string_of(preface) == string(http2_client_preface);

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
        settings.entries.push_back({http2_settings_id::max_concurrent_streams, 64});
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
                            string& method, string& path, string& authority, string& body) {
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
                    if (frame.payload.size() > result.max_data_frame_size) {
                        result.max_data_frame_size = frame.payload.size();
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
                const byte_size increment{read_be32(frame.payload.data()) & 0x7FFFFFFF};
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

        bool request_ready = true;
        for (int index = 0; index < script.request_count; ++index) {
            if (!request_ready) {
                method.clear();
                path.clear();
                authority.clear();
                body.clear();
                if (!read_frame_request(stream, decoder, result, stream_id, method, path, authority, body)) {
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

    bool resolve_test_certificate(path& cert, path& key) {
        path base = path::current_path();
        for (int depth = 0; depth < 5; ++depth) {
            const path cert_candidate = base / "tests/resource/test-server.crt";
            const path key_candidate = base / "tests/resource/test-server.key";
            if (cert_candidate.exists() && key_candidate.exists()) {
                cert = cert_candidate;
                key = key_candidate;
                return true;
            }
            base = base.parent_path();
        }
        return false;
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
    server.router().get("/secure", [](http_request&, http_response& response) { response.body = "secure-h2"; });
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
}
