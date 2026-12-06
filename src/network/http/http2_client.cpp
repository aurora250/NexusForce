#include <NeForce/core/encoding/base64.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/http2_client.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/util/url.hpp>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <poll.h>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_HTTP__

namespace {
    constexpr auto h2_read_chunk_size = 16_KB;
    constexpr int h2_max_wait_slice_ms = 60000;
    constexpr auto h2_max_upgrade_head_size = 16_KB;

    bool wait_socket_readable(const socket_base& socket, const int timeout_ms) noexcept {
#ifdef NEFORCE_PLATFORM_WINDOWS
        ::fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(socket.native_handle(), &read_set);
        ::timeval wait_time{};
        wait_time.tv_sec = timeout_ms / 1000;
        wait_time.tv_usec = static_cast<long>((timeout_ms % 1000) * 1000);
        return ::select(0, &read_set, nullptr, nullptr, &wait_time) > 0;
#else
        ::pollfd descriptor{};
        descriptor.fd = socket.native_handle();
        descriptor.events = POLLIN;
        return ::poll(&descriptor, 1, timeout_ms) > 0;
#endif
    }

    bool host_is_ip_literal(const string& host) noexcept {
        if (host.contains(':')) {
            return true;
        }
        if (host.empty()) {
            return false;
        }
        for (const char c: host) {
            if (!((c >= '0' && c <= '9') || c == '.')) {
                return false;
            }
        }
        return true;
    }

    string_view http2_error_name(const http2_error code) noexcept {
        switch (code) {
            case http2_error::no_error:
                return "NO_ERROR";
            case http2_error::protocol_error:
                return "PROTOCOL_ERROR";
            case http2_error::internal_error:
                return "INTERNAL_ERROR";
            case http2_error::flow_control_error:
                return "FLOW_CONTROL_ERROR";
            case http2_error::settings_timeout:
                return "SETTINGS_TIMEOUT";
            case http2_error::stream_closed:
                return "STREAM_CLOSED";
            case http2_error::frame_size_error:
                return "FRAME_SIZE_ERROR";
            case http2_error::refused_stream:
                return "REFUSED_STREAM";
            case http2_error::cancel:
                return "CANCEL";
            case http2_error::compression_error:
                return "COMPRESSION_ERROR";
            case http2_error::connect_error:
                return "CONNECT_ERROR";
            case http2_error::enhance_your_calm:
                return "ENHANCE_YOUR_CALM";
            case http2_error::inadequate_security:
                return "INADEQUATE_SECURITY";
            case http2_error::http_1_1_required:
                return "HTTP_1_1_REQUIRED";
            default:
                return "UNKNOWN_ERROR";
        }
    }

    void append_be32(byte_vector& out, const uint32_t value) {
        out.push_back(static_cast<byte_t>((value >> 24) & 0xFF));
        out.push_back(static_cast<byte_t>((value >> 16) & 0xFF));
        out.push_back(static_cast<byte_t>((value >> 8) & 0xFF));
        out.push_back(static_cast<byte_t>(value & 0xFF));
    }

    http_client_request parse_request_url(const string& url_str) {
        const url parsed = url::parse(url_str.view());
        http_client_request req;
        req.scheme = parsed.scheme;
        req.host = parsed.host;
        req.port = parsed.port;
        string path = parsed.path;
        if (!parsed.query.empty()) {
            path += "?";
            path += parsed.query;
        }
        if (path.empty()) {
            path = "/";
        }
        req.path = move(path);
        return req;
    }

    bool parse_status_code(const string_view value, uint16_t& code) noexcept {
        if (value.empty() || value.size() > 3) {
            return false;
        }
        uint32_t parsed = 0;
        for (const char c: value) {
            if (!is_digit(c)) {
                return false;
            }
            parsed = parsed * 10 + static_cast<uint32_t>(c - '0');
        }
        if (parsed > 999) {
            return false;
        }
        code = static_cast<uint16_t>(parsed);
        return true;
    }
} // namespace


string_view http2_client_response::header(const string& key) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second.empty() ? "" : entry.second[0].view();
        }
    }
    return "";
}

const vector<string>& http2_client_response::headers_all(const string& key) const {
    static const vector<string> empty;
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second;
        }
    }
    return empty;
}

bool http2_client_response::has_header(const string& key) const {
    for (const auto& entry: headers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return true;
        }
    }
    return false;
}

string_view http2_client_response::trailer(const string& key) const {
    for (const auto& entry: trailers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second.empty() ? string_view{} : entry.second[0].view();
        }
    }
    return "";
}

const vector<string>& http2_client_response::trailers_all(const string& key) const {
    static const vector<string> empty;
    for (const auto& entry: trailers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return entry.second;
        }
    }
    return empty;
}

bool http2_client_response::has_trailer(const string& key) const {
    for (const auto& entry: trailers) {
        if (entry.first.compare_ignore_case(key.view()) == 0) {
            return true;
        }
    }
    return false;
}

string_view http2_client_response::content_type() const { return header("content-type"); }


http2_client::http2_client(reactor& ioc) :
http2_client(ioc, config{}) {}

http2_client::http2_client(reactor& ioc, config cfg) :
client_(ioc),
ctx_(&ioc),
config_(move(cfg)) {
    apply_config();
}

http2_client::http2_client(reactor& ioc, ssl_context ctx) :
http2_client(ioc, move(ctx), config{}) {}

http2_client::http2_client(reactor& ioc, ssl_context ctx, config cfg) :
client_(ioc),
ctx_(&ioc),
config_(move(cfg)),
ssl_context_(move(ctx)) {
    apply_config();
}

