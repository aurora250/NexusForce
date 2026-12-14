#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/utility/scope.hpp>
#include <NeForce/network/http/websocket/websocket_client.hpp>
#include <NeForce/network/ssl/ssl_socket.hpp>
#include "websocket_internal.hpp"
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/socket.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr string_view websocket_guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    constexpr byte_size max_handshake_head_size = 64_KB;
    constexpr size_t max_control_payload_size = 125;
    constexpr size_t max_close_reason_size = 123;

    string_view trim_ows(const string_view text) noexcept {
        size_t begin = 0;
        size_t end = text.size();
        while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) {
            ++begin;
        }
        while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
            --end;
        }
        return text.view(begin, end - begin);
    }

    bool header_has_token(const string_view value, const string_view token) {
        size_t start = 0;
        while (start <= value.size()) {
            const size_t comma = value.find(',', start);
            const size_t end = comma == string_view::npos ? value.size() : comma;
            const string_view part = trim_ows(value.view(start, end - start));
            if (!part.empty() && part.compare_ignore_case(token) == 0) {
                return true;
            }
            if (comma == string_view::npos) {
                break;
            }
            start = comma + 1;
        }
        return false;
    }

    bool is_reserved_request_header(const string_view name) {
        static constexpr string_view reserved[] = {"host",
                                                   "upgrade",
                                                   "connection",
                                                   "sec-websocket-key",
                                                   "sec-websocket-version",
                                                   "sec-websocket-protocol",
                                                   "sec-websocket-extensions"};
        for (const string_view candidate: reserved) {
            if (name.compare_ignore_case(candidate) == 0) {
                return true;
            }
        }
        return false;
    }

    string host_header_value(const url& target) {
        string value;
        const bool ipv6_literal = target.host.contains(':');
        if (ipv6_literal) {
            value.push_back('[');
        }
        value += target.host;
        if (ipv6_literal) {
            value.push_back(']');
        }
        const ports default_port = ports::parse(target.scheme.view());
        if (!default_port || target.port != default_port) {
            value.push_back(':');
            value += to_string(static_cast<uint16_t>(target.port));
        }
        return value;
    }

    string generate_sec_websocket_key() {
        byte_t nonce[16] = {};
        const uint64_t high = secret::next_uint64();
        const uint64_t low = secret::next_uint64();
        for (size_t i = 0; i < 8; ++i) {
            nonce[i] = static_cast<byte_t>((high >> (56 - 8 * i)) & 0xFF);
            nonce[8 + i] = static_cast<byte_t>((low >> (56 - 8 * i)) & 0xFF);
        }
        return base64_encode(const_byte_view{nonce, sizeof(nonce)});
    }

    byte_vector encode_masked_frame(const websocket_opcode opcode, const string_view payload, const bool fin,
                                    const bool rsv1) {
        byte_vector frame = inner::encode_frame(opcode, payload, fin, rsv1);
        const size_t header_length = frame.size() - payload.size();
        frame[1] = static_cast<byte_t>(frame[1] | 0x80);

        const auto random_mask = secret::next_int<uint32_t>();
        byte_t mask_key[4] = {static_cast<byte_t>(random_mask & 0xFF), static_cast<byte_t>((random_mask >> 8) & 0xFF),
                              static_cast<byte_t>((random_mask >> 16) & 0xFF),
                              static_cast<byte_t>((random_mask >> 24) & 0xFF)};
        frame.insert(frame.begin() + static_cast<ptrdiff_t>(header_length), mask_key, mask_key + 4);
        if (!payload.empty()) {
            inner::apply_mask(frame.data() + header_length + 4, payload.size(), mask_key);
        }
        return frame;
    }

    bool peer_closed_now(const tcp_socket& socket) noexcept {
        if (!socket.is_open() || socket.is_ssl()) {
            return false;
        }
        char probe = 0;

        ::fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(socket.native_handle(), &read_set);
        ::timeval wait_time{};
#ifdef NEFORCE_PLATFORM_WINDOWS
        if (::select(0, &read_set, nullptr, nullptr, &wait_time) <= 0) {
            return false;
        }
#else
        if (::select(socket.native_handle() + 1, &read_set, nullptr, nullptr, &wait_time) <= 0) {
            return false;
        }
#endif
        return ::recv(socket.native_handle(), &probe, 1, MSG_PEEK) <= 0;
    }

    websocket_status close_status_for(const inner::ws_frame_error error) noexcept {
        switch (error) {
            case inner::ws_frame_error::invalid_utf8:
            case inner::ws_frame_error::invalid_payload:
                return websocket_status::invalid_frame_payload_data;
            case inner::ws_frame_error::message_too_big:
                return websocket_status::message_too_big;
            case inner::ws_frame_error::protocol_error:
            case inner::ws_frame_error::need_more_data:
            case inner::ws_frame_error::none:
            default:
                return websocket_status::protocol_error;
        }
    }

    websocket_receive_status receive_status_for(const inner::ws_frame_error error) noexcept {
        switch (error) {
            case inner::ws_frame_error::invalid_utf8:
                return websocket_receive_status::invalid_utf8;
            case inner::ws_frame_error::message_too_big:
                return websocket_receive_status::message_too_big;
            default:
                return websocket_receive_status::protocol_error;
        }
    }

    string_view error_text_for(const inner::ws_frame_error error) noexcept {
        switch (error) {
            case inner::ws_frame_error::invalid_utf8:
                return "Invalid UTF-8 text message";
            case inner::ws_frame_error::invalid_payload:
                return "Invalid compressed payload";
            case inner::ws_frame_error::message_too_big:
                return "Message exceeds size limit";
            case inner::ws_frame_error::protocol_error:
            case inner::ws_frame_error::need_more_data:
            case inner::ws_frame_error::none:
            default:
                return "WebSocket protocol error";
        }
    }
} // namespace