http2_client::~http2_client() {
    try {
        close();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (const exception& e) {
        NEFORCE_REPORT_EXCEPTION(e);
    }
}

void http2_client::apply_config() {
    if (config_.connect_timeout > milliseconds(0)) {
        client_.set_connect_timeout(config_.connect_timeout);
    }
    if (config_.send_timeout > milliseconds(0)) {
        client_.set_send_timeout(config_.send_timeout);
    }
    if (config_.receive_timeout > milliseconds(0)) {
        client_.set_recv_timeout(config_.receive_timeout);
    }

    static constexpr byte_size zero_size{};

    if (config_.header_table_size > zero_size) {
        local_settings_.set(http2_settings_id::header_table_size, config_.header_table_size.bytes());
        decoder_.set_max_table_size(config_.header_table_size);
    }
    local_settings_.set(http2_settings_id::enable_push, config_.enable_push ? 1u : 0u);
    if (config_.max_concurrent_streams > 0) {
        local_settings_.set(http2_settings_id::max_concurrent_streams, config_.max_concurrent_streams);
    }
    if (config_.initial_window_size > zero_size && config_.initial_window_size <= http2_max_window_size) {
        local_settings_.set(http2_settings_id::initial_window_size, config_.initial_window_size.bytes());
    }
    if (config_.max_frame_size >= http2_min_max_frame_size && config_.max_frame_size <= http2_max_max_frame_size) {
        local_settings_.set(http2_settings_id::max_frame_size, config_.max_frame_size.bytes());
    }
    if (config_.max_header_list_size > zero_size) {
        local_settings_.set(http2_settings_id::max_header_list_size, config_.max_header_list_size.bytes());
    }
    framer_.set_max_frame_size(local_settings_.max_frame_size());
}

void http2_client::set_config(config cfg) {
    lock<recursive_mutex> lk(mutex_);
    config_ = move(cfg);
    apply_config();
    if (connected_) {
        close();
    }
}

const http2_client::config& http2_client::get_config() const noexcept { return config_; }

void http2_client::set_ssl_context(ssl_context ctx) {
    lock<recursive_mutex> lk(mutex_);
    if (connected_) {
        close();
    }
    ssl_context_ = move(ctx);
}

void http2_client::reset_session_state() {
    try {
        framer_ = http2_framer();
        framer_.set_max_frame_size(local_settings_.max_frame_size());
        encoder_ = hpack_encoder(http2_default_header_table_size);
        decoder_ = hpack_decoder(local_settings_.header_table_size());
        send_flow_control_ = http2_flow_control(http2_default_initial_window_size);
        receive_flow_control_ = http2_flow_control(http2_default_initial_window_size);
    } catch (...) {
        return;
    }
    exchange_ = exchange_state{};
    pending_input_.clear();
    outbound_.clear();
    remote_settings_ = http2_settings();
    receive_flow_control_.set_initial_window(local_settings_.initial_window_size());
    next_stream_id_ = 1;
    last_used_stream_id_ = 0;
    header_block_stream_ = 0;
    preface_sent_ = false;
    h2c_upgrade_pending_ = false;
    awaiting_peer_settings_ = true;
    peer_settings_acked_ = false;
    goaway_received_ = false;
    goaway_last_stream_id_ = 0;
    goaway_error_ = http2_error::no_error;
    connection_failed_ = false;
}

bool http2_client::connection_matches(const string& host, const ports port, const bool use_tls) const noexcept {
    return connected_ && !connection_failed_ && !goaway_received_ && tls_ == use_tls && connected_host_ == host &&
           connected_port_ == port;
}

void http2_client::open_tls(const string& host) {
    ssl_context ctx = ssl_context_.has_value() ? ssl_context_->share() : ssl_context(ssl_method::tls_client);
    ctx.set_verify_mode(config_.verify_ssl ? ssl_verify::peer : ssl_verify::none);
    ctx.set_alpn_protos({"h2"});
    client_.set_verify_peer(config_.verify_ssl);
    // RFC 6066 §3: SNI carries a host name; IP literals are not valid server names and must not be sent.
    if (!host_is_ip_literal(host)) {
        client_.set_sni_hostname(host);
    }
    client_.set_ssl_context(move(ctx));
}

void http2_client::open_transport(const string& host, const ports port, const bool use_tls) {
    if (client_.is_connected()) {
        client_.disconnect();
    }
    try {
        if (client_.has_ssl_context()) {
            client_.clear_ssl_context();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }

    reset_session_state();

    if (use_tls) {
        open_tls(host);
    }

    if (!client_.connect(host, port)) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(
                http_exception("Failed to connect HTTP/2 endpoint " + host + ":" + to_string(port.value())));
    }

    connected_ = true;
    tls_ = use_tls;
    connected_host_ = host;
    connected_port_ = port;

    if (!use_tls) {
        h2c_upgrade_pending_ = true;
        return;
    }

    string alpn;
    try {
        alpn = client_.get_ssl_socket().get_alpn_negotiated();
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
    }
    if (alpn != "h2") {
        connection_failed_ = true;
        client_.disconnect();
        connected_ = false;
        NEFORCE_THROW_EXCEPTION(http_exception("TLS ALPN negotiation did not select HTTP/2 (h2)"));
    }
    send_connection_preface();
}

bool http2_client::connect(const string& host, const ports port, const bool use_tls) {
    lock<recursive_mutex> lk(mutex_);
    if (host.empty() || !static_cast<bool>(port)) {
        return false;
    }
    if (connection_matches(host, port, use_tls)) {
        return true;
    }
    close();
    open_transport(host, port, use_tls);
    return connected_;
}

void http2_client::close() {
    lock<recursive_mutex> lk(mutex_);
    if (client_.is_connected()) {
        if (connected_ && preface_sent_ && !connection_failed_ && !goaway_received_) {
            try {
                http2_goaway_frame goaway;
                goaway.last_stream_id = last_used_stream_id_;
                goaway.error_code = http2_error::no_error;
                const byte_vector frame = http2_framer::encode_goaway_frame(goaway);
                client_.send_all(string_view(reinterpret_cast<const char*>(frame.data()), frame.size()));
                // NOLINTNEXTLINE(bugprone-empty-catch)
            } catch (...) {
                // ignore
            }
        }
        try {
            client_.disconnect();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    }
    connected_ = false;
    tls_ = false;
    connected_host_.clear();
    connected_port_ = ports::undef;
    reset_session_state();
}

bool http2_client::is_connected() const noexcept { return connected_ && !connection_failed_ && client_.is_connected(); }

string http2_client::negotiated_alpn() const {
    if (!connected_ || !tls_) {
        return {};
    }
    try {
        return client_.get_ssl_socket().get_alpn_negotiated();
    } catch (...) {
        return {};
    }
}

const http2_settings& http2_client::remote_settings() const noexcept { return remote_settings_; }

uint32_t http2_client::last_stream_id() const noexcept { return last_used_stream_id_; }

byte_size http2_client::remote_frame_size() const noexcept {
    const byte_size size = remote_settings_.max_frame_size();
    if (size < http2_min_max_frame_size || size > http2_max_max_frame_size) {
        return http2_max_frame_size;
    }
    return size;
}

vector<http2_settings_entry> http2_client::local_settings_entries() const {
    vector<http2_settings_entry> entries;
    entries.push_back({http2_settings_id::header_table_size, local_settings_.header_table_size().bytes32()});
    entries.push_back({http2_settings_id::enable_push, config_.enable_push ? 1u : 0u});
    entries.push_back({http2_settings_id::max_concurrent_streams, local_settings_.max_concurrent_streams()});
    entries.push_back({http2_settings_id::initial_window_size, local_settings_.initial_window_size().bytes32()});
    byte_size max_frame_size = local_settings_.max_frame_size();
    if (max_frame_size < http2_min_max_frame_size || max_frame_size > http2_max_max_frame_size) {
        max_frame_size = http2_max_frame_size;
    }
    entries.push_back({http2_settings_id::max_frame_size, max_frame_size.bytes32()});
    entries.push_back({http2_settings_id::max_header_list_size, local_settings_.max_header_list_size()});
    return entries;
}

void http2_client::send_connection_preface() {
    byte_vector bytes;
    bytes.reserve(http2_client_preface.size() + 64);
    for (const char c: http2_client_preface) {
        bytes.push_back(static_cast<byte_t>(c));
    }
    http2_settings_frame settings;
    settings.entries = local_settings_entries();
    const byte_vector frame = http2_framer::encode_settings_frame(settings);
    bytes.insert(bytes.end(), frame.begin(), frame.end());
    send_bytes(bytes);
    preface_sent_ = true;
}

void http2_client::send_bytes(const byte_vector& bytes) {
    if (bytes.empty()) {
        return;
    }
    if (!client_.is_connected()) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 connection is not open"));
    }
    if (!client_.send_all(string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()))) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to send HTTP/2 data"));
    }
}