string compute_websocket_accept(const string_view sec_websocket_key) {
    string seed;
    seed.reserve(sec_websocket_key.size() + sizeof(websocket_guid));
    seed.append(sec_websocket_key);
    seed += websocket_guid;
    return base64_encode(sha1(seed.view()));
}

websocket_client::websocket_client(reactor& ctx) :
client_(ctx),
assembler_(make_unique<inner::message_assembler>()) {}

websocket_client::~websocket_client() {
    if (!transport_open()) {
        return;
    }
    try {
        static_cast<void>(client_.set_send_timeout(milliseconds(1000)));
        const string payload = inner::encode_close_payload(websocket_status::normal_closure, string_view{});
        static_cast<void>(write_frame(websocket_opcode::close, payload.view(), true, false));
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
        // ignore
    }
    shutdown_transport();
}

bool websocket_client::transport_open() const noexcept { return connected_ && !closed_ && client_.is_connected(); }

bool websocket_client::is_open() const noexcept { return transport_open() && !closing_; }

bool websocket_client::is_closing() const noexcept { return closing_ && !closed_; }

void websocket_client::set_ssl_context(ssl_context ctx) {
    if (client_.is_connected()) {
        NEFORCE_THROW_EXCEPTION(value_exception("Cannot change WebSocket SSL context while connected"));
    }
    client_.set_ssl_context(move(ctx));
}

void websocket_client::configure_tls(const url& target) {
    if (target.scheme != "wss") {
        if (client_.has_ssl_context()) {
            client_.clear_ssl_context();
        }
        return;
    }

    if (!client_.has_ssl_context()) {
        ssl_context ctx(ssl_method::tls_client);
        ctx.set_verify_mode(options_.verify_ssl ? ssl_verify::peer : ssl_verify::none);
        client_.set_verify_peer(options_.verify_ssl);
        client_.set_ssl_context(move(ctx));
    } else {
        client_.set_verify_peer(options_.verify_ssl);
    }

    client_.set_sni_hostname({});
}

string websocket_client::build_handshake_request(const url& target, const string_view key) const {
    string request;
    request.reserve(512);

    request += "GET ";
    request += target.path.empty() ? string("/") : target.path;
    if (!target.query.empty()) {
        request.push_back('?');
        request += target.query;
    }
    request += " HTTP/1.1\r\n";

    request += "Host: ";
    request += host_header_value(target);
    request += "\r\n";
    request += "Upgrade: websocket\r\n";
    request += "Connection: Upgrade\r\n";
    request += "Sec-WebSocket-Key: ";
    request.append(key.data(), key.size());
    request += "\r\n";
    request += "Sec-WebSocket-Version: 13\r\n";

    if (!options_.subprotocols.empty()) {
        request += "Sec-WebSocket-Protocol: ";
        for (size_t i = 0; i < options_.subprotocols.size(); ++i) {
            if (i != 0) {
                request += ", ";
            }
            request += options_.subprotocols[i];
        }
        request += "\r\n";
    }

#ifdef NEFORCE_SUPPORT_ZLIB
    if (options_.enable_permessage_deflate) {
        request += "Sec-WebSocket-Extensions: permessage-deflate; client_max_window_bits\r\n";
    }
#endif

    if (!options_.origin.empty()) {
        request += "Origin: ";
        request += options_.origin;
        request += "\r\n";
    }
    if (!options_.user_agent.empty()) {
        request += "User-Agent: ";
        request += options_.user_agent;
        request += "\r\n";
    }
    for (const auto& header: options_.headers) {
        const string_view name = header.first.view();
        if (name.empty() || is_reserved_request_header(name)) {
            continue;
        }
        request.append(name.data(), name.size());
        request += ": ";
        request += header.second;
        request += "\r\n";
    }
    request += "\r\n";
    return request;
}

void websocket_client::apply_handshake_response(const string_view head, const string& expected_accept) {
    const size_t status_end = head.find("\r\n");
    if (status_end == string_view::npos) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Malformed WebSocket handshake response"));
    }

    const string_view status_line = head.head(status_end);
    const size_t first_space = status_line.find(' ');
    if (first_space == string_view::npos) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Malformed WebSocket handshake status line"));
    }
    if (status_line.head(first_space).compare("HTTP/1.1") != 0) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Unsupported WebSocket handshake HTTP version"));
    }

    const size_t second_space = status_line.find(' ', first_space + 1);
    const string_view code_text = second_space == string_view::npos
                                          ? status_line.tail(first_space + 1)
                                          : status_line.view(first_space + 1, second_space - first_space - 1);
    if (code_text.trim().compare("101") != 0) {
        NEFORCE_THROW_EXCEPTION(
                websocket_exception("Unexpected WebSocket handshake status: " + string(code_text.trim())));
    }

    flat_unordered_map<string, string> headers;
    size_t position = status_end + 2;
    while (position < head.size()) {
        const size_t line_end = head.find("\r\n", position);
        const string_view line =
                line_end == string_view::npos ? head.tail(position) : head.view(position, line_end - position);
        if (line.empty()) {
            break;
        }
        const size_t colon = line.find(':');
        if (colon != string_view::npos) {
            string name = line.head(colon).trim();
            name.lowercase();
            const string_view value = line.tail(colon + 1).trim();
            if (!name.empty()) {
                auto found = headers.find(name);
                if (found == headers.end()) {
                    headers.emplace(move(name), value);
                } else {
                    found->second.append(", ");
                    found->second.append(value.data(), value.size());
                }
            }
        }
        if (line_end == string_view::npos) {
            break;
        }
        position = line_end + 2;
    }

    const auto header_value = [&headers](const string_view name) -> string_view {
        const auto found = headers.find(name);
        if (found == headers.end()) {
            return {};
        }
        return string_view(found->second.data(), found->second.size());
    };

    if (!header_has_token(header_value("upgrade"), "websocket")) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("WebSocket handshake response is missing Upgrade: websocket"));
    }
    if (!header_has_token(header_value("connection"), "upgrade")) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("WebSocket handshake response is missing Connection: Upgrade"));
    }
    if (trim_ows(header_value("sec-websocket-accept")).compare(expected_accept.view()) != 0) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Invalid Sec-WebSocket-Accept value"));
    }

    const string_view protocol_header = trim_ows(header_value("sec-websocket-protocol"));
    if (!protocol_header.empty()) {
        if (protocol_header.contains(',')) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Server returned multiple WebSocket subprotocols"));
        }
        bool offered = false;
        for (const auto& candidate: options_.subprotocols) {
            if (candidate.view().compare(protocol_header) == 0) {
                offered = true;
                break;
            }
        }
        if (!offered) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Server selected an unoffered WebSocket subprotocol"));
        }
        subprotocol_ = string(protocol_header);
    }

    const string_view extension_header = trim_ows(header_value("sec-websocket-extensions"));
    if (!extension_header.empty()) {
#ifdef NEFORCE_SUPPORT_ZLIB
        if (!options_.enable_permessage_deflate) {
            NEFORCE_THROW_EXCEPTION(
                    websocket_exception("Server negotiated a WebSocket extension that was not offered"));
        }
        if (extension_header.contains(',')) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Server returned multiple WebSocket extensions"));
        }
        const auto negotiated = websocket_deflate::config::negotiate(extension_header);
        if (!negotiated.active) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Unsupported WebSocket extension in handshake response"));
        }
        if (negotiated.server_max_window_bits_set) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Server returned an unoffered extension parameter"));
        }
        deflate_config_ = negotiated;
        extensions_ = string(extension_header);