void http2_client::write_frame(const byte_vector& frame) {
    if (frame.empty()) {
        return;
    }
    outbound_.insert(outbound_.end(), frame.begin(), frame.end());
}

void http2_client::flush_output() {
    if (outbound_.empty()) {
        return;
    }
    byte_vector bytes;
    bytes.swap(outbound_);
    send_bytes(bytes);
}

bool http2_client::wait_readable_once(const int timeout_ms) const {
    if (!client_.is_connected()) {
        return false;
    }
    return wait_socket_readable(client_.socket(), timeout_ms);
}

void http2_client::feed(const byte_t* data, const size_t len) {
    framer_.decode_frames(
            data, len,
            [this](const http2_frame_type type, const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                   const size_t payload_len) { handle_frame(type, flags, stream_id, payload, payload_len); });
    if (framer_.has_error()) {
        connection_error(framer_.error(), "frame validation failure");
    }
    flush_output();
}

bool http2_client::pump_once(const steady_clock::time_point deadline) {
    if (!pending_input_.empty()) {
        byte_vector chunk;
        chunk.swap(pending_input_);
        feed(chunk.data(), chunk.size());
        return true;
    }
    if (!client_.is_connected()) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 connection is closed"));
    }

    const auto now = steady_clock::now();
    if (now >= deadline) {
        return false;
    }
    auto remaining_ms = time_cast<milliseconds>(deadline - now).count();
    if (remaining_ms <= 0) {
        return false;
    }
    if (remaining_ms > h2_max_wait_slice_ms) {
        remaining_ms = h2_max_wait_slice_ms;
    }
    if (!wait_readable_once(static_cast<int>(remaining_ms))) {
        return false;
    }

    char buffer[h2_read_chunk_size.bytes()];
    const ssize_t received = client_.receive(buffer, sizeof(buffer));
    if (received < 0) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("Failed to receive HTTP/2 data"));
    }
    if (received == 0) {
        const auto* ssl = dynamic_cast<ssl_socket*>(&client_.socket());
        if (ssl != nullptr && ssl->read_would_block()) {
            return false;
        }
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 connection closed by peer"));
    }
    feed(reinterpret_cast<const byte_t*>(buffer), static_cast<size_t>(received));
    return true;
}

string http2_client::receive_http1_head(const steady_clock::time_point deadline) {
    string head;
    char buffer[2048];
    while (true) {
        const size_t header_end = head.find("\r\n\r\n");
        if (header_end != string::npos) {
            if (header_end + 4 < head.size()) {
                const string_view rest = head.view(header_end + 4);
                for (const char c: rest) {
                    pending_input_.push_back(static_cast<byte_t>(c));
                }
            }
            return head.view(0, header_end + 4);
        }
        if (head.size() > h2_max_upgrade_head_size.bytes()) {
            connection_failed_ = true;
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/1.1 upgrade response head is too large"));
        }
        const auto now = steady_clock::now();
        if (now >= deadline) {
            throw_timeout();
        }
        auto remaining_ms = time_cast<milliseconds>(deadline - now).count();
        if (remaining_ms <= 0) {
            throw_timeout();
        }
        if (remaining_ms > h2_max_wait_slice_ms) {
            remaining_ms = h2_max_wait_slice_ms;
        }
        if (!wait_readable_once(static_cast<int>(remaining_ms))) {
            throw_timeout();
        }
        const ssize_t received = client_.receive(buffer, sizeof(buffer));
        if (received <= 0) {
            connection_failed_ = true;
            NEFORCE_THROW_EXCEPTION(http_exception("Failed to read HTTP/1.1 upgrade response"));
        }
        head.append(buffer, static_cast<size_t>(received));
    }
}

void http2_client::handle_frame(const http2_frame_type type, const http2_flag flags, const uint32_t stream_id,
                                const byte_t* payload, const size_t len) {
    if (connection_failed_) {
        return;
    }

    // RFC 7540 §3.5: the first frame from the peer must be a non-ACK SETTINGS frame.
    if (awaiting_peer_settings_) {
        if (type != http2_frame_type::settings || (flags & http2_flag::ack) != http2_flag::none) {
            connection_error(http2_error::protocol_error, "first peer frame is not SETTINGS");
        }
    }

    // RFC 7540 §6.10: a header block must be carried by contiguous HEADERS/PUSH_PROMISE + CONTINUATION frames.
    if (header_block_stream_ != 0) {
        if (type != http2_frame_type::continuation || stream_id != header_block_stream_) {
            connection_error(http2_error::protocol_error, "interleaved frame inside header block");
        }
    } else if (type == http2_frame_type::continuation) {
        connection_error(http2_error::protocol_error, "unexpected CONTINUATION");
    }

    if (goaway_received_ && stream_id != 0 && stream_id > goaway_last_stream_id_) {
        return;
    }

    switch (type) {
        case http2_frame_type::data:
            handle_data_frame(flags, stream_id, payload, byte_size{len});
            break;
        case http2_frame_type::headers:
            handle_headers_frame(flags, stream_id, payload, len);
            break;
        case http2_frame_type::settings:
            handle_settings_frame(flags, stream_id, payload, len);
            break;
        case http2_frame_type::ping:
            handle_ping_frame(flags, stream_id, payload, len);
            break;
        case http2_frame_type::goaway:
            handle_goaway_frame(stream_id, payload, len);
            break;
        case http2_frame_type::rst_stream:
            handle_rst_stream_frame(stream_id, payload, len);
            break;
        case http2_frame_type::window_update:
            handle_window_update_frame(stream_id, payload, len);
            break;
        case http2_frame_type::push_promise:
            handle_push_promise_frame(stream_id, payload, len);
            break;
        case http2_frame_type::continuation:
            handle_continuation_frame(flags, stream_id, payload, len);
            break;
        default:
            break;
    }
}

void http2_client::handle_settings_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                         const size_t len) {
    if (stream_id != 0) {
        connection_error(http2_error::protocol_error, "SETTINGS on non-zero stream");
    }
    if ((flags & http2_flag::ack) != http2_flag::none) {
        if (len != 0) {
            connection_error(http2_error::frame_size_error, "SETTINGS ACK with payload");
        }
        peer_settings_acked_ = true;
        return;
    }
    if (len % 6 != 0) {
        connection_error(http2_error::frame_size_error, "SETTINGS length is not a multiple of 6");
    }

    http2_settings_frame settings;
    for (size_t offset = 0; offset + 6 <= len; offset += 6) {
        settings.entries.push_back({static_cast<http2_settings_id>(endian::read_be16(payload + offset)),
                                    endian::read_be32(payload + offset + 2)});
    }

    const http2_error validation = http2_validate_settings(settings.entries);
    if (validation != http2_error::no_error) {
        connection_error(validation, "invalid SETTINGS value");
    }

    remote_settings_.apply_remote_settings(settings);
    if (remote_settings_.header_table_size() > byte_size{}) {
        encoder_.set_max_table_size(remote_settings_.header_table_size());
    }
    // RFC 7540 §6.9.2: adjust every existing stream window by the delta.
    if (!send_flow_control_.set_initial_window(remote_settings_.initial_window_size())) {
        connection_error(http2_error::flow_control_error, "SETTINGS_INITIAL_WINDOW_SIZE overflow");
    }

    awaiting_peer_settings_ = false;

    http2_settings_frame ack;
    ack.ack = true;
    write_frame(http2_framer::encode_settings_frame(ack));
}

void http2_client::handle_ping_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                     const size_t len) {
    if (stream_id != 0) {
        connection_error(http2_error::protocol_error, "PING on non-zero stream");
    }
    if (len != 8) {
        connection_error(http2_error::frame_size_error, "PING length is not 8");
    }
    if ((flags & http2_flag::ack) != http2_flag::none) {
        return;
    }
    http2_ping_frame ping;
    ping.ack = true;
    ping.opaque_data = endian::read_be64(payload);
    write_frame(http2_framer::encode_ping_frame(ping));
}

void http2_client::handle_window_update_frame(const uint32_t stream_id, const byte_t* payload, const size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "WINDOW_UPDATE length is not 4");
    }
    const byte_size increment{endian::read_be32(payload) & 0x7FFFFFFF};
    if (increment.is_zero()) {
        if (stream_id == 0) {
            connection_error(http2_error::protocol_error, "connection WINDOW_UPDATE with zero increment");
        }
        http2_rst_stream_frame rst;
        rst.stream_id = stream_id;
        rst.error_code = http2_error::protocol_error;
        write_frame(http2_framer::encode_rst_stream_frame(rst));
        return;
    }
    if (stream_id == 0) {
        if (!send_flow_control_.add_window(0, increment)) {
            connection_error(http2_error::flow_control_error, "connection window overflow");
        }
        return;
    }
    if (!send_flow_control_.add_window(stream_id, increment)) {
        http2_rst_stream_frame rst;
        rst.stream_id = stream_id;
        rst.error_code = http2_error::flow_control_error;
        write_frame(http2_framer::encode_rst_stream_frame(rst));
    }
}