#else
        NEFORCE_THROW_EXCEPTION(websocket_exception("Server negotiated an unsupported WebSocket extension"));
#endif
    }
}

void websocket_client::connect(const string& ws_url) { connect(ws_url, options{}); }

void websocket_client::connect(const string& ws_url, const options& opts) {
    if (transport_open() || closing_) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket client is already connected"));
    }
    if (opts.connect_timeout <= milliseconds(0) || opts.send_timeout <= milliseconds(0) ||
        opts.receive_timeout <= milliseconds(0) || opts.close_timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket timeouts must be positive"));
    }
    if (opts.max_message_size.is_zero()) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket max message size must be positive"));
    }

    const auto contains_line_break = [](const string_view text) noexcept {
        return text.contains('\r') || text.contains('\n');
    };
    if (contains_line_break(opts.origin.view()) || contains_line_break(opts.user_agent.view())) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket handshake header value contains a line break"));
    }
    for (const auto& header: opts.headers) {
        if (header.first.empty() || header.first.contains(':') || contains_line_break(header.first.view()) ||
            contains_line_break(header.second.view())) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid WebSocket handshake header"));
        }
    }
    for (const auto& protocol: opts.subprotocols) {
        if (protocol.empty() || protocol.contains(',') || protocol.contains(' ') || protocol.view().contains('\t')) {
            NEFORCE_THROW_EXCEPTION(value_exception("Invalid WebSocket subprotocol token"));
        }
    }

    const url target = url::parse(ws_url.view());
    if (target.scheme != "ws" && target.scheme != "wss") {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Unsupported WebSocket URL scheme: " + target.scheme));
    }
    if (target.host.empty() || !target.port) {
        NEFORCE_THROW_EXCEPTION(network_exception("WebSocket URL is missing a host or port"));
    }

    options_ = opts;
    deflate_config_ = websocket_deflate::config{};
    compressor_.reset();
    decompressor_.reset();
    subprotocol_.clear();
    extensions_.clear();
    error_.clear();
    read_buffer_.clear();
    assembler_->reset();
    assembler_->set_max_message_size(options_.max_message_size);
    assembler_->set_decompressor(nullptr);
    connected_ = false;
    closing_ = false;
    closed_ = false;
    outgoing_fragmented_ = false;
    outgoing_compressed_ = false;

    if (client_.is_connected()) {
        client_.disconnect();
    }
    configure_tls(target);

    client_.set_connect_timeout(options_.connect_timeout);
    client_.set_send_timeout(options_.send_timeout);
    client_.set_recv_timeout(options_.connect_timeout);

    if (!client_.connect(target.host, target.port)) {
        NEFORCE_THROW_EXCEPTION(network_exception("Failed to connect to WebSocket server: " + target.host));
    }

    const auto disconnect = [this]() noexcept { client_.disconnect(); };
    scope_exit<decltype(disconnect)> failed(disconnect);
    const auto deadline = steady_clock::now() + options_.connect_timeout;
    auto& socket = client_.socket();
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto* secure = socket.is_ssl() ? static_cast<ssl_socket*>(&socket) : nullptr;
    if (secure != nullptr) {
        if (!secure->set_nonblocking(true)) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Failed to configure WebSocket handshake deadline"));
        }
        secure->get_ssl_stream().set_io_deadline(deadline);
    } else if (!socket.set_send_timeout(options_.connect_timeout)) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Failed to configure WebSocket handshake timeout"));
    }
    sec_websocket_key_ = generate_sec_websocket_key();
    const string request = build_handshake_request(target, sec_websocket_key_.view());
    if (!client_.send_all(request.view())) {
        client_.disconnect();
        NEFORCE_THROW_EXCEPTION(websocket_exception("Failed to send WebSocket handshake request"));
    }

    string head;
    byte_t buffer[4096];
    size_t header_end = string::npos;
    while (header_end == string::npos) {
        if (head.size() > max_handshake_head_size.bytes()) {
            client_.disconnect();
            NEFORCE_THROW_EXCEPTION(websocket_exception("WebSocket handshake response headers are too large"));
        }
        const auto now = steady_clock::now();
        if (now >= deadline ||
            (secure == nullptr &&
             !socket.set_receive_timeout(time_cast<milliseconds>(deadline - now) + milliseconds(1)))) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("WebSocket handshake timed out"));
        }
        const ssize_t received = client_.receive(buffer, sizeof(buffer));
        if (received <= 0) {
            client_.disconnect();
            NEFORCE_THROW_EXCEPTION(websocket_exception("WebSocket handshake timed out or connection closed"));
        }
        head.append(reinterpret_cast<const char*>(buffer), static_cast<size_t>(received));
        header_end = head.find("\r\n\r\n");
    }

    const size_t body_start = header_end + 4;
    if (head.size() > body_start) {
        const auto* leftover = reinterpret_cast<const byte_t*>(head.data() + body_start);
        read_buffer_.insert(read_buffer_.end(), leftover, leftover + (head.size() - body_start));
    }

    try {
        apply_handshake_response(string_view(head.data(), header_end),
                                 compute_websocket_accept(sec_websocket_key_.view()));
    } catch (...) {
        client_.disconnect();
        read_buffer_.clear();
        throw;
    }

#ifdef NEFORCE_SUPPORT_ZLIB
    if (deflate_config_.active) {
        compressor_ = make_unique<websocket_deflate>(true, deflate_config_.client_max_window_bits,
                                                     deflate_config_.client_no_context_takeover);
        decompressor_ = make_unique<websocket_deflate>(false, deflate_config_.server_max_window_bits,
                                                       deflate_config_.server_no_context_takeover);
    }
#endif
    assembler_->set_decompressor(decompressor_.get());

    if (secure != nullptr) {
        secure->get_ssl_stream().set_io_deadline(none);
        if (!secure->set_nonblocking(false)) {
            NEFORCE_THROW_EXCEPTION(websocket_exception("Failed to restore WebSocket socket mode"));
        }
    }
    if (!socket.set_send_timeout(options_.send_timeout) || !socket.set_receive_timeout(options_.receive_timeout)) {
        NEFORCE_THROW_EXCEPTION(websocket_exception("Failed to set WebSocket I/O timeouts"));
    }
    client_.set_recv_timeout(options_.receive_timeout);
    connected_ = true;
    failed.release();
}

bool websocket_client::write_frame(const websocket_opcode opcode, const string_view payload, const bool fin,
                                   const bool rsv1) {
    if (!transport_open()) {
        return false;
    }
    const byte_vector frame = encode_masked_frame(opcode, payload, fin, rsv1);
    if (!client_.send_all(frame.data(), frame.size())) {
        error_ = "WebSocket frame send failed";
        shutdown_transport();
        return false;
    }
    return true;
}