void http2_client::handle_goaway_frame(const uint32_t /*stream_id*/, const byte_t* payload, const size_t len) {
    if (len < 8) {
        connection_error(http2_error::frame_size_error, "GOAWAY length is less than 8");
    }
    goaway_received_ = true;
    goaway_last_stream_id_ = endian::read_be32(payload) & 0x7FFFFFFF;
    goaway_error_ = static_cast<http2_error>(endian::read_be32(payload + 4));
}

void http2_client::handle_rst_stream_frame(const uint32_t stream_id, const byte_t* payload, const size_t len) {
    if (len != 4) {
        connection_error(http2_error::frame_size_error, "RST_STREAM length is not 4");
    }
    if (stream_id == 0) {
        connection_error(http2_error::protocol_error, "RST_STREAM on stream 0");
    }
    if (exchange_.stream_id == stream_id && !exchange_.end_stream) {
        exchange_.reset = true;
        exchange_.reset_error = static_cast<http2_error>(endian::read_be32(payload));
    }
}

void http2_client::handle_push_promise_frame(const uint32_t /*stream_id*/, const byte_t* /*payload*/,
                                             const size_t /*len*/) {
    // RFC 7540 §6.6: a client that disabled push must treat PUSH_PROMISE as a connection error.
    if (config_.enable_push) {
        connection_error(http2_error::protocol_error, "PUSH_PROMISE is not supported by this client");
    }
    connection_error(http2_error::protocol_error, "PUSH_PROMISE received with push disabled");
}

void http2_client::handle_headers_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                        const size_t len) {
    if (stream_id == 0) {
        connection_error(http2_error::protocol_error, "HEADERS on stream 0");
    }
    http2_headers_payload parsed;
    auto parse_error = http2_error::no_error;
    if (!http2_framer::parse_headers_payload(flags, payload, len, parsed, parse_error)) {
        connection_error(parse_error, "invalid HEADERS payload");
    }
    if (stream_id != exchange_.stream_id) {
        // Decode the block to keep the HPACK dynamic table in sync, then discard it.
        exchange_.header_block.insert(exchange_.header_block.end(), parsed.header_block.begin(),
                                      parsed.header_block.end());
        if ((flags & http2_flag::end_headers) != http2_flag::none) {
            if (!exchange_.header_block.empty()) {
                vector<hpack_header_field> discarded;
                auto decode_error = hpack_error::none;
                static_cast<void>(decoder_.decode(exchange_.header_block.data(), exchange_.header_block.size(),
                                                  discarded, decode_error));
            }
            exchange_.header_block.clear();
        } else {
            header_block_stream_ = stream_id;
        }
        return;
    }

    exchange_.header_block.insert(exchange_.header_block.end(), parsed.header_block.begin(), parsed.header_block.end());
    header_block_end_stream_ = (flags & http2_flag::end_stream) != http2_flag::none;
    if ((flags & http2_flag::end_headers) != http2_flag::none) {
        finish_header_block(stream_id, header_block_end_stream_);
    } else {
        header_block_stream_ = stream_id;
    }
}

void http2_client::handle_continuation_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                             const size_t len) {
    exchange_.header_block.insert(exchange_.header_block.end(), payload, payload + len);
    if ((flags & http2_flag::end_headers) != http2_flag::none) {
        finish_header_block(stream_id, header_block_end_stream_);
    }
}

void http2_client::finish_header_block(const uint32_t stream_id, const bool end_stream) {
    header_block_stream_ = 0;
    header_block_end_stream_ = false;
    byte_vector block;
    block.swap(exchange_.header_block);

    vector<hpack_header_field> fields;
    if (!block.empty()) {
        auto decode_error = hpack_error::none;
        if (!decoder_.decode(block.data(), block.size(), fields, decode_error)) {
            connection_error(http2_error::compression_error, "HPACK decoding failed");
        }
    }
    if (stream_id != exchange_.stream_id) {
        return;
    }

    if (!exchange_.headers_received) {
        apply_response_headers(fields);
        if (exchange_.response.status >= 100 && exchange_.response.status < 200) {
            // RFC 9113 §8.1: informational responses precede the final response and never end the stream.
            if (end_stream) {
                connection_error(http2_error::protocol_error, "informational response ended the stream");
            }
            exchange_.response.status = 0;
            exchange_.response.status_message.clear();
            exchange_.response.headers.clear();
            return;
        }
        exchange_.headers_received = true;
        exchange_.response.stream_id = stream_id;
    } else {
        apply_response_trailers(fields);
        exchange_.trailers_received = true;
        if (!end_stream) {
            connection_error(http2_error::protocol_error, "trailing HEADERS without END_STREAM");
        }
    }
    if (end_stream) {
        exchange_.end_stream = true;
    }
}

void http2_client::apply_response_headers(const vector<hpack_header_field>& fields) {
    bool status_found = false;
    for (const auto& field: fields) {
        if (field.name == ":status") {
            if (!parse_status_code(field.value.view(), exchange_.response.status)) {
                connection_error(http2_error::protocol_error, "invalid :status value");
            }
            status_found = true;
            continue;
        }
        if (field.name.starts_with(":")) {
            connection_error(http2_error::protocol_error, "unexpected pseudo-header in response");
        }
        exchange_.response.headers[field.name].push_back(field.value);
    }
    if (!status_found) {
        connection_error(http2_error::protocol_error, "response HEADERS missing :status");
    }
    exchange_.response.status_message = http_status_message(static_cast<http_status>(exchange_.response.status));
}

void http2_client::apply_response_trailers(const vector<hpack_header_field>& fields) {
    for (const auto& field: fields) {
        if (field.name.starts_with(":")) {
            connection_error(http2_error::protocol_error, "pseudo-header in response trailers");
        }
        exchange_.response.trailers[field.name].push_back(field.value);
    }
}