websocket_client::read_result websocket_client::read_more(const milliseconds timeout) {
    if (!transport_open()) {
        return read_result::closed;
    }

    tcp_socket* socket = nullptr;
    try {
        socket = &client_.socket();
    } catch (const exception&) {
        return read_result::closed;
    }

    static_cast<void>(socket->set_receive_timeout(timeout));
    const auto start = steady_clock::now();
    byte_t buffer[8192];
    ssize_t received = 0;
    bool failed = false;
    bool timed_out = false;
    try {
        received = socket->receive(memory_view<char>(reinterpret_cast<char*>(buffer), sizeof(buffer)));
    } catch (const socket_exception& e) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        timed_out = e.code().value() == static_cast<int>(WSAETIMEDOUT);
#endif
        error_ = e.what();
        failed = true;
    } catch (const exception& e) {
        error_ = e.what();
        failed = true;
    }

    if (!failed && received > 0) {
        read_buffer_.insert(read_buffer_.end(), buffer, buffer + received);
        return read_result::data;
    }

    if (socket->is_ssl()) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
        auto* secure = static_cast<ssl_socket*>(socket);
        if (secure->read_would_block()) {
            return read_result::timeout;
        }
        const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
        if (elapsed >= timeout) {
            // Windows surfaces SO_RCVTIMEO as a generic SSL read error.
            return read_result::timeout;
        }
        return read_result::closed;
    }

    if (peer_closed_now(*socket)) {
        return read_result::closed;
    }
    if (failed) {
        if (timed_out) {
            return read_result::timeout;
        }
        const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);
        if (elapsed >= timeout) {
            // Windows surfaces SO_RCVTIMEO as a generic receive error.
            return read_result::timeout;
        }
        return read_result::error;
    }
    return read_result::timeout;
}

bool websocket_client::process_read_buffer(websocket_client_message& message) {
    while (read_buffer_.size() >= 2) {
        inner::ws_frame_header_info header;
        const auto error = inner::parse_frame_header(read_buffer_.data(), read_buffer_.size(), false,
                                                     deflate_config_.active, options_.max_message_size, header);
        if (error == inner::ws_frame_error::need_more_data) {
            return false;
        }
        if (error != inner::ws_frame_error::none) {
            protocol_failure(message, error);
            return true;
        }

        const auto payload_length = static_cast<size_t>(header.payload_length);
        const size_t available = read_buffer_.size() - header.header_length;
        if (payload_length > available) {
            return false;
        }
        const size_t total = header.header_length + payload_length;

        string payload;
        if (payload_length > 0) {
            payload.assign(reinterpret_cast<const char*>(read_buffer_.data() + header.header_length), payload_length);
        }
        read_buffer_.erase(read_buffer_.begin(), read_buffer_.begin() + static_cast<ptrdiff_t>(total));

        switch (header.opcode) {
            case websocket_opcode::ping: {
                if (!write_frame(websocket_opcode::pong, payload.view(), true, false)) {
                    message.status = websocket_receive_status::transport_error;
                    message.error = error_.empty() ? "Failed to send Pong frame" : error_;
                    return true;
                }
                break;
            }
            case websocket_opcode::pong: {
                break;
            }
            case websocket_opcode::close: {
                handle_close_frame(payload.view(), message);
                return true;
            }
            case websocket_opcode::text:
            case websocket_opcode::binary:
            case websocket_opcode::continuation: {
                const auto outcome = assembler_->push(header, move(payload));
                if (outcome.error != inner::ws_frame_error::none) {
                    protocol_failure(message, outcome.error);
                    return true;
                }
                if (outcome.complete) {
                    message.status = websocket_receive_status::message;
                    message.opcode = outcome.opcode;
                    message.data = outcome.data;
                    return true;
                }
                break;
            }
            default: {
                protocol_failure(message, inner::ws_frame_error::protocol_error);
                return true;
            }
        }
    }
    return false;
}