void http2_client::handle_data_frame(const http2_flag flags, const uint32_t stream_id, const byte_t* payload,
                                     const byte_size len) {
    if (stream_id == 0) {
        connection_error(http2_error::protocol_error, "DATA on stream 0");
    }
    byte_vector data;
    uint8_t pad_length = 0;
    auto parse_error = http2_error::no_error;
    if (!http2_framer::parse_data_payload(flags, payload, len.bytes(), data, pad_length, parse_error)) {
        connection_error(parse_error, "invalid DATA padding");
    }

    // RFC 7540 §6.9.1: the whole payload (including padding) is flow-controlled.
    const auto flow_length = len > http2_max_window_size ? http2_max_window_size : len;
    const bool active = exchange_.stream_id == stream_id && exchange_.headers_received && !exchange_.end_stream;
    if (stream_id == exchange_.stream_id && !exchange_.headers_received) {
        connection_error(http2_error::protocol_error, "DATA before response HEADERS");
    }
    if (!flow_length.is_zero()) {
        if (active) {
            if (!receive_flow_control_.consume(stream_id, flow_length)) {
                connection_error(http2_error::flow_control_error, "DATA exceeded the stream receive window");
            }
        } else if (!receive_flow_control_.consume(0, flow_length)) {
            connection_error(http2_error::flow_control_error, "DATA exceeded the connection receive window");
        }
        static_cast<void>(receive_flow_control_.add_window(0, flow_length));
        http2_window_update_frame connection_update;
        connection_update.stream_id = 0;
        connection_update.window_size_increment = flow_length;
        write_frame(http2_framer::encode_window_update_frame(connection_update));
        if (active) {
            receive_flow_control_.add_window(stream_id, flow_length);
            http2_window_update_frame stream_update;
            stream_update.stream_id = stream_id;
            stream_update.window_size_increment = flow_length;
            write_frame(http2_framer::encode_window_update_frame(stream_update));
        }
    }

    if (!active) {
        if (stream_id > last_used_stream_id_) {
            connection_error(http2_error::protocol_error, "DATA on an idle stream");
        }
        return;
    }

    exchange_.response.body.append(reinterpret_cast<const char*>(data.data()), data.size());
    if (exchange_.response.body.size() > config_.max_response_size.bytes()) {
        http2_rst_stream_frame rst;
        rst.stream_id = stream_id;
        rst.error_code = http2_error::cancel;
        write_frame(http2_framer::encode_rst_stream_frame(rst));
        flush_output();
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 response body exceeds the configured limit"));
    }
    if ((flags & http2_flag::end_stream) != http2_flag::none) {
        exchange_.end_stream = true;
    }
}

void http2_client::send_headers_block(const uint32_t stream_id, const byte_vector& header_block,
                                      const bool end_stream) {
    const byte_size max_frame = remote_frame_size();
    if (header_block.size() <= max_frame.bytes()) {
        http2_headers_frame frame;
        frame.stream_id = stream_id;
        frame.header_block = header_block;
        frame.end_headers = true;
        frame.end_stream = end_stream;
        write_frame(http2_framer::encode_headers_frame(frame));
        return;
    }

    size_t offset = 0;
    bool first = true;
    while (offset < header_block.size()) {
        size_t chunk = header_block.size() - offset;
        if (chunk > max_frame.bytes()) {
            chunk = max_frame.bytes();
        }
        const bool last = offset + chunk >= header_block.size();
        if (first) {
            http2_headers_frame frame;
            frame.stream_id = stream_id;
            frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                      header_block.begin() + static_cast<ptrdiff_t>(offset + chunk));
            frame.end_headers = last;
            // END_STREAM is only valid on HEADERS, never on CONTINUATION.
            frame.end_stream = end_stream;
            write_frame(http2_framer::encode_headers_frame(frame));
            first = false;
        } else {
            http2_continuation_frame frame;
            frame.stream_id = stream_id;
            frame.header_block.assign(header_block.begin() + static_cast<ptrdiff_t>(offset),
                                      header_block.begin() + static_cast<ptrdiff_t>(offset + chunk));
            frame.end_headers = last;
            write_frame(http2_framer::encode_continuation_frame(frame));
        }
        offset += chunk;
    }
}

string http2_client::build_authority(const http_client_request& req, const string& scheme) const {
    string authority = req.host.contains(':') && !req.host.starts_with("[") ? "[" + req.host + "]" : req.host;
    const uint16_t port = req.port.value();
    const bool is_default_port = (scheme == "https" && port == 443) || (scheme == "http" && port == 80);
    if (!is_default_port) {
        authority += ":";
        authority += to_string(port);
    }
    return authority;
}

string http2_client::request_target(const http_client_request& req) const {
    string target = req.build_full_path();
    if (target.empty()) {
        target = "/";
    } else if (!target.starts_with("/")) {
        target = "/" + target;
    }
    return target;
}

void http2_client::collect_regular_headers(const http_client_request& req, vector<hpack_header_field>& out) const {
    bool has_user_agent = false;
    for (const auto& entry: req.headers) {
        const string name = entry.first.lowercase();
        if (name.empty() || name.starts_with(":")) {
            continue;
        }
        if (name == "connection" || name == "keep-alive" || name == "proxy-connection" || name == "transfer-encoding" ||
            name == "upgrade" || name == "host" || name == "http2-settings" || name == "content-length") {
            continue;
        }
        if (name == "te" && entry.second.lowercase() != "trailers") {
            continue;
        }
        for (const char c: name) {
            if (c <= ' ' || c == ':' || c >= 0x7F) {
                NEFORCE_THROW_EXCEPTION(http_exception("Invalid HTTP/2 header name: " + name));
            }
        }
        for (const char c: entry.second) {
            if (c == '\r' || c == '\n') {
                NEFORCE_THROW_EXCEPTION(http_exception("Invalid HTTP/2 header value for: " + name));
            }
        }
        if (name == "user-agent") {
            has_user_agent = true;
        }
        out.push_back({name, entry.second});
    }
    if (!has_user_agent && !config_.user_agent.empty()) {
        out.push_back({"user-agent", config_.user_agent});
    }
}