void websocket_client::handle_close_frame(const string_view payload, websocket_client_message& message) {
    const auto info = inner::parse_close_payload(payload);
    if (info.error != inner::ws_frame_error::none) {
        protocol_failure(message, info.error);
        return;
    }

    message.status = websocket_receive_status::closed;
    message.opcode = websocket_opcode::close;
    message.has_close_status = info.has_status;
    message.close_status = info.has_status ? info.status : websocket_status::no_status_rcvd;
    message.close_reason = info.reason;

    assembler_->reset();
    if (transport_open() && !closing_) {
        if (info.has_status) {
            const string echo = inner::encode_close_payload(info.status, string_view{});
            write_frame(websocket_opcode::close, echo.view(), true, false);
        } else {
            // RFC 6455 §5.5.1: echo an empty Close frame instead of fabricating a status code.
            write_frame(websocket_opcode::close, string_view{}, true, false);
        }
    }
    shutdown_transport();
}

void websocket_client::protocol_failure(websocket_client_message& message, const inner::ws_frame_error error) {
    const websocket_status status = close_status_for(error);
    const string_view text = error_text_for(error);

    error_ = text;
    message.status = receive_status_for(error);
    message.opcode = websocket_opcode::close;
    message.has_close_status = true;
    message.close_status = status;
    message.error = text;
    assembler_->reset();

    if (transport_open()) {
        const string payload = inner::encode_close_payload(status, string_view(text));
        write_frame(websocket_opcode::close, payload.view(), true, false);
    }
    shutdown_transport();
}

void websocket_client::shutdown_transport() noexcept {
    connected_ = false;
    closing_ = false;
    closed_ = true;
    outgoing_fragmented_ = false;
    outgoing_compressed_ = false;
    assembler_->reset();
    read_buffer_.clear();
    try {
        if (client_.is_connected()) {
            client_.disconnect();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception&) {
        // ignore
    }
}

bool websocket_client::send_text(const string_view text, const bool fin) {
    if (!is_open()) {
        return false;
    }
    if (outgoing_fragmented_) {
        NEFORCE_THROW_EXCEPTION(value_exception("A fragmented WebSocket message is already in progress"));
    }
    if (fin && !inner::is_valid_utf8(text)) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket text message is not valid UTF-8"));
    }

    string payload(text.data(), text.size());
    bool compressed = false;
#ifdef NEFORCE_SUPPORT_ZLIB
    if (compressor_) {
        try {
            payload = compressor_->process(payload.view(), fin);
        } catch (const exception& e) {
            error_ = e.what();
            shutdown_transport();
            return false;
        }
        compressed = true;
    }
#endif

    if (!write_frame(websocket_opcode::text, payload.view(), fin, compressed)) {
        return false;
    }
    if (fin) {
        outgoing_fragmented_ = false;
        outgoing_compressed_ = false;
    } else {
        outgoing_fragmented_ = true;
        outgoing_compressed_ = compressed;
    }
    return true;
}

bool websocket_client::send_binary(const string_view data, const bool fin) {
    if (!is_open()) {
        return false;
    }
    if (outgoing_fragmented_) {
        NEFORCE_THROW_EXCEPTION(value_exception("A fragmented WebSocket message is already in progress"));
    }

    string payload(data.data(), data.size());
    bool compressed = false;
#ifdef NEFORCE_SUPPORT_ZLIB
    if (compressor_) {
        try {
            payload = compressor_->process(payload.view(), fin);
        } catch (const exception& e) {
            error_ = e.what();
            shutdown_transport();
            return false;
        }
        compressed = true;
    }
#endif

    if (!write_frame(websocket_opcode::binary, payload.view(), fin, compressed)) {
        return false;
    }
    if (fin) {
        outgoing_fragmented_ = false;
        outgoing_compressed_ = false;
    } else {
        outgoing_fragmented_ = true;
        outgoing_compressed_ = compressed;
    }
    return true;
}