void http2_client::send_request(const http_client_request& req, const string& scheme, const uint32_t stream_id) {
    vector<hpack_header_field> fields;
    fields.push_back({":method", req.method.method()});
    fields.push_back({":scheme", scheme});
    fields.push_back({":path", request_target(req)});
    fields.push_back({":authority", build_authority(req, scheme)});
    collect_regular_headers(req, fields);
    if (!req.body.empty()) {
        fields.push_back({"content-length", to_string(req.body.size())});
    }
    send_headers_block(stream_id, encoder_.encode(fields), req.body.empty());
}

void http2_client::send_request_body(const uint32_t stream_id, const string& body,
                                     const steady_clock::time_point deadline) {
    const size_t total = body.size();
    size_t offset = 0;
    while (offset < total) {
        size_t available = send_flow_control_.window(stream_id).bytes();
        const size_t connection_available = send_flow_control_.connection_window().bytes();
        if (available > connection_available) {
            available = connection_available;
        }
        if (available == 0) {
            if (!pump_once(deadline)) {
                throw_timeout();
            }
            if (exchange_.reset) {
                throw_stream_reset();
            }
            if (goaway_received_ && stream_id > goaway_last_stream_id_) {
                throw_goaway();
            }
            continue;
        }
        size_t chunk = total - offset;
        if (chunk > available) {
            chunk = available;
        }
        const uint32_t max_frame = remote_frame_size().bytes();
        if (chunk > max_frame) {
            chunk = max_frame;
        }

        http2_data_frame frame;
        frame.stream_id = stream_id;
        frame.data.assign(reinterpret_cast<const byte_t*>(body.data() + offset),
                          reinterpret_cast<const byte_t*>(body.data() + offset + chunk));
        frame.end_stream = offset + chunk == total;
        if (!send_flow_control_.consume(stream_id, byte_size(chunk))) {
            NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 send flow control underflow"));
        }
        write_frame(http2_framer::encode_data_frame(frame));
        flush_output();
        offset += chunk;
    }
}

void http2_client::send_h2c_upgrade_request(const http_client_request& req, const string& scheme,
                                            const steady_clock::time_point deadline) {
    vector<hpack_header_field> regular;
    collect_regular_headers(req, regular);

    http2_settings_frame settings;
    settings.entries = local_settings_entries();
    byte_vector settings_payload;
    settings_payload.reserve(settings.entries.size() * 6);
    for (const auto& entry: settings.entries) {
        settings_payload.push_back(static_cast<byte_t>((static_cast<uint16_t>(entry.id) >> 8) & 0xFF));
        settings_payload.push_back(static_cast<byte_t>(static_cast<uint16_t>(entry.id) & 0xFF));
        append_be32(settings_payload, entry.value);
    }
    // RFC 7540 §3.2.1: HTTP2-Settings is base64url without padding.
    const string settings_b64 = base64::encode_url(const_byte_view{settings_payload.data(), settings_payload.size()}, false);

    string head;
    head += req.method.method();
    head += " ";
    head += request_target(req);
    head += " HTTP/1.1\r\n";
    head += "Host: ";
    head += build_authority(req, scheme);
    head += "\r\nConnection: Upgrade, HTTP2-Settings\r\nUpgrade: h2c\r\nHTTP2-Settings: ";
    head += settings_b64;
    head += "\r\n";
    for (const auto& field: regular) {
        head += field.name;
        head += ": ";
        head += field.value;
        head += "\r\n";
    }
    if (!req.body.empty()) {
        head += "Content-Length: ";
        head += to_string(req.body.size());
        head += "\r\n";
    }
    head += "\r\n";

    byte_vector bytes;
    bytes.reserve(head.size() + req.body.size());
    for (const char c: head) {
        bytes.push_back(static_cast<byte_t>(c));
    }
    const char* body_data = req.body.data();
    for (size_t i = 0; i < req.body.size(); ++i) {
        bytes.push_back(static_cast<byte_t>(body_data[i]));
    }
    send_bytes(bytes);

    const string response_head = receive_http1_head(deadline);
    const size_t line_end = response_head.find("\r\n");
    if (line_end == string::npos) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("Malformed HTTP/1.1 upgrade response"));
    }
    const size_t space_pos = response_head.find(" ");
    uint16_t status = 0;
    if (space_pos == string::npos || space_pos + 4 > line_end ||
        !parse_status_code(response_head.view(space_pos + 1, 3), status)) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(http_exception("Malformed HTTP/1.1 upgrade status line"));
    }
    if (status != 101) {
        connection_failed_ = true;
        NEFORCE_THROW_EXCEPTION(
                http_exception("Server rejected HTTP/1.1 Upgrade: h2c with status " + to_string(status)));
    }

    // The client connection preface is sent immediately after the 101 response (RFC 7540 §3.2).
    send_connection_preface();
}

void http2_client::wait_for_peer_settings(const steady_clock::time_point deadline) {
    while (awaiting_peer_settings_) {
        if (exchange_.reset) {
            throw_stream_reset();
        }
        if (goaway_received_ && exchange_.stream_id > goaway_last_stream_id_) {
            throw_goaway();
        }
        if (!pump_once(deadline)) {
            throw_timeout();
        }
    }
}

void http2_client::wait_for_exchange(const uint32_t stream_id, const steady_clock::time_point deadline) {
    while (!exchange_.end_stream) {
        if (exchange_.reset) {
            throw_stream_reset();
        }
        if (goaway_received_ && stream_id > goaway_last_stream_id_) {
            throw_goaway();
        }
        if (!pump_once(deadline)) {
            throw_timeout();
        }
    }
    if (exchange_.reset) {
        throw_stream_reset();
    }
    if (goaway_received_ && stream_id > goaway_last_stream_id_) {
        throw_goaway();
    }
    if (!exchange_.headers_received) {
        connection_error(http2_error::protocol_error, "response ended without HEADERS");
    }
}