bool websocket_client::send_continuation(const string_view data, const bool fin) {
    if (!is_open()) {
        return false;
    }
    if (!outgoing_fragmented_) {
        NEFORCE_THROW_EXCEPTION(value_exception("No fragmented WebSocket message is in progress"));
    }

    string payload(data.data(), data.size());
#ifdef NEFORCE_SUPPORT_ZLIB
    if (compressor_ && outgoing_compressed_) {
        try {
            payload = compressor_->process(payload.view(), fin);
        } catch (const exception& e) {
            error_ = e.what();
            shutdown_transport();
            return false;
        }
    }
#endif

    if (!write_frame(websocket_opcode::continuation, payload.view(), fin, false)) {
        return false;
    }
    if (fin) {
        outgoing_fragmented_ = false;
        outgoing_compressed_ = false;
    }
    return true;
}

bool websocket_client::ping(const string_view payload) {
    if (payload.size() > max_control_payload_size) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket Ping payload exceeds 125 bytes"));
    }
    return write_frame(websocket_opcode::ping, payload, true, false);
}

bool websocket_client::send_pong(const string_view payload) {
    if (payload.size() > max_control_payload_size) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket Pong payload exceeds 125 bytes"));
    }
    return write_frame(websocket_opcode::pong, payload, true, false);
}

void websocket_client::close(const websocket_status status, const string_view reason) {
    if (!inner::is_sendable_close_status(static_cast<uint16_t>(status))) {
        NEFORCE_THROW_EXCEPTION(value_exception("Invalid WebSocket close status code"));
    }
    if (reason.size() > max_close_reason_size) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket close reason exceeds 123 bytes"));
    }
    if (!reason.empty() && !inner::is_valid_utf8(reason)) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket close reason is not valid UTF-8"));
    }

    if (!transport_open()) {
        shutdown_transport();
        return;
    }

    if (!closing_) {
        const string payload = inner::encode_close_payload(status, reason);
        if (!write_frame(websocket_opcode::close, payload.view(), true, false)) {
            shutdown_transport();
            return;
        }
        closing_ = true;
    }

    const auto deadline = steady_clock::now() + options_.close_timeout;
    while (transport_open()) {
        const auto remaining = time_cast<milliseconds>(deadline - steady_clock::now());
        if (remaining <= milliseconds(0)) {
            break;
        }
        const auto message = receive(remaining);
        if (message.status != websocket_receive_status::message) {
            break;
        }
    }
    shutdown_transport();
}

websocket_client_message websocket_client::receive() { return receive(options_.receive_timeout); }

websocket_client_message websocket_client::receive(const milliseconds timeout) {
    if (timeout <= milliseconds(0)) {
        NEFORCE_THROW_EXCEPTION(value_exception("WebSocket receive timeout must be positive"));
    }

    websocket_client_message message;
    if (!transport_open()) {
        message.status = websocket_receive_status::closed;
        message.close_status = websocket_status::abnormal_closure;
        return message;
    }

    const auto deadline = steady_clock::now() + timeout;
    while (true) {
        if (process_read_buffer(message)) {
            return message;
        }

        const auto remaining = time_cast<milliseconds>(deadline - steady_clock::now());
        if (remaining <= milliseconds(0)) {
            message.status = websocket_receive_status::timeout;
            return message;
        }

        switch (read_more(remaining)) {
            case read_result::data:
                break;
            case read_result::timeout:
                message.status = websocket_receive_status::timeout;
                return message;
            case read_result::closed:
                message.status = websocket_receive_status::closed;
                message.close_status = websocket_status::abnormal_closure;
                shutdown_transport();
                return message;
            case read_result::error:
                message.status = websocket_receive_status::transport_error;
                message.error = error_;
                shutdown_transport();
                return message;
        }
    }
}

const string& websocket_client::subprotocol() const noexcept { return subprotocol_; }

bool websocket_client::deflate_active() const noexcept { return deflate_config_.active; }

const websocket_deflate::config& websocket_client::deflate_config() const noexcept { return deflate_config_; }

const string& websocket_client::extensions() const noexcept { return extensions_; }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