http2_client_response http2_client::framed_exchange(const http_client_request& req, const string& scheme,
                                                    const steady_clock::time_point deadline) {
    wait_for_peer_settings(deadline);

    if (next_stream_id_ == 0 || next_stream_id_ > 0x7FFFFFFFu) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 stream identifier space exhausted"));
    }
    const uint32_t stream_id = next_stream_id_;
    exchange_ = exchange_state{};
    exchange_.stream_id = stream_id;
    exchange_.response.stream_id = stream_id;
    last_used_stream_id_ = stream_id;
    next_stream_id_ += 2;

    send_request(req, scheme, stream_id);
    if (!req.body.empty()) {
        send_request_body(stream_id, req.body, deadline);
    }
    // A body-less request has nothing else to push the buffered HEADERS frame out.
    flush_output();
    wait_for_exchange(stream_id, deadline);

    http2_client_response response = move(exchange_.response);
    exchange_ = exchange_state{};
    return response;
}

http2_client_response http2_client::upgraded_exchange(const http_client_request& req, const string& scheme,
                                                      const steady_clock::time_point deadline) {
    // RFC 7540 §3.2: the HTTP/1.1 request that triggered the upgrade becomes stream 1.
    constexpr uint32_t stream_id = 1;
    exchange_ = exchange_state{};
    exchange_.stream_id = stream_id;
    exchange_.response.stream_id = stream_id;
    last_used_stream_id_ = stream_id;
    next_stream_id_ = 3;

    send_h2c_upgrade_request(req, scheme, deadline);
    wait_for_exchange(stream_id, deadline);

    http2_client_response response = move(exchange_.response);
    exchange_ = exchange_state{};
    return response;
}

http2_client_response http2_client::request(const http_client_request& req, const milliseconds timeout) {
    lock<recursive_mutex> lk(mutex_);

    if (req.host.empty()) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request host is empty"));
    }
    if (!static_cast<bool>(req.port)) {
        NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request port is undefined"));
    }
    const string scheme = req.scheme.empty() ? string("http") : req.scheme.lowercase();
    if (scheme != "http" && scheme != "https") {
        NEFORCE_THROW_EXCEPTION(http_exception("Unsupported scheme for HTTP/2: " + scheme));
    }
    const bool use_tls = scheme == "https";
    milliseconds limit = timeout;
    if (limit <= milliseconds(0)) {
        limit = config_.receive_timeout > milliseconds(0) ? config_.receive_timeout : milliseconds(5000);
    }
    const steady_clock::time_point deadline = steady_clock::now() + limit;

    try {
        if (!connection_matches(req.host, req.port, use_tls)) {
            close();
            if (!use_tls && !config_.h2c_upgrade) {
                NEFORCE_THROW_EXCEPTION(http_exception(
                        "HTTP/2 cleartext prior knowledge is not supported; NexusForce servers only accept "
                        "the HTTP/1.1 Upgrade: h2c handshake"));
            }
            open_transport(req.host, req.port, use_tls);
        }
        if (!use_tls && h2c_upgrade_pending_) {
            h2c_upgrade_pending_ = false;
            return upgraded_exchange(req, scheme, deadline);
        }
        return framed_exchange(req, scheme, deadline);
    } catch (...) {
        // Any failure leaves the HTTP/2 connection state undefined; drop it so the next request reconnects.
        connection_failed_ = true;
        try {
            close();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
        }
        throw;
    }
}

http2_client_response http2_client::get(const string& url_str, const flat_unordered_map<string, string>& headers) {
    http_client_request req = parse_request_url(url_str);
    req.method = http_method::GET();
    for (const auto& header: headers) {
        req.set_header(header.first, header.second);
    }
    return request(req);
}

http2_client_response http2_client::post(const string& url_str, const string& body, const string& content_type,
                                         const flat_unordered_map<string, string>& headers) {
    http_client_request req = parse_request_url(url_str);
    req.method = http_method::POST();
    req.body = body;
    if (!content_type.empty()) {
        req.set_header("content-type", content_type);
    }
    for (const auto& header: headers) {
        req.set_header(header.first, header.second);
    }
    return request(req);
}

void http2_client::connection_error(const http2_error code, const string_view debug_data) {
    connection_failed_ = true;
    try {
        if (client_.is_connected() && preface_sent_) {
            http2_goaway_frame goaway;
            goaway.last_stream_id = last_used_stream_id_;
            goaway.error_code = code;
            if (!debug_data.empty()) {
                goaway.debug_data.assign(reinterpret_cast<const byte_t*>(debug_data.data()),
                                         reinterpret_cast<const byte_t*>(debug_data.data()) + debug_data.size());
            }
            const byte_vector frame = http2_framer::encode_goaway_frame(goaway);
            client_.send_all(string_view(reinterpret_cast<const char*>(frame.data()), frame.size()));
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
    } catch (...) {
        // ignore
    }

    if (debug_data.empty()) {
        NEFORCE_THROW_EXCEPTION(http_exception(string("HTTP/2 connection error: ") + http2_error_name(code)));
    }
    NEFORCE_THROW_EXCEPTION(http_exception(string("HTTP/2 connection error: ") + http2_error_name(code) + " (" +
                                           string(debug_data) + ")"));
}

void http2_client::throw_goaway() const {
    NEFORCE_THROW_EXCEPTION(
            http_exception(string("HTTP/2 connection closed by GOAWAY: ") + http2_error_name(goaway_error_)));
}

void http2_client::throw_stream_reset() const {
    NEFORCE_THROW_EXCEPTION(http_exception(string("HTTP/2 stream reset: ") + http2_error_name(exchange_.reset_error)));
}

void http2_client::throw_timeout() const { NEFORCE_THROW_EXCEPTION(http_exception("HTTP/2 request timed out")); }

NEFORCE_END_HTTP__
NEFORCE_END_NAMESPACE__
